#pragma once

// =============================================================
// Pemutar audio mandiri untuk Arunika.
//
// Berbeda dengan YouTubeAudioPoller yang bergantung pada
// AudioService milik XiaoZhi (tidak aktif di mode jam/Nova),
// pemutar ini memakai AudioCodec board secara langsung sehingga
// tetap berbunyi di semua mode.
//
// Mendukung:
//   - Berkas microSD: WAV (PCM 8/16/24/32-bit) dan MP3
//   - Stream radio internet MP3 (HTTP/HTTPS)
// =============================================================

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

class ArunikaAudio {
public:
    // Dipanggil saat mulai/berhenti memutar.
    using StateCallback = std::function<void(bool playing, const std::string& label)>;

    static ArunikaAudio& Get();

    void SetStateCallback(StateCallback cb);

    // Putar berkas dari microSD (path absolut, mis. /sdcard/music/a.mp3).
    bool PlayFile(const std::string& path, bool repeat);
    // Putar stream radio internet (URL http/https).
    bool PlayUrl(const std::string& url, const std::string& label);

    void Stop();
    bool IsPlaying() const;
    bool IsStream() const;
    std::string Label() const;

private:
    struct Job {
        std::string path;   // dipakai untuk berkas
        std::string url;    // dipakai untuk stream
        std::string label;
        bool repeat = false;
        std::atomic<bool> stop{false};
    };

    ArunikaAudio() = default;
    ~ArunikaAudio() = default;

    bool Start(const std::shared_ptr<Job>& job);
    static void TaskEntry(void* arg);
    void Run(const std::shared_ptr<Job>& job);

    bool PlayWavFile(const std::shared_ptr<Job>& job);
    bool PlayMp3File(const std::shared_ptr<Job>& job);
    bool PlayMp3Stream(const std::shared_ptr<Job>& job);

    void NotifyState(bool playing, const std::string& label);

    mutable std::mutex mutex_;
    std::shared_ptr<Job> current_;
    StateCallback state_cb_;
};
