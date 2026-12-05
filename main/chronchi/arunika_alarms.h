#pragma once

// =============================================================
// Alarm lokal yang disimpan di NVS, sehingga tetap berbunyi
// walau ponsel pendamping tidak terhubung.
//
// Semua fungsi ditulis inline di header agar tidak menambah
// source baru ke CMakeLists.
// =============================================================

#include <cstdint>
#include "settings.h"

struct ArunikaAlarm {
    uint8_t hour = 0;
    uint8_t minute = 0;
    // Bit 0 = Senin ... Bit 6 = Minggu. 0 = sekali saja.
    uint8_t repeat = 0;
    bool enabled = false;
};

class ArunikaAlarmStore {
public:
    static constexpr int kMaxAlarms = 8;

    // Nilai disimpan sebagai satu int32 per slot agar hemat key NVS.
    static ArunikaAlarm Get(int index) {
        ArunikaAlarm out;
        if (index < 0 || index >= kMaxAlarms) return out;
        Settings s("alarm", false);
        int32_t packed = s.GetInt(Key(index), 0);
        out.enabled = (packed & 0x1) != 0;
        out.hour = (uint8_t)((packed >> 1) & 0x1F);
        out.minute = (uint8_t)((packed >> 6) & 0x3F);
        out.repeat = (uint8_t)((packed >> 12) & 0x7F);
        return out;
    }

    static void Set(int index, uint8_t hour, uint8_t minute, uint8_t repeat, bool enabled) {
        if (index < 0 || index >= kMaxAlarms) return;
        int32_t packed = (enabled ? 1 : 0) |
                         ((int32_t)(hour & 0x1F) << 1) |
                         ((int32_t)(minute & 0x3F) << 6) |
                         ((int32_t)(repeat & 0x7F) << 12);
        Settings s("alarm", true);
        s.SetInt(Key(index), packed);
    }

    static void Clear(int index) {
        if (index < 0 || index >= kMaxAlarms) return;
        Settings s("alarm", true);
        s.SetInt(Key(index), 0);
    }

    static int EnabledCount() {
        int count = 0;
        for (int i = 0; i < kMaxAlarms; i++) {
            if (Get(i).enabled) count++;
        }
        return count;
    }

    // Cari slot kosong pertama, -1 jika penuh.
    static int FirstFreeSlot() {
        for (int i = 0; i < kMaxAlarms; i++) {
            if (!Get(i).enabled) return i;
        }
        return -1;
    }

    // wday memakai format tm_wday: 0 = Minggu ... 6 = Sabtu.
    static bool MatchesRepeat(const ArunikaAlarm& alarm, int wday) {
        if (alarm.repeat == 0 || alarm.repeat == 0x7F) return true;
        if (wday == 0) return (alarm.repeat & (1 << 6)) != 0;
        return (alarm.repeat & (1 << (wday - 1))) != 0;
    }

    static bool IsDue(const ArunikaAlarm& alarm, int hour, int minute, int wday) {
        return alarm.enabled && alarm.hour == hour && alarm.minute == minute &&
               MatchesRepeat(alarm, wday);
    }

private:
    static const char* Key(int index) {
        static const char* keys[kMaxAlarms] = {
            "al0", "al1", "al2", "al3", "al4", "al5", "al6", "al7"};
        return keys[index];
    }
};
