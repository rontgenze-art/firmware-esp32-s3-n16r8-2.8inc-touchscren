#include "arunika_audio.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#include <esp_http_client.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#ifdef CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
#include <esp_crt_bundle.h>
#endif

#include "audio_codec.h"
#include "board.h"
#include "esp_mp3_dec.h"

#define TAG "ArunikaAudio"

namespace {

constexpr int kDefaultOutRate = 24000;
constexpr size_t kReadChunk = 8192;   // byte input per baca
constexpr size_t kPcmInitial = 16384; // byte PCM awal untuk decoder

uint16_t Rd16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0] | (p[1] << 8));
}

uint32_t Rd32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

// =============================================================
// PcmSink: ubah PCM apa pun (mono/stereo, 8-48 kHz) menjadi
// mono pada sample rate codec (24 kHz di board ini).
// =============================================================
class PcmSink {
public:
    explicit PcmSink(int out_rate)
        : out_rate_(out_rate > 0 ? out_rate : kDefaultOutRate) {}

    void Reset() {
        rate_ = 0;
        ch_ = 0;
        pos_ = 0.0;
        have_prev_ = false;
        prev_ = 0;
        buf_.clear();
    }

    // data berisi sample int16 interleaved.
    void Feed(const uint8_t* data, size_t bytes, int rate, int channels) {
        if (bytes < 2 || rate <= 0 || channels <= 0) return;
        if (rate != rate_ || channels != ch_) {
            rate_ = rate;
            ch_ = channels;
            pos_ = 0.0;
            have_prev_ = false;
        }

        const size_t frame_bytes = sizeof(int16_t) * static_cast<size_t>(channels);
        const size_t frames = bytes / frame_bytes;
        if (frames == 0) return;

        const int16_t* in = reinterpret_cast<const int16_t*>(data);
        mono_.resize(frames);
        if (channels == 1) {
            memcpy(mono_.data(), in, frames * sizeof(int16_t));
        } else {
            for (size_t i = 0; i < frames; i++) {
                int32_t acc = 0;
                for (int c = 0; c < channels; c++) {
                    acc += in[i * channels + c];
                }
                mono_[i] = static_cast<int16_t>(acc / channels);
            }
        }

        if (rate_ == out_rate_) {
            for (size_t i = 0; i < frames; i++) {
                Emit(mono_[i]);
            }
        } else {
            const double step = static_cast<double>(rate_) / static_cast<double>(out_rate_);
            const int16_t first = have_prev_ ? prev_ : mono_[0];
            double p = pos_;
            while (p < static_cast<double>(frames)) {
                const size_t idx = static_cast<size_t>(p);
                const double frac = p - static_cast<double>(idx);
                const double a = (idx == 0) ? static_cast<double>(first)
                                            : static_cast<double>(mono_[idx - 1]);
                const double b = static_cast<double>(mono_[idx]);
                double v = a + (b - a) * frac;
                if (v > 32767.0) v = 32767.0;
                if (v < -32768.0) v = -32768.0;
                Emit(static_cast<int16_t>(lround(v)));
                p += step;
            }
            pos_ = p - static_cast<double>(frames);
            if (pos_ < 0.0) pos_ = 0.0;
        }

        prev_ = mono_[frames - 1];
        have_prev_ = true;
    }

    void Flush() {
        if (buf_.empty()) return;
        auto* codec = Board::GetInstance().GetAudioCodec();
        if (codec) {
            codec->OutputData(buf_);
        }
        buf_.clear();
    }

private:
    void Emit(int16_t s) {
        buf_.push_back(s);
        if (buf_.size() >= 480) {
            Flush();
        }
    }

    int out_rate_;
    int rate_ = 0;
    int ch_ = 0;
    double pos_ = 0.0;
    bool have_prev_ = false;
    int16_t prev_ = 0;
    std::vector<int16_t> mono_;
    std::vector<int16_t> buf_;
};

bool EndsWithNoCase(const std::string& s, const char* ext) {
    const size_t n = strlen(ext);
    if (s.size() < n) return false;
    for (size_t i = 0; i < n; i++) {
        const char a = static_cast<char>(tolower(static_cast<unsigned char>(s[s.size() - n + i])));
        const char b = static_cast<char>(tolower(static_cast<unsigned char>(ext[i])));
        if (a != b) return false;
    }
    return true;
}

// Ubah sample PCM mentah (8/16/24/32-bit) menjadi int16.
size_t ConvertToInt16(const uint8_t* src, size_t bytes, int bits, std::vector<int16_t>& out) {
    const size_t sample_bytes = static_cast<size_t>(bits) / 8;
    if (sample_bytes == 0) return 0;
    const size_t count = bytes / sample_bytes;
    out.resize(count);
    for (size_t i = 0; i < count; i++) {
        const uint8_t* p = src + i * sample_bytes;
        int16_t v = 0;
        switch (bits) {
            case 8:
                v = static_cast<int16_t>((static_cast<int>(p[0]) - 128) << 8);
                break;
            case 16:
                v = static_cast<int16_t>(static_cast<uint16_t>(p[0] | (p[1] << 8)));
                break;
            case 24: {
                const int32_t s = static_cast<int32_t>(
                    (static_cast<uint32_t>(p[0]) << 8) | (static_cast<uint32_t>(p[1]) << 16) |
                    (static_cast<uint32_t>(p[2]) << 24));
                v = static_cast<int16_t>(s >> 16);
                break;
            }
            case 32: {
                const int32_t s = static_cast<int32_t>(Rd32(p));
                v = static_cast<int16_t>(s >> 16);
                break;
            }
            default:
                return 0;
        }
        out[i] = v;
    }
    return count;
}

bool HttpOpen(const std::string& url, esp_http_client_handle_t& client) {
    esp_http_client_config_t config = {};
    config.url = url.c_str();
    config.timeout_ms = 15000;
    config.buffer_size = 4096;
    config.buffer_size_tx = 512;
    config.keep_alive_enable = true;
#ifdef CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
    config.crt_bundle_attach = esp_crt_bundle_attach;
#endif

    client = esp_http_client_init(&config);
    if (client == nullptr) return false;

    esp_http_client_set_header(client, "User-Agent", "Arunika/1.0");
    esp_http_client_set_header(client, "Icy-MetaData", "0");
    esp_http_client_set_header(client, "Accept", "*/*");

    if (esp_http_client_open(client, 0) != ESP_OK) {
        esp_http_client_cleanup(client);
        client = nullptr;
        return false;
    }
    esp_http_client_fetch_headers(client);
    const int status = esp_http_client_get_status_code(client);
    if (status < 200 || status >= 400) {
        ESP_LOGW(TAG, "HTTP %d untuk %s", status, url.c_str());
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        client = nullptr;
        return false;
    }
    return true;
}

}  // namespace

ArunikaAudio& ArunikaAudio::Get() {
    static ArunikaAudio instance;
    return instance;
}

void ArunikaAudio::SetStateCallback(StateCallback cb) {
    std::lock_guard<std::mutex> lock(mutex_);
    state_cb_ = std::move(cb);
}

void ArunikaAudio::NotifyState(bool playing, const std::string& label) {
    StateCallback cb;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        cb = state_cb_;
    }
    if (cb) cb(playing, label);
}

bool ArunikaAudio::PlayFile(const std::string& path, bool repeat) {
    auto job = std::make_shared<Job>();
    job->path = path;
    job->label = path;
    job->repeat = repeat;
    return Start(job);
}

bool ArunikaAudio::PlayUrl(const std::string& url, const std::string& label) {
    auto job = std::make_shared<Job>();
    job->url = url;
    job->label = label.empty() ? url : label;
    job->repeat = true;
    return Start(job);
}

bool ArunikaAudio::Start(const std::shared_ptr<Job>& job) {
    std::shared_ptr<Job> previous;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        previous = current_;
        current_ = job;
    }
    if (previous) previous->stop.store(true);

    auto* holder = new std::shared_ptr<Job>(job);
    BaseType_t ok = xTaskCreatePinnedToCore(TaskEntry, "arunika_audio", 12288, holder, 4, nullptr, 1);
    if (ok != pdPASS) {
        delete holder;
        std::lock_guard<std::mutex> lock(mutex_);
        if (current_ == job) current_.reset();
        return false;
    }
    return true;
}

void ArunikaAudio::Stop() {
    std::shared_ptr<Job> job;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        job = current_;
        current_.reset();
    }
    if (job) job->stop.store(true);
}

bool ArunikaAudio::IsPlaying() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return current_ != nullptr;
}

bool ArunikaAudio::IsStream() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return current_ != nullptr && !current_->url.empty();
}

std::string ArunikaAudio::Label() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return current_ ? current_->label : std::string();
}

void ArunikaAudio::TaskEntry(void* arg) {
    auto* holder = static_cast<std::shared_ptr<Job>*>(arg);
    std::shared_ptr<Job> job = *holder;
    delete holder;

    auto& self = ArunikaAudio::Get();
    self.Run(job);

    {
        std::lock_guard<std::mutex> lock(self.mutex_);
        if (self.current_ == job) {
            self.current_.reset();
        }
    }
    self.NotifyState(false, job->label);
    vTaskDelete(nullptr);
}

void ArunikaAudio::Run(const std::shared_ptr<Job>& job) {
    auto* codec = Board::GetInstance().GetAudioCodec();
    if (codec == nullptr) {
        ESP_LOGW(TAG, "Audio codec tidak tersedia");
        return;
    }
    codec->EnableOutput(true);
    NotifyState(true, job->label);

    bool ok = false;
    if (!job->url.empty()) {
        ok = PlayMp3Stream(job);
    } else if (EndsWithNoCase(job->path, ".wav")) {
        ok = PlayWavFile(job);
    } else if (EndsWithNoCase(job->path, ".mp3")) {
        ok = PlayMp3File(job);
    } else {
        // Coba MP3 sebagai format default, banyak berkas berekstensi aneh.
        ok = PlayMp3File(job);
    }

    if (!ok) {
        ESP_LOGW(TAG, "Pemutaran gagal: %s", job->label.c_str());
    }
}

// -------------------------------------------------------------
// WAV (PCM) dari microSD
// -------------------------------------------------------------
bool ArunikaAudio::PlayWavFile(const std::shared_ptr<Job>& job) {
    auto* codec = Board::GetInstance().GetAudioCodec();
    if (codec == nullptr) return false;

    PcmSink sink(codec->output_sample_rate());
    bool any_output = false;

    do {
        FILE* f = fopen(job->path.c_str(), "rb");
        if (f == nullptr) {
            ESP_LOGW(TAG, "Tidak bisa membuka %s", job->path.c_str());
            break;
        }

        uint8_t riff[12];
        if (fread(riff, 1, sizeof(riff), f) != sizeof(riff) || memcmp(riff, "RIFF", 4) != 0 ||
            memcmp(riff + 8, "WAVE", 4) != 0) {
            ESP_LOGW(TAG, "Bukan berkas WAV: %s", job->path.c_str());
            fclose(f);
            break;
        }

        int format = 0;
        int channels = 0;
        int sample_rate = 0;
        int bits = 0;
        long data_offset = -1;
        uint32_t data_size = 0;

        while (true) {
            uint8_t chunk[8];
            if (fread(chunk, 1, sizeof(chunk), f) != sizeof(chunk)) break;
            const uint32_t size = Rd32(chunk + 4);
            if (memcmp(chunk, "fmt ", 4) == 0) {
                uint8_t fmt_buf[64] = {};
                const size_t want = size < sizeof(fmt_buf) ? size : sizeof(fmt_buf);
                const size_t got = fread(fmt_buf, 1, want, f);
                if (got < 16) break;
                format = Rd16(fmt_buf);
                channels = Rd16(fmt_buf + 2);
                sample_rate = static_cast<int>(Rd32(fmt_buf + 4));
                bits = Rd16(fmt_buf + 14);
                if (size > got) fseek(f, static_cast<long>(size - got), SEEK_CUR);
            } else if (memcmp(chunk, "data", 4) == 0) {
                data_offset = ftell(f);
                data_size = size;
                break;
            } else {
                fseek(f, static_cast<long>(size + (size & 1)), SEEK_CUR);
            }
        }

        if (data_offset < 0 || channels <= 0 || channels > 2 || sample_rate <= 0 ||
            (bits != 8 && bits != 16 && bits != 24 && bits != 32) ||
            (format != 1 && format != 0xFFFE)) {
            ESP_LOGW(TAG, "WAV tidak didukung: fmt=%d ch=%d rate=%d bits=%d", format, channels,
                     sample_rate, bits);
            fclose(f);
            break;
        }

        ESP_LOGI(TAG, "WAV: %s (ch=%d, rate=%d, bits=%d)", job->path.c_str(), channels,
                 sample_rate, bits);

        const size_t sample_bytes = static_cast<size_t>(bits) / 8;
        const size_t frame_bytes = sample_bytes * static_cast<size_t>(channels);
        size_t read_size = kReadChunk - (kReadChunk % frame_bytes);
        if (read_size == 0) read_size = frame_bytes;

        std::vector<uint8_t> raw(read_size);
        std::vector<int16_t> pcm;
        uint32_t remaining = data_size;

        while (!job->stop.load()) {
            size_t want = read_size;
            if (data_size > 0 && remaining < want) want = remaining;
            if (want == 0) break;

            const size_t n = fread(raw.data(), 1, want, f);
            if (n == 0) break;
            if (data_size > 0) remaining -= static_cast<uint32_t>(n);

            const size_t usable = n - (n % frame_bytes);
            if (usable > 0) {
                const size_t samples = ConvertToInt16(raw.data(), usable, bits, pcm);
                if (samples > 0) {
                    sink.Feed(reinterpret_cast<const uint8_t*>(pcm.data()),
                              samples * sizeof(int16_t), sample_rate, channels);
                    any_output = true;
                }
            }
            if (n < want) break;
        }

        sink.Flush();
        fclose(f);

        if (!job->repeat || !any_output || job->stop.load()) break;
        ESP_LOGI(TAG, "Mengulang WAV: %s", job->path.c_str());
    } while (!job->stop.load());

    return any_output;
}

// -------------------------------------------------------------
// MP3 dari microSD
// -------------------------------------------------------------
bool ArunikaAudio::PlayMp3File(const std::shared_ptr<Job>& job) {
    FILE* f = fopen(job->path.c_str(), "rb");
    if (f == nullptr) {
        ESP_LOGW(TAG, "Tidak bisa membuka %s", job->path.c_str());
        return false;
    }

    void* dec = nullptr;
    esp_audio_err_t err = esp_mp3_dec_open(nullptr, 0, &dec);
    if (err != ESP_AUDIO_ERR_OK || dec == nullptr) {
        ESP_LOGW(TAG, "Decoder MP3 gagal dibuka (err=%d)", static_cast<int>(err));
        fclose(f);
        return false;
    }

    auto* codec = Board::GetInstance().GetAudioCodec();
    if (codec == nullptr) {
        esp_mp3_dec_close(dec);
        fclose(f);
        return false;
    }

    ESP_LOGI(TAG, "MP3: %s", job->path.c_str());

    std::vector<uint8_t> raw(kReadChunk);
    std::vector<uint8_t> pcm(kPcmInitial);
    PcmSink sink(codec->output_sample_rate());
    bool any_output = false;

    do {
        while (!job->stop.load()) {
            const size_t n = fread(raw.data(), 1, raw.size(), f);
            if (n == 0) break;

            size_t offset = 0;
            while (offset < n && !job->stop.load()) {
                esp_audio_dec_in_raw_t in = {};
                in.buffer = raw.data() + offset;
                in.len = static_cast<uint32_t>(n - offset);
                in.consumed = 0;
                in.frame_recover = ESP_AUDIO_DEC_RECOVERY_NONE;

                esp_audio_dec_out_frame_t out = {};
                out.buffer = pcm.data();
                out.len = static_cast<uint32_t>(pcm.size());
                out.decoded_size = 0;

                esp_audio_dec_info_t info = {};
                err = esp_mp3_dec_decode(dec, &in, &out, &info);

                if (err == ESP_AUDIO_ERR_BUFF_NOT_ENOUGH) {
                    if (pcm.size() >= 262144) {
                        offset += in.consumed > 0 ? in.consumed : 1;
                        continue;
                    }
                    pcm.resize(pcm.size() * 2);
                    continue;
                }
                if (err != ESP_AUDIO_ERR_OK) {
                    offset += in.consumed > 0 ? in.consumed : 1;
                    continue;
                }
                if (out.decoded_size > 0 && info.sample_rate > 0) {
                    sink.Feed(pcm.data(), out.decoded_size, static_cast<int>(info.sample_rate),
                              info.channel > 0 ? info.channel : 2);
                    any_output = true;
                }
                if (in.consumed == 0) break;
                offset += in.consumed;
            }
        }

        sink.Flush();
        if (!job->repeat || !any_output || job->stop.load()) break;

        ESP_LOGI(TAG, "Mengulang MP3: %s", job->path.c_str());
        esp_mp3_dec_close(dec);
        dec = nullptr;
        if (esp_mp3_dec_open(nullptr, 0, &dec) != ESP_AUDIO_ERR_OK || dec == nullptr) break;
        sink.Reset();
        fseek(f, 0, SEEK_SET);
    } while (!job->stop.load());

    if (dec != nullptr) esp_mp3_dec_close(dec);
    fclose(f);
    return any_output;
}

// -------------------------------------------------------------
// Stream radio MP3 (HTTP)
// -------------------------------------------------------------
bool ArunikaAudio::PlayMp3Stream(const std::shared_ptr<Job>& job) {
    auto* codec = Board::GetInstance().GetAudioCodec();
    if (codec == nullptr) return false;

    std::vector<uint8_t> raw(kReadChunk);
    std::vector<uint8_t> pcm(kPcmInitial);
    PcmSink sink(codec->output_sample_rate());
    bool any_output = false;
    int attempt = 0;

    while (!job->stop.load() && attempt < 30) {
        attempt++;
        ESP_LOGI(TAG, "Menyambung radio: %s (percobaan %d)", job->url.c_str(), attempt);

        void* dec = nullptr;
        esp_audio_err_t err = esp_mp3_dec_open(nullptr, 0, &dec);
        if (err != ESP_AUDIO_ERR_OK || dec == nullptr) {
            ESP_LOGW(TAG, "Decoder MP3 stream gagal dibuka (err=%d)", static_cast<int>(err));
            break;
        }

        esp_http_client_handle_t client = nullptr;
        if (!HttpOpen(job->url, client)) {
            esp_mp3_dec_close(dec);
            if (job->stop.load()) break;
            vTaskDelay(pdMS_TO_TICKS(3000));
            continue;
        }

        ESP_LOGI(TAG, "Radio tersambung (HTTP %d)", esp_http_client_get_status_code(client));
        sink.Reset();

        while (!job->stop.load()) {
            const int n = esp_http_client_read(client, reinterpret_cast<char*>(raw.data()),
                                               static_cast<int>(raw.size()));
            if (n <= 0) {
                if (!job->stop.load()) {
                    ESP_LOGW(TAG, "Stream berhenti (read=%d), menyambung ulang", n);
                }
                break;
            }

            size_t offset = 0;
            while (offset < static_cast<size_t>(n) && !job->stop.load()) {
                esp_audio_dec_in_raw_t in = {};
                in.buffer = raw.data() + offset;
                in.len = static_cast<uint32_t>(n - offset);
                in.consumed = 0;
                in.frame_recover = ESP_AUDIO_DEC_RECOVERY_NONE;

                esp_audio_dec_out_frame_t out = {};
                out.buffer = pcm.data();
                out.len = static_cast<uint32_t>(pcm.size());
                out.decoded_size = 0;

                esp_audio_dec_info_t info = {};
                err = esp_mp3_dec_decode(dec, &in, &out, &info);

                if (err == ESP_AUDIO_ERR_BUFF_NOT_ENOUGH) {
                    if (pcm.size() >= 262144) {
                        offset += in.consumed > 0 ? in.consumed : 1;
                        continue;
                    }
                    pcm.resize(pcm.size() * 2);
                    continue;
                }
                if (err != ESP_AUDIO_ERR_OK) {
                    offset += in.consumed > 0 ? in.consumed : 1;
                    continue;
                }
                if (out.decoded_size > 0 && info.sample_rate > 0) {
                    sink.Feed(pcm.data(), out.decoded_size, static_cast<int>(info.sample_rate),
                              info.channel > 0 ? info.channel : 2);
                    any_output = true;
                }
                if (in.consumed == 0) break;
                offset += in.consumed;
            }
        }

        sink.Flush();
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        esp_mp3_dec_close(dec);

        if (job->stop.load()) break;
        vTaskDelay(pdMS_TO_TICKS(2000));
    }

    return any_output;
}
