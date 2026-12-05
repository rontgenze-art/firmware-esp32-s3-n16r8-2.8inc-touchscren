#pragma once

// =============================================================
// Timer hitung-mundur satu-slot (mis. "set timer 5 menit").
// Berjalan dengan esp_timer sehingga tetap akurat walau UI sibuk.
// =============================================================

#include <functional>

#include <esp_log.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

class ArunikaTimer {
public:
    using Callback = std::function<void()>;

    static ArunikaTimer& Get() {
        static ArunikaTimer instance;
        return instance;
    }

    void SetCallback(Callback cb) { cb_ = std::move(cb); }

    bool Start(int seconds) {
        if (seconds <= 0 || seconds > 24 * 3600) {
            return false;
        }
        Stop();
        remaining_seconds_ = seconds;
        total_seconds_ = seconds;
        esp_timer_create_args_t args = {};
        args.callback = &ArunikaTimer::OnExpire;
        args.arg = this;
        args.dispatch_method = ESP_TIMER_TASK;
        args.name = "arunika_timer";
        if (esp_timer_create(&args, &handle_) != ESP_OK) {
            handle_ = nullptr;
            return false;
        }
        if (esp_timer_start_once(handle_, (uint64_t)seconds * 1000000ULL) != ESP_OK) {
            esp_timer_delete(handle_);
            handle_ = nullptr;
            return false;
        }
        active_ = true;
        ESP_LOGI("ArunikaTimer", "Timer mulai: %d detik", seconds);
        return true;
    }

    void Cancel() {
        Stop();
        ESP_LOGI("ArunikaTimer", "Timer dibatalkan");
    }

    bool IsActive() const { return active_; }
    int TotalSeconds() const { return total_seconds_; }

    // Sisa detik dihitung dari esp_timer, bukan dari variabel terpisah.
    int RemainingSeconds() const {
        if (!active_ || handle_ == nullptr) return 0;
        uint64_t expiry_us = 0;
        if (esp_timer_get_expiry_time(handle_, &expiry_us) != ESP_OK) return 0;
        int64_t now = esp_timer_get_time();
        if ((int64_t)expiry_us <= now) return 0;
        return (int)(((int64_t)expiry_us - now) / 1000000LL);
    }

private:
    ArunikaTimer() = default;

    void Stop() {
        if (handle_ != nullptr) {
            esp_timer_stop(handle_);
            esp_timer_delete(handle_);
            handle_ = nullptr;
        }
        active_ = false;
        remaining_seconds_ = 0;
        total_seconds_ = 0;
    }

    static void OnExpire(void* arg) {
        auto* self = static_cast<ArunikaTimer*>(arg);
        self->active_ = false;
        self->remaining_seconds_ = 0;
        // Handler pengguna bisa melakukan hal berat, jadi jalankan di task.
        xTaskCreate(ExpireTask, "arunika_timer_fire", 4096, self, 4, nullptr);
    }

    static void ExpireTask(void* arg) {
        auto* self = static_cast<ArunikaTimer*>(arg);
        ESP_LOGI("ArunikaTimer", "Timer selesai!");
        if (self->cb_) {
            self->cb_();
        }
        vTaskDelete(nullptr);
    }

    Callback cb_;
    esp_timer_handle_t handle_ = nullptr;
    volatile bool active_ = false;
    volatile int remaining_seconds_ = 0;
    volatile int total_seconds_ = 0;
};
