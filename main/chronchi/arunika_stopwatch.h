#pragma once

// =============================================================
// Stopwatch sederhana berbasis esp_timer_get_time().
// Tidak memakai task/timer hardware, jadi tidak menambah beban.
// =============================================================

#include <cstdint>

#include <esp_log.h>
#include <esp_timer.h>

class ArunikaStopwatch {
public:
    static ArunikaStopwatch& Get() {
        static ArunikaStopwatch instance;
        return instance;
    }

    static constexpr int kMaxLaps = 8;

    void Start() {
        if (running_) return;
        start_us_ = esp_timer_get_time() - accumulated_us_;
        running_ = true;
        lap_count_ = 0;
        ESP_LOGI("ArunikaStopwatch", "Stopwatch mulai");
    }

    void Stop() {
        if (!running_) return;
        accumulated_us_ = ElapsedUs();
        running_ = false;
        ESP_LOGI("ArunikaStopwatch", "Stopwatch berhenti di %lld ms", (long long)(accumulated_us_ / 1000));
    }

    void Reset() {
        running_ = false;
        accumulated_us_ = 0;
        start_us_ = 0;
        lap_count_ = 0;
    }

    bool IsRunning() const { return running_; }
    int LapCount() const { return lap_count_; }

    int64_t ElapsedUs() const {
        if (!running_) return accumulated_us_;
        int64_t now = esp_timer_get_time();
        return now - start_us_;
    }

    int ElapsedMs() const { return (int)(ElapsedUs() / 1000); }

    int64_t LapUs(int index) const {
        if (index < 0 || index >= lap_count_) return 0;
        return laps_us_[index];
    }

    // Catat putaran; mengembalikan durasi putaran dalam ms, atau -1 jika penuh.
    int AddLap() {
        if (!running_ || lap_count_ >= kMaxLaps) return -1;
        laps_us_[lap_count_] = ElapsedUs();
        lap_count_++;
        return (int)(laps_us_[lap_count_ - 1] / 1000);
    }

private:
    ArunikaStopwatch() = default;

    bool running_ = false;
    int64_t start_us_ = 0;
    int64_t accumulated_us_ = 0;
    int64_t laps_us_[kMaxLaps] = {};
    int lap_count_ = 0;
};
