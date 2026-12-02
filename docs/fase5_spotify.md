# Fase 5: WiFi + Spotify Web API (HTTPS + JSON)

Di fase ini executor dummy diganti dengan perintah sungguhan ke Spotify. Tombol, perintah Serial, dan `!play` sekarang mengontrol aplikasi Spotify yang sedang aktif di HP/laptop. Layar TFT juga ikut menampilkan lagu yang benar-benar sedang diputar.

## Ringkasan perubahan

| File | Perubahan |
| :--- | :--- |
| `src/spotify_client.cpp`, `include/spotify_client.h` | **Baru.** Isinya koneksi WiFi, OAuth2 (refresh token → access token), request HTTPS ke Spotify Web API, dan parsing JSON (`ArduinoJson`). |
| `include/spotify_ca.h` | **Baru.** Root CA untuk memverifikasi sertifikat TLS `api.spotify.com` dan `accounts.spotify.com` (tidak memakai `setInsecure()`). |
| `include/secrets_example.h` | **Baru.** Template kredensial. Salinannya, `include/secrets.h`, di-`.gitignore`. |
| `tools/spotify_get_refresh_token.py` | **Baru.** Script sekali jalan untuk mendapatkan refresh token. |
| `src/command_executor.cpp` | Mode online (Spotify) + polling "now playing". Executor dummy lama tetap ada sebagai mode offline. |
| `src/main.cpp` | Memanggil `initSpotifyClient()`. Stack `CommandExecutorTask` dinaikkan ke 8192 byte karena TLS butuh stack besar. |
| `src/power_manager.cpp` | WiFi dimatikan sebelum Light Sleep dan dinyalakan lagi setelah bangun (2 baris). |
| `include/config.h`, `include/app_types.h` | Konstanta Fase 5 dan field `wifiConnected` di `PlayerState`. |
| `platformio.ini` | `bblanchon/ArduinoJson@^7.0.0`. |

## Mode offline vs online

Kalau `include/secrets.h` **kosong**, firmware jalan dalam **mode offline**: perilakunya sama persis dengan Fase 0–4 (executor dummy). Jadi anggota tim yang tidak punya kredensial Spotify tetap bisa mengetes tombol, layar, dan sleep.

Log saat boot menunjukkan mode yang aktif:

```
[Spotify] secrets.h belum diisi -> MODE OFFLINE (executor dummy Fase 0-4)
[CommandExecutorTask] set to receive command (OFFLINE mode).
```

## Setup (sekali saja)

**Prasyarat:** akun **Spotify Premium**, karena endpoint kontrol playback menolak akun Free dengan HTTP 403.

1. **Buat Spotify app.** Buka <https://developer.spotify.com/dashboard>, pilih **Create app**, lalu:
   - Isi **Redirect URI** persis `http://127.0.0.1:8888/callback`. Spotify tidak menerima `localhost`, harus `127.0.0.1`.
   - Centang **Web API**.
   - Kalau akun Spotify yang dipakai berbeda dengan akun pemilik app, tambahkan email akun itu di **Settings → User Management**. App dalam *development mode* hanya bisa dipakai user yang terdaftar.
2. **Ambil Client ID dan Client Secret** dari halaman **Settings** app tersebut.
3. **Ambil refresh token** dengan menjalankan script berikut di laptop:
   ```
   python tools/spotify_get_refresh_token.py
   ```
   Masukkan Client ID dan Client Secret, lalu login dan setujui akses di browser. Script akan mencetak baris `#define SPOTIFY_REFRESH_TOKEN "..."`.
4. **Isi kredensial.** Salin `include/secrets_example.h` menjadi `include/secrets.h` (kalau belum ada), lalu isi SSID, password WiFi, Client ID, Client Secret, dan refresh token. **Jangan commit file ini.**
5. **Build dan upload** seperti biasa, lalu buka Serial Monitor (115200).

> ESP32 hanya bisa tersambung ke WiFi **2.4 GHz**. Hotspot HP harus diset ke 2.4 GHz.

## Cara kerja

```
Serial / Tombol ──► command_queue ──► CommandExecutorTask ──HTTPS──► Spotify Web API
                                          │      ▲
                                          │      └── polling GET /me/player tiap 5 dtk
                                          ▼
                                 globalPlayerState (mutexState) ──► DisplayTask
```

- **Semua request HTTPS dijalankan oleh `CommandExecutorTask` saja.** Akibatnya tidak pernah ada dua koneksi TLS bersamaan dan tidak perlu mutex tambahan untuk jaringan.
- **`mutexState` tidak dipegang selama request HTTPS.** Satu request bisa memakan waktu sekitar 1 detik. Executor baru mengunci mutex setelah ada hasil, hanya untuk meng-update state. Dengan begitu `DisplayTask` dan `ButtonModeTask` tidak ikut tertahan.
- **Executor menunggu perintah dengan timeout.** `xQueueReceive` memakai timeout sampai jadwal sync berikutnya. Kalau ada perintah, perintah itu dieksekusi dan sync berikutnya dijadwalkan 1,5 detik kemudian, karena Spotify butuh jeda sebelum statusnya ter-update. Kalau timeout, executor melakukan sync "now playing": judul, artis, play/pause, dan volume ditarik ke `globalPlayerState`. Layar hanya di-redraw kalau ada yang berubah.
- **Access token** (berlaku 1 jam) di-refresh otomatis 60 detik sebelum kedaluwarsa. Kalau Spotify membalas 401, token di-refresh dan request diulang sekali.

### Perilaku tiap perintah (mode online)

| Perintah | Yang dilakukan |
| :--- | :--- |
| `PLAY` | Kalau Spotify tidak sedang memutar apa pun **dan** `song_queue` berisi lagu: cari lagu terdepan lalu putar. Selain itu: `PUT /me/player/play` (resume). |
| `PAUSE` | `PUT /me/player/pause` |
| `NEXT` | Kalau `song_queue` berisi lagu: cari dan putar lagu terdepan. Kalau kosong: `POST /me/player/next`. |
| `PREV` | `POST /me/player/previous` |
| `VOL+` / `VOL-` | `PUT /me/player/volume?volume_percent=...` (±10%, batas 0–100) |
| `!play judul \| artis` | Tetap hanya masuk `song_queue` (maksimal 10, sama seperti Fase 1). Lagu baru dicari dan diputar saat `PLAY`/`NEXT`. |

Pencarian lagu memakai `GET /v1/search`. Kalau artis diisi, pencarian dicoba ketat dulu (`track:<judul> artist:<artis>`). Kalau tidak ada hasil, dicoba lagi dengan pencarian bebas.

Lagu baru dikeluarkan dari `song_queue` **setelah berhasil diputar**, jadi lagu tidak hilang kalau jaringan sedang gagal. Lagu yang memang tidak ditemukan di Spotify langsung dibuang dari antrean (log `[WARN]`, 2x beep) supaya tidak menyumbat lagu berikutnya.

### Error dan buzzer

Setiap perintah yang gagal mencetak `[ERROR]` beserta alasannya di Serial Monitor dan membunyikan **2x beep**. Penyebab yang paling sering:

| Log | Penyebab / solusi |
| :--- | :--- |
| `no active Spotify device` | Buka Spotify di HP/laptop dan putar lagu sekali supaya device-nya aktif. |
| `forbidden (Premium required / device rejected command)` | Akun bukan Premium. Bisa juga device menolak perintah, misalnya **volume tidak bisa diatur dari API kalau yang aktif adalah aplikasi Spotify di HP**. Coba dengan Spotify desktop/web player. |
| `auth failed` | Client ID/Secret atau refresh token salah. Jalankan ulang script token. |
| `WiFi not connected` | Cek SSID/password dan pastikan jaringannya 2.4 GHz. |
| `network/HTTP error` + `[Spotify] ... failed: ...` | Koneksi atau TLS gagal. Kalau terus-menerus gagal di tahap TLS, kemungkinan rantai sertifikat Spotify berubah (lihat bagian di bawah). |

## Skenario uji (Spec §7 no. 4)

1. Buka Spotify di laptop dan putar lagu apa saja.
2. Nyalakan ESP32. Di Serial Monitor harus muncul `[WiFi] Connected`, lalu `Access token refreshed`, lalu `[Spotify] Now playing: ...`. Layar TFT menampilkan judul yang sama.
3. Kirim `pause` dan `play`. Spotify di laptop harus ikut berhenti dan lanjut.
4. Kirim `next` dan `prev`. Lagu di laptop berganti, dan sekitar 1,5 detik kemudian judul di layar ikut berubah.
5. Kirim `vol+` dan `vol-`. Volume di laptop berubah 10%.
6. Kirim `!play Blinding Lights | The Weeknd` lalu `next`. Lagu tersebut harus langsung diputar dan `Q:` di layar berkurang.
7. Ganti lagu langsung dari laptop. Dalam waktu sekitar 5 detik, layar ESP32 ikut ter-update.
8. Tekan tombol sleep, lalu bangunkan lagi. Setelah bangun harus muncul `[WiFi] Reconnecting after sleep...`, lalu `[WiFi] Connected`, lalu sync berjalan lagi.

## Catatan untuk fase berikutnya

- **Fase 6 (MQTT).** Dashboard cukup mengirim `CommandData` ke `command_queue` yang sama, executor tidak perlu diubah. Tambahkan field `mqttDirty` di `PlayerState`. Titik yang pas untuk men-set-nya adalah lambda `modifyState(...)` di `command_executor.cpp`, karena semua perubahan state lewat situ. Kredensial MQTT bisa ditambahkan ke `secrets.h` / `secrets_example.h`.
- **Fase 7 (stabilisasi).**
  - Sudah ada: refresh token otomatis (jadwal dan retry saat 401), WiFi mati/nyala lagi di sekitar Light Sleep, dan `WiFi.setAutoReconnect(true)`.
  - Belum ada: reconnect MQTT, monitoring stack/heap, dan uji jalan lebih dari 1 jam.
  - Kalau Spotify mengirim refresh token baru, token itu hanya disimpan di RAM. Kalau ternyata perlu, simpan ke NVS (`Preferences`).
- **Prioritas task.** `CommandExecutorTask` (prio 3, core 1) memakai CPU cukup berat saat handshake TLS. Ini terjadi setiap request, termasuk polling tiap 5 detik. Kalau saat dites tekanan tombol singkat kadang tidak terbaca, turunkan prioritas executor atau pindahkan ke core 0.
- **Rantai sertifikat TLS.** `include/spotify_ca.h` berisi root CA yang dicek pada 2 Des 2026. Kalau Spotify mengganti CA dan koneksi mulai gagal, cek rantainya dengan:
  ```
  openssl s_client -connect api.spotify.com:443 -servername api.spotify.com -showcerts
  ```
  Lakukan juga untuk `accounts.spotify.com`, lalu tambahkan PEM root CA yang baru ke `spotify_ca.h`.
- **Flash** sekarang terpakai sekitar 74% (WiFi + TLS). Kalau Fase 6/7 membuatnya penuh, tambahkan `board_build.partitions = huge_app.csv` di `platformio.ini`.
