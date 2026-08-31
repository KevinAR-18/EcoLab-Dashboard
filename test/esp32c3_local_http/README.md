ESP32-C3 Smart Socket HTTP

Folder ini berisi versi Smart Socket tanpa MQTT.

Struktur:
- `firmware/esp32c3_smartsocket_http.ino`
- `python/esp32c3_http_client.py`

Fitur firmware:
- Kontrol relay via web lokal
- Timer
- Schedule start/stop
- Monitoring voltage, current, power, energy, frequency, PF
- Status LED
- Simpan state dasar ke `Preferences`

Catatan:
- Pin GPIO mengikuti `hardware_TA/smartsocket2.ino`:
  - Relay: 7
  - LED merah: 8
  - LED biru: 9
  - LED hijau: 10
  - PZEM RX/TX: 5/6
  - RTC CE/IO/SCLK: 4/3/2
- Ini dibuat untuk ESP32-C3 dan tetap harus dipastikan pin-pin itu tersedia di board/PCB kamu.
- Ganti `WIFI_SSID` dan `WIFI_PASSWORD` di file `.ino`.
- Akses lewat IP lokal ESP32, atau coba `http://smartsocket-c3.local` jika mDNS aktif.
- Timer aktif dibatalkan saat ESP32 reboot karena nilai `millis()` tidak bisa dipulihkan dengan aman.
- Endpoint schedule menerima waktu `HH:MM` dengan rentang `00:00` sampai `23:59`.

Fitur Python:
- GUI sederhana untuk control dari laptop
- Polling status dari ESP32
- Simpan alamat IP device terakhir

Requirements Python:
- Tidak ada paket pip eksternal. Client memakai Python standard library dan Tkinter.
- Lihat `requirements.txt` untuk detail penggunaan environment.
