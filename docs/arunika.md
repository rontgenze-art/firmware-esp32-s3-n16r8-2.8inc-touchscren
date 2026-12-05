# Arunika AI — firmware kustom untuk LCDWiki ES3C28P (ESP32-S3 N16R8, 2.8" touch)

Dokumen ini merangkum perubahan fase 1 dan cara build/flash.

## Perangkat target

- Board: **LCDWiki ES3C28P** — ESP32-S3-WROOM-1 **N16R8** (16 MB flash, 8 MB PSRAM)
- Layar: IPS 2.8" **240x320**, ILI9341, SPI
- Touch: **FT6336G** kapasitif (I2C 0x38)
- Audio: ES8311 + FM8002E, mic MEMS
- Slot microSD, LED WS2812 (GPIO42), baterai 3.7 V + ADC GPIO9
- Board dir: `main/boards/lcdwiki-es3c28p/`
- Variant build: `lcdwiki-es3c28p`

> Catatan: `apply_board_config.py` di root masih menunjuk board kamera
> `ESP32S3_CAM_ST7789` (240x240, bukan perangkat 2.8" ini). Abaikan file itu;
> build dengan `scripts/build.py` seperti di bawah.

## Perubahan fase 1

1. **Identitas baru "Arunika AI"** lewat `main/chronchi/arunika_brand.h`.
   Nama ini dipakai di UI jam, layar pairing BLE, dan nama iklan Bluetooth.
2. **UI jam jadi mode default** (mode 1), bukan lagi asisten XiaoZhi.
   Perangkat lama ikut dipindah sekali lewat flag NVS `def_arunika_v1`.
3. **Bahasa UI Indonesia** untuk label mode selector dan beberapa teks status.
4. QR pairing tetap memakai `https://chronos.ke/` agar aplikasi pendamping
   (Chronos/Chronchi companion) masih bisa dipakai. Ganti di
   `arunika_brand.h` bila punya aplikasi sendiri.

## Cara pakai di perangkat

Mode jam (default):

| Aksi | Fungsi |
|---|---|
| 1x tap/klik BOOT | Ganti layar (jam, notifikasi, cuaca, musik, status, QR) |
| 2x tap layar | Ganti tab layar |
| Geser kiri/kanan | Pindah tab layar |
| 4x tap tengah | Masuk **Nova Mini OS** |
| 3x klik BOOT | Masuk **asisten suara XiaoZhi** |
| Tahan BOOT | Kembali ke Nova Mini OS |

Di mode Nova OS:

| Aksi | Fungsi |
|---|---|
| 2x klik BOOT | Buka asisten suara XiaoZhi |
| 3x klik BOOT | Buka UI jam Arunika |
| Tahan BOOT | Mode konfigurasi Wi-Fi |

**Penting:** mode jam/`Chronchi` tidak menjalankan asisten suara. Untuk bicara
dengan AI, pindah dulu ke mode XiaoZhi (3x klik BOOT dari UI jam). Data
notifikasi, cuaca, dan musik di UI jam dikirim oleh aplikasi pendamping lewat
BLE.

## Build di Ubuntu Jammy

Prasyarat:

```bash
sudo apt update
sudo apt install -y git wget flex bison gperf python3 python3-pip \
  python3-venv cmake ninja-build ccache libffi-dev libssl-dev \
  dfu-util libusb-1.0-0
```

Pasang ESP-IDF **release/v6.1** (wajib 6.0.1+):

```bash
cd ~
git clone -b release/v6.1 --recursive https://github.com/espressif/esp-idf.git
cd esp-idf
./install.sh esp32s3
. ./export.sh
```

Build firmware:

```bash
cd ~/xiaozhi-s3-28
idf.py --version                     # pastikan v6.x
python3 scripts/build.py lcdwiki-es3c28p --name lcdwiki-es3c28p
```

Jika RAM mesin kecil (Switch), batasi paralel job:

```bash
CMAKE_BUILD_PARALLEL_LEVEL=2 python3 scripts/build.py lcdwiki-es3c28p --name lcdwiki-es3c28p
```

Hasil ada di `build/`. Untuk membuat satu file siap-flash:

```bash
idf.py merge-bin        # menghasilkan build/merged-binary.bin
```

## Flash

Lewat USB:

```bash
idf.py -p /dev/ttyUSB0 flash monitor
```

Atau dari HP/Termux dengan USB-OTG (file merged):

```bash
esptool.py --chip esp32s3 -p /dev/ttyUSB0 -b 460800 \
  write_flash 0x0 build/merged-binary.bin
```

Jika hanya ingin menimpa aplikasi (bootloader, partisi, dan data NVS tetap):

```bash
esptool.py --chip esp32s3 -p /dev/ttyUSB0 -b 460800 \
  write_flash 0x20000 build/xiaozhi.bin
```

Catatan: tabel partisi 16 MB menempatkan aplikasi di `0x20000`, bukan `0x10000`.

## Fase 2 (sudah dikerjakan)

1. **Cuaca langsung dari Wi-Fi** — `main/chronchi/arunika_weather.cpp`
   mengambil data Open-Meteo (tanpa API key) tiap 30 menit dan langsung
   memperbarui layar cuaca + kartu cuaca di home. Data BLE yang lebih baru
   dari 10 menit selalu diprioritaskan.
2. **Alarm lokal di perangkat** — `main/chronchi/arunika_alarms.h` menyimpan
   8 alarm di NVS. Alarm tetap berbunyi di mode jam walau ponsel tidak
   terhubung, memakai nada alarm yang sudah ada.
3. **Tool MCP baru** (aktif di mode asisten XiaoZhi):
   - `self.alarm.set`, `self.alarm.list`, `self.alarm.delete`
   - `self.weather.refresh`, `self.weather.set_city`
   - `self.relay.set`, `self.relay.get`, `self.relay.toggle`
4. **Relay/lampu eksternal** di pin ekspansi 2, 3, 14, atau 21 (aman, tidak
   bentrok dengan LCD/touch/audio). Status terakhir disimpan di NVS.

Contoh ucapan ke asisten:

- "Pasang alarm jam 5 pagi setiap hari."
- "Matikan semua alarm."
- "Cuaca di Bandung sekarang bagaimana?"
- "Nyalakan relay di pin 21."

Catatan: alarm lokal berbunyi selama perangkat berada di **mode jam**.
Kalau perangkat sedang di mode asisten saat alarm berbunyi, alarm akan
berbunyi setelah kembali ke mode jam pada menit yang sama.

## Fase 3 (sudah dikerjakan)

1. **Timer hitung mundur** — `main/chronchi/arunika_timer.h` memakai `esp_timer`
   satu-slot; saat habis menampilkan peringatan di layar dan membunyikan alarm.
2. **Tool MCP tambahan**: `self.timer.set`, `self.timer.get`, `self.timer.cancel`,
   `self.system.set_timezone`, `self.audio_speaker.volume_up/volume_down`,
   `self.mode.switch`, `self.system.restart`.

Contoh ucapan:

- "Set timer 10 menit."
- "Sisa timer berapa?"
- "Batalkan timer."
- "Ubah zona waktu ke WITA."
- "Besarkan volume."
- "Pindah ke mode jam."
- "Restart perangkatnya."

## Flash dari file .bin di Download

Firmware hasil CI disalin ke `Download/arunika-lcdwiki-es3c28p.bin`. Flash penuh
di alamat `0x0`:

```bash
esptool.py --chip esp32s3 -p /dev/ttyUSB0 -b 460800 \
  write_flash 0x0 /storage/emulated/0/Download/arunika-lcdwiki-es3c28p.bin
```

Jika esptool menolak header image (`invalid header`), perbarui dulu:

```bash
pip install -U esptool
```

## Fase 4 (sudah dikerjakan)

1. **Stopwatch** — `main/chronchi/arunika_stopwatch.h`, 8 lap, tanpa timer hardware.
2. **Diagnosa perangkat**: `self.system.get_chip_temperature`, `self.wifi.get_status`.
3. **Notifikasi BLE dari layar**: `self.notification.list`, `self.notification.clear`.

Contoh ucapan:

- "Mulai stopwatch." / "Catat lap." / "Berapa waktunya?"
- "Suhu chip sekarang berapa?"
- "Wi-Fi terhubung ke apa? Sinyalnya berapa?"
- "Ada notifikasi apa saja?"

## Perbaikan audio & BLE (desember 2026)

- **Pemutar audio mandiri** `main/chronchi/arunika_audio.{h,cpp}`: decoder MP3/WAV
  langsung ke `AudioCodec` board, tidak bergantung `AudioService` XiaoZhi.
  Dipakai untuk berkas microSD (`.mp3`, `.wav`) dan stream radio internet.
- **Radio Nova** memakai URL stream MP3 langsung (Prambors, I-Radio, Hard Rock,
  Suara Giri, Radio Dangdut, Elshinta, Radio Sholawat), bukan YouTube lagi.
- **BLE Chronos**: mendukung ATT Prepared Write untuk paket panjang, validasi
  header paket (`data[3] == 0xFE/0xFF`), notifikasi 0x72 hanya state `0x02`
  (sesuai firmware Chronos resmi), dan loop BLE dipindah ke task khusus agar
  tidak tertahan render LVGL.

## Fase berikutnya (belum dikerjakan)

- Alarm berbunyi juga di mode asisten (butuh integrasi audio service).
- Penggabungan penuh UI jam + asisten suara (sekarang harus ganti mode).
- Rebrand Nova Mini OS dan layar QR/aplikasi pendamping.
- Ikon/visualisasi musik di layar jam saat radio menyala.
