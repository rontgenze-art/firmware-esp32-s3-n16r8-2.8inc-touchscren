#pragma once

// =============================================================
// Cuaca langsung dari Wi-Fi (Open-Meteo, tanpa API key).
//
// Dipakai sebagai cadangan saat aplikasi pendamping BLE tidak
// mengirim data cuaca, dan bisa dipaksa lewat tool MCP
// self.weather.refresh.
// =============================================================

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

#include "chronchi_ble.h"

class ArunikaWeather {
public:
    using Callback = std::function<void(const ChronchiWeather&)>;

    // Default: Jakarta.
    static constexpr int32_t kDefaultLatE6 = -6208800;   // -6.2088
    static constexpr int32_t kDefaultLonE6 = 106845600;  // 106.8456

    void SetCallback(Callback cb) { cb_ = std::move(cb); }
    void Start();
    void Stop();
    void RequestRefresh() { refresh_requested_.store(true); }

    // Ambil cuaca sekarang secara sinkron (blokir ±8 detik). Aman
    // dipanggil dari tool MCP karena berjalan di task MCP.
    static bool FetchNow(ChronchiWeather& out);

    // Simpan kota/koordinat yang dipakai service.
    static void SetLocation(const std::string& city, int32_t lat_e6, int32_t lon_e6);
    static std::string City();
    static int32_t LatitudeE6();
    static int32_t LongitudeE6();

    static std::string ConditionFromCode(int code);

private:
    static void TaskEntry(void* arg);
    void TaskLoop();
    bool Fetch(ChronchiWeather& out);

    Callback cb_;
    TaskHandle_t task_ = nullptr;
    std::atomic<bool> running_{false};
    std::atomic<bool> refresh_requested_{false};
};
