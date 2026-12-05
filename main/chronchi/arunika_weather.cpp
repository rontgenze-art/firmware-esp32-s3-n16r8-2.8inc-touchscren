#include "arunika_weather.h"

#include <cstdio>
#include <cstring>

#include <cJSON.h>
#include <esp_http_client.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "settings.h"

#define TAG "ArunikaWeather"

namespace {

double JsonNumber(cJSON* object, const char* key, double fallback) {
    if (object == nullptr) return fallback;
    cJSON* item = cJSON_GetObjectItem(object, key);
    return cJSON_IsNumber(item) ? item->valuedouble : fallback;
}

double JsonArrayFirst(cJSON* object, const char* key, double fallback) {
    if (object == nullptr) return fallback;
    cJSON* array = cJSON_GetObjectItem(object, key);
    if (!cJSON_IsArray(array)) return fallback;
    cJSON* first = cJSON_GetArrayItem(array, 0);
    return cJSON_IsNumber(first) ? first->valuedouble : fallback;
}

}  // namespace

void ArunikaWeather::SetLocation(const std::string& city, int32_t lat_e6, int32_t lon_e6) {
    Settings s("weather", true);
    if (!city.empty()) {
        s.SetString("city", city);
    }
    if (lat_e6 != 0) {
        s.SetInt("lat_e6", lat_e6);
    }
    if (lon_e6 != 0) {
        s.SetInt("lon_e6", lon_e6);
    }
}

std::string ArunikaWeather::City() {
    Settings s("weather", false);
    return s.GetString("city", "Jakarta");
}

int32_t ArunikaWeather::LatitudeE6() {
    Settings s("weather", false);
    return s.GetInt("lat_e6", kDefaultLatE6);
}

int32_t ArunikaWeather::LongitudeE6() {
    Settings s("weather", false);
    return s.GetInt("lon_e6", kDefaultLonE6);
}

std::string ArunikaWeather::ConditionFromCode(int code) {
    if (code == 0) return "Cerah";
    if (code == 1) return "Sebagian Cerah";
    if (code == 2) return "Cerah Berawan";
    if (code == 3) return "Berawan";
    if (code == 45 || code == 48) return "Berkabut";
    if (code >= 51 && code <= 57) return "Gerimis";
    if (code >= 61 && code <= 65) return "Hujan";
    if (code == 66 || code == 67) return "Hujan Beku";
    if (code >= 71 && code <= 77) return "Salju";
    if (code >= 80 && code <= 82) return "Hujan Lokal";
    if (code == 85 || code == 86) return "Hujan Salju";
    if (code == 95) return "Badai Petir";
    if (code == 96 || code == 99) return "Badai Petir Hujan Es";
    return "Cuaca Tidak Diketahui";
}

bool ArunikaWeather::Fetch(ChronchiWeather& out) {
    char url[320];
    snprintf(url, sizeof(url),
             "http://api.open-meteo.com/v1/forecast"
             "?latitude=%.6f&longitude=%.6f"
             "&current=temperature_2m,relative_humidity_2m,weather_code,surface_pressure"
             "&daily=temperature_2m_max,temperature_2m_min,uv_index_max"
             "&timezone=Asia%%2FJakarta&forecast_days=1",
             (double)LatitudeE6() / 1000000.0,
             (double)LongitudeE6() / 1000000.0);

    esp_http_client_config_t config = {};
    config.url = url;
    config.timeout_ms = 8000;
    config.buffer_size = 2048;
    config.buffer_size_tx = 1024;

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == nullptr) {
        ESP_LOGW(TAG, "Gagal membuat HTTP client");
        return false;
    }

    std::string body;
    bool ok = false;
    if (esp_http_client_open(client, 0) == ESP_OK) {
        esp_http_client_fetch_headers(client);
        int status = esp_http_client_get_status_code(client);
        char buffer[512];
        int read = 0;
        while ((read = esp_http_client_read(client, buffer, sizeof(buffer))) > 0) {
            body.append(buffer, read);
            if (body.size() > 8192) break;
        }
        esp_http_client_close(client);
        ok = (status >= 200 && status < 300 && !body.empty());
        if (!ok) {
            ESP_LOGW(TAG, "HTTP status %d, body %u byte", status, (unsigned)body.size());
        }
    } else {
        ESP_LOGW(TAG, "Tidak bisa membuka koneksi ke Open-Meteo");
    }
    esp_http_client_cleanup(client);

    if (!ok) return false;

    cJSON* root = cJSON_Parse(body.c_str());
    if (root == nullptr) {
        ESP_LOGW(TAG, "JSON cuaca tidak valid");
        return false;
    }

    cJSON* current = cJSON_GetObjectItem(root, "current");
    cJSON* daily = cJSON_GetObjectItem(root, "daily");

    out.temperatureC = (float)JsonNumber(current, "temperature_2m", 0);
    out.humidity = (int)JsonNumber(current, "relative_humidity_2m", 0);
    out.pressure = (int)JsonNumber(current, "surface_pressure", 0);
    out.highC = (int)JsonArrayFirst(daily, "temperature_2m_max", 0);
    out.lowC = (int)JsonArrayFirst(daily, "temperature_2m_min", 0);
    out.uv = (int)JsonArrayFirst(daily, "uv_index_max", 0);
    out.condition = ConditionFromCode((int)JsonNumber(current, "weather_code", -1));
    out.location = City();
    out.valid = true;

    cJSON_Delete(root);
    ESP_LOGI(TAG, "Cuaca %s: %.1fC %s (H=%d L=%d)", out.location.c_str(),
             out.temperatureC, out.condition.c_str(), out.highC, out.lowC);
    return true;
}

bool ArunikaWeather::FetchNow(ChronchiWeather& out) {
    ArunikaWeather instance;
    return instance.Fetch(out);
}

void ArunikaWeather::Start() {
    if (running_.load()) return;
    running_.store(true);
    xTaskCreate(TaskEntry, "arunika_weather", 8192, this, 3, &task_);
}

void ArunikaWeather::Stop() {
    running_.store(false);
}

void ArunikaWeather::TaskEntry(void* arg) {
    static_cast<ArunikaWeather*>(arg)->TaskLoop();
    vTaskDelete(nullptr);
}

void ArunikaWeather::TaskLoop() {
    // Beri waktu Wi-Fi dan BLE menyala sebelum request pertama.
    vTaskDelay(pdMS_TO_TICKS(15000));

    while (running_.load()) {
        ChronchiWeather weather;
        bool success = Fetch(weather);
        if (success && cb_) {
            cb_(weather);
        }

        int seconds_left = success ? 1800 : 120;
        while (running_.load() && seconds_left > 0) {
            if (refresh_requested_.exchange(false)) {
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(1000));
            seconds_left--;
        }
    }

    task_ = nullptr;
}
