# Trackify: IoT Spotify Remote Controller & Now-Playing Tracker

Trackify adalah remote Spotify berbasis ESP32 dan FreeRTOS. Perangkat ini mengendalikan pemutaran musik lewat tombol fisik, Serial Monitor, atau dashboard web, lalu menampilkan lagu yang sedang diputar pada layar TFT. Musik tetap diputar dari HP atau laptop pengguna.

Proyek Akhir Real-Time System and Internet of Things, Departemen Teknik Elektro, Universitas Indonesia.

**Kelompok 22**

| Nama | Tanggung jawab |
| :--- | :--- |
| Muhammad Rafif Batubara | Firmware inti: queue, mutex, input serial, tombol, buzzer, layar, dan light sleep (Fase 0–4) |
| Nadia Izzati | WiFi, OAuth 2.0, dan Spotify Web API (Fase 5) |
| Diandra Pramesti Wicaksono | MQTT dan dashboard Node-RED (Fase 6) |
| Kamila Salma Fathiyya | Stabilitas dan pemantauan sistem (Fase 7) |
| Eugenia Huwaida Imtinan | Perangkat keras dan antarmuka layar TFT |

## Introduction

### Masalah

Mengganti lagu atau mengatur volume biasanya mengharuskan pengguna membuka aplikasi di HP atau komputer. Saat belajar atau bekerja, hal ini dapat mengganggu fokus. Pengendali berbasis mikrokontroler dengan satu loop utama juga berisiko tersendat ketika harus membaca tombol, memperbarui layar, dan menunggu respons jaringan sekaligus.

### Solusi

Trackify menyediakan kendali fisik dan layar *now playing* yang terpisah dari HP. FreeRTOS membagi pekerjaan ke beberapa task agar input, layar, dan komunikasi jaringan berjalan konkuren.

### Fitur

- **Tiga sumber kendali:** tombol fisik, Serial Monitor, dan dashboard Node-RED.
- **Perintah pemutaran:** play, pause, next, previous, volume naik, dan volume turun.
- **Antrean lagu:** hingga 10 permintaan lewat `!play <judul> | <artis>`.
- **Layar TFT:** cover album, judul, artis, status, progress bar, volume, jumlah antrean, dan fungsi tombol.
- **Light sleep:** lampu latar dan WiFi dimatikan, sedangkan antrean lagu tetap tersimpan.
- **Pemulihan otomatis:** WiFi dan MQTT disambungkan kembali, serta access token Spotify diperbarui sendiri.
- **Pemantauan sistem:** sisa stack, heap, dan jumlah reconnect dilaporkan setiap 60 detik.

### Modul praktikum yang diterapkan

| Modul | Penerapan |
| :--- | :--- |
| 2. Task Management | Tujuh task dengan prioritas berbeda pada dua core |
| 3. Memory Management & Queue | `command_queue`, `song_queue`, serta pemantauan stack dan heap |
| 4. Deadlock & Synchronization | Mutex untuk data pemutar dan layar, binary semaphore untuk koordinasi sleep |
| 5. Software Timer & Hardware Interrupt | Software timer untuk mode tombol dan buzzer |
| 7. MQTT, HTTP, WiFi | Spotify Web API melalui HTTPS dan dashboard melalui MQTT |
| 8. Power Management | Light sleep dengan wake-up melalui GPIO |
| 9. IoT Platform | Dashboard Node-RED |

## Implementation

### Perangkat keras

| Komponen | Pin ESP32 |
| :--- | :--- |
| Tombol Aksi 1 | GPIO 32 |
| Tombol Aksi 2 | GPIO 33 |
| Tombol Mode | GPIO 25 |
| Tombol Sleep | GPIO 26 |
| Buzzer aktif | GPIO 27 |
| TFT ST7735 1,77" (160 × 128) | SCK 18, SDA 23, CS 5, DC 16, RES 4, BL 17 |

Tombol dihubungkan ke ground dan memakai pull-up internal. ESP32 mendapat daya dari USB.

![Skema rangkaian](docs/images/gambar1_skema_rangkaian.png)

<!-- TODO: tambahkan foto rangkaian asli di docs/images/, lalu tampilkan di sini -->

### Arsitektur perangkat lunak

Task input hanya memasukkan perintah ke queue. `CommandExecutorTask` menjalankannya satu per satu dan menjadi satu-satunya task yang berkomunikasi dengan Spotify.

![Arsitektur task](docs/images/gambar2_arsitektur_freertos.png)

| Task | Core | Prioritas | Stack (byte) | Tugas |
| :--- | :---: | :---: | :---: | :--- |
| `CommandExecutorTask` | 1 | 3 | 8192 | Menjalankan perintah dan sinkronisasi Spotify |
| `ButtonModeTask` | 1 | 2 | 4096 | Membaca tombol aksi dan mode setiap 20 ms |
| `PowerTask` | 1 | 2 | 4096 | Membaca tombol sleep dan menjalankan light sleep |
| `MqttTask` | 0 | 2 | 6144 | Menjaga koneksi WiFi dan MQTT |
| `InputSerialTask` | 0 | 1 | 4096 | Membaca perintah dari Serial Monitor |
| `DisplayTask` | 0 | 1 | 6144 | Memperbarui layar setiap 150 ms |
| `HealthTask` | 0 | 1 | 3072 | Melaporkan stack, heap, dan koneksi |

Alur kerja `CommandExecutorTask`:

![Flowchart CommandExecutorTask](docs/images/gambar3_flowchart_executor.png)

### Library

`Adafruit GFX`, `Adafruit ST7735 and ST7789`, `TJpg_Decoder`, `ArduinoJson`, dan `PubSubClient`. Semuanya diunduh otomatis oleh PlatformIO saat build pertama.

### Cara menjalankan

Prasyarat: PlatformIO, akun Spotify Premium, WiFi 2,4 GHz, dan Node-RED dengan `@flowfuse/node-red-dashboard`.

1. Clone repository ini dan buka dengan PlatformIO.
2. Salin `include/secrets_example.h` menjadi `include/secrets.h`, lalu isi kredensial WiFi dan Spotify. File ini tidak ikut di-commit. Cara mendapatkan refresh token ada di [docs/fase5_spotify.md](docs/fase5_spotify.md).
3. Isi `MQTT_DEVICE_ID` dengan nama yang unik dan sulit ditebak, karena broker bawaannya publik.
4. Build dan upload, lalu buka Serial Monitor pada 115200 baud:
   ```
   pio run -t upload
   pio device monitor
   ```
5. Import `nodered/trackify_flow.json` ke Node-RED dan isi `DEVICE_ID` dengan nilai yang sama. Langkah lengkapnya ada di [docs/fase6_mqtt.md](docs/fase6_mqtt.md).

Tanpa kredensial Spotify, firmware berjalan dalam mode offline yang menyimulasikan pemutaran.

### Cara menggunakan

Tahan tombol Mode selama 1 detik untuk mengganti mode.

| Mode | Aksi 1 | Aksi 2 |
| :--- | :--- | :--- |
| Playback | Play | Pause |
| Track | Next | Previous |
| Volume | Volume +10% | Volume -10% |

Serial Monitor dan topik MQTT `trackify/<device-id>/cmd` menerima perintah yang sama:

| Perintah | Fungsi |
| :--- | :--- |
| `play`, `pause`, `next`, `prev` | Kontrol pemutaran |
| `vol+`, `vol-`, `vol <0-100>` | Pengaturan volume |
| `!play <judul> \| <artis>` | Menambahkan lagu ke antrean. Lagu diputar saat `next`, atau `play` jika tidak ada lagu aktif |
| `health` | Menampilkan laporan kondisi sistem |

Buzzer berbunyi satu kali saat mode berganti atau perangkat bangun. Dua bunyi berarti permintaan gagal, lagu tidak ditemukan, atau antrean penuh.

### Struktur repository

```
include/    header, konfigurasi pin, dan template kredensial
src/        kode firmware, satu file per modul
nodered/    flow dashboard Node-RED
tools/      skrip pengambil refresh token Spotify
docs/       dokumentasi tiap fase, spesifikasi awal, dan gambar
```

## Testing and Evaluation

### Hasil build

Firmware berhasil di-build untuk `esp32dev` pada 3 Desember 2026.

| Memori | Terpakai | Tersedia | Persentase |
| :--- | ---: | ---: | ---: |
| RAM statis | 52.704 byte | 327.680 byte | 16,1% |
| Flash | 1.018.333 byte | 1.310.720 byte | 77,7% |

### Uji fungsional

<!-- TODO: isi kolom Hasil setelah pengujian di alat. Samakan dengan Tabel 13 di laporan. -->

| No. | Pengujian | Hasil yang diharapkan | Hasil |
| :---: | :--- | :--- | :---: |
| T1 | Batas antrean lagu | Permintaan ke-11 ditolak dengan dua bunyi buzzer | Belum diuji |
| T2 | Mode tombol | Mode berganti setelah tombol ditahan 1 detik | Belum diuji |
| T3 | Kontrol Spotify | Spotify menjalankan setiap perintah | Belum diuji |
| T4 | Permintaan lagu | Lagu dari antrean diputar setelah Next | Belum diuji |
| T5 | Sinkronisasi dan tampilan | Layar mengikuti lagu di Spotify dalam sekitar 5 detik | Belum diuji |
| T6 | Dashboard | Perintah dan status sinkron dua arah | Belum diuji |
| T7 | Light sleep | Antrean tetap utuh dan koneksi pulih setelah bangun | Belum diuji |
| T8 | Pemulihan WiFi | WiFi dan MQTT tersambung kembali tanpa reboot | Belum diuji |
| T9 | Ketahanan sistem | Berjalan minimal 70 menit tanpa reboot | Belum diuji |
| T10 | Konkurensi | Tombol dan layar tetap merespons saat permintaan Spotify berjalan | Belum diuji |
| T11 | Umpan balik kegagalan | Dua bunyi buzzer dan notifikasi di dashboard | Belum diuji |

Prosedur uji stabilitas ada di [docs/fase7_stabilitas.md](docs/fase7_stabilitas.md).

### Keterbatasan

- Perubahan dari aplikasi Spotify baru terlihat setelah sinkronisasi berikutnya, hingga sekitar 5 detik.
- Tekanan tombol yang sangat singkat berpotensi tidak terbaca saat enkripsi TLS memakai prosesor secara penuh.
- Perangkat memerlukan akun Spotify Premium, aplikasi Spotify yang aktif, dan koneksi internet.
- Sebagian perangkat pemutar menolak pengaturan volume dari API.
- Koneksi MQTT belum memakai TLS, dan broker bawaan tidak memerlukan login.
- Konsumsi daya pada mode aktif dan sleep belum diukur.

## Conclusion

Trackify menggabungkan FreeRTOS, Spotify Web API, dan MQTT pada satu ESP32. Queue memisahkan penerimaan perintah dari komunikasi jaringan, mutex melindungi data bersama, dan software timer menangani mode tombol serta buzzer. Menempatkan seluruh komunikasi Spotify pada satu task menyederhanakan sinkronisasi, tetapi perintah berikutnya harus menunggu permintaan sebelumnya selesai.

Pengembangan selanjutnya dapat difokuskan pada keamanan MQTT, respons tombol saat jaringan sibuk, dan pengukuran konsumsi daya.

<!-- TODO: tambahkan ringkasan hasil uji setelah pengujian selesai -->

## References

1. Espressif Systems, "ESP32 Series Datasheet." [Online]. Available: <https://www.espressif.com/sites/default/files/documentation/esp32_datasheet_en.pdf>
2. Adafruit Industries, "Adafruit-ST7735-Library," GitHub. [Online]. Available: <https://github.com/adafruit/Adafruit-ST7735-Library>
3. Bodmer, "TJpg_Decoder," GitHub. [Online]. Available: <https://github.com/Bodmer/TJpg_Decoder>
4. B. Blanchon, "ArduinoJson 7 Documentation." [Online]. Available: <https://arduinojson.org/v7/>
5. N. O'Leary, "PubSubClient," GitHub. [Online]. Available: <https://github.com/knolleary/pubsubclient>
6. Espressif Systems, "ESP-IDF FreeRTOS (SMP)," *ESP-IDF Programming Guide v4.4*. [Online]. Available: <https://docs.espressif.com/projects/esp-idf/en/v4.4/esp32/api-guides/freertos-smp.html>
7. FreeRTOS, "FreeRTOS software timers." [Online]. Available: <https://www.freertos.org/Documentation/02-Kernel/02-Kernel-features/05-Software-timers/01-Software-timers>
8. Spotify, "Web API," *Spotify for Developers*. [Online]. Available: <https://developer.spotify.com/documentation/web-api>
9. D. Hardt, Ed., "The OAuth 2.0 Authorization Framework," RFC 6749, Oct. 2012. [Online]. Available: <https://www.rfc-editor.org/rfc/rfc6749>
10. Spotify, "Refreshing tokens," *Spotify for Developers*. [Online]. Available: <https://developer.spotify.com/documentation/web-api/tutorials/refreshing-tokens>
11. A. Banks and R. Gupta, Eds., "MQTT Version 3.1.1," OASIS Standard, Oct. 2014. [Online]. Available: <https://docs.oasis-open.org/mqtt/mqtt/v3.1.1/os/mqtt-v3.1.1-os.html>
12. FlowFuse, "Node-RED Dashboard 2.0." [Online]. Available: <https://dashboard.flowfuse.com/>
13. Espressif Systems, "Sleep Modes," *ESP-IDF Programming Guide v4.4*. [Online]. Available: <https://docs.espressif.com/projects/esp-idf/en/v4.4/esp32/api-reference/system/sleep_modes.html>
14. Spotify, "Start/Resume Playback," *Web API Reference*. [Online]. Available: <https://developer.spotify.com/documentation/web-api/reference/start-a-users-playback>
