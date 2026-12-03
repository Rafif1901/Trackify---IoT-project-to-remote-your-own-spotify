# Fase 6: MQTT + Dashboard Node-RED

Di fase ini Trackify bisa dikontrol dan dipantau dari dashboard web (Node-RED Dashboard 2.0) lewat MQTT. Dashboard menampilkan lagu yang sedang diputar, status play/pause, volume, mode tombol, isi antrean, dan status online/offline ESP32. Dashboard juga bisa mengirim perintah yang sama seperti Serial Monitor: play/pause/next/prev, volume (tombol + slider), dan request lagu (`!play`).

## Ringkasan perubahan

| File | Perubahan |
| :--- | :--- |
| `src/mqtt_bridge.cpp`, `include/mqtt_bridge.h` | **Baru.** `MqttTask`: koneksi ke broker (PubSubClient), subscribe perintah, publish state/status/event, reconnect otomatis, LWT. |
| `src/wifi_manager.cpp`, `include/wifi_manager.h` | **Baru.** Koneksi WiFi dipindah dari `spotify_client.cpp` supaya MQTT tetap jalan walaupun kredensial Spotify kosong. |
| `src/text_command.cpp`, `include/text_command.h` | **Baru.** Parser perintah teks yang dipakai bersama oleh Serial dan MQTT. Tambah perintah `vol <0-100>`. |
| `include/app_secrets.h` | **Baru.** Satu pintu untuk `secrets.h` + nilai default MQTT (jadi `secrets.h` lama dari Fase 5 tetap bisa di-build). |
| `nodered/trackify_flow.json` | **Baru.** Flow Node-RED siap import (dashboard + logika MQTT). |
| `src/serial_input.cpp` | Parsing dipindah ke `text_command.cpp`. |
| `src/command_executor.cpp` | `CMD_VOL_SET`; error Spotify & lagu tidak ditemukan dikirim sebagai event ke dashboard; status WiFi sekarang diurus `MqttTask`. |
| `include/app_types.h`, `include/shared_resources.h` | `CMD_VOL_SET`, `CommandData.value`, `PlayerState.mqttDirty`, helper `markStateDirty()`. |
| `src/main.cpp` | Urutan init `initWiFi()` → `initSpotifyClient()` → `initMqttBridge()`, membuat `MqttTask`. |
| `include/config.h`, `include/secrets_example.h`, `platformio.ini` | Konstanta MQTT, kredensial MQTT, `knolleary/PubSubClient@^2.8`. |

## Cara kerja

```
                    ┌──────────── trackify/<id>/cmd ◄──────────── Node-RED (tombol/slider/form)
                    ▼
 Serial ──► handleTextCommand() ──► command_queue / song_queue ──► CommandExecutorTask ──► Spotify
 Tombol ─────────────────────────► command_queue                          │
                                                                          ▼
                    globalPlayerState (mutexState) ── markStateDirty() ──┬─► DisplayTask (stateDirty)
                                                                         └─► MqttTask   (mqttDirty)
                                                                                 │
 Node-RED ◄── trackify/<id>/state (retained) ◄───────────────────────────────────┤
 Node-RED ◄── trackify/<id>/status "online"/"offline" (retained + LWT) ◄─────────┤
 Node-RED ◄── trackify/<id>/event (notifikasi) ◄── mqttPublishEvent() ◄──────────┘
```

- **Perintah dari dashboard masuk ke antrean yang sama** dengan tombol dan Serial. Executor tidak perlu tahu sumbernya (di log tercetak `from MQTT`).
- **Hanya `MqttTask` yang menyentuh objek MQTT.** Task lain cukup memanggil `markStateDirty()` (state otomatis di-publish) atau `mqttPublishEvent()` (dititipkan lewat queue). Tidak perlu mutex tambahan untuk MQTT.
- **Dua flag dirty terpisah.** `stateDirty` di-clear oleh `DisplayTask`, `mqttDirty` di-clear oleh `MqttTask`, jadi keduanya tidak saling "mencuri" update.
- `MqttTask` jalan di **core 0** (prio 2) supaya tidak berebut CPU dengan handshake TLS executor di core 1. Koneksi MQTT memakai `WiFiClient` biasa (port 1883), terpisah dari `WiFiClientSecure` Spotify.
- Publish state dibatasi maksimal 1x per 200 ms; perubahan beruntun digabung jadi satu publish.

## Mode jaringan

| `secrets.h` | Executor | MQTT/Dashboard |
| :--- | :--- | :--- |
| WiFi kosong | Dummy (offline) | Nonaktif |
| WiFi diisi, Spotify kosong | Dummy (offline) | **Aktif**, cocok untuk tes dashboard tanpa akun Premium |
| WiFi + Spotify diisi | Spotify sungguhan | **Aktif** |
| `MQTT_HOST ""` | (sesuai baris di atas) | Nonaktif |

## Topik & payload

Prefix: `trackify/<deviceId>`. `deviceId` = `MQTT_DEVICE_ID` di `secrets.h`, atau otomatis `esp32-xxxxxx` dari MAC kalau kosong.

| Topik | Arah | Payload | Retained |
| :--- | :--- | :--- | :--- |
| `trackify/<id>/cmd` | Dashboard → ESP32 | Teks, format sama dengan Serial: `play`, `pause`, `next`, `prev`, `vol+`, `vol-`, `vol 70`, `!play Judul \| Artis` | **Tidak boleh** |
| `trackify/<id>/state` | ESP32 → Dashboard | JSON status player (contoh di bawah) | Ya |
| `trackify/<id>/status` | ESP32 → Dashboard | `online` / `offline` (LWT) | Ya |
| `trackify/<id>/event` | ESP32 → Dashboard | `{"level":"info\|warn\|error","msg":"..."}` | Tidak |

Contoh `state`:

```json
{"title":"Blinding Lights","artist":"The Weeknd","playing":true,"volume":60,"mode":"PLAYBACK","queued":1,"queueCap":10,"wifi":true,"backend":"spotify"}
```

Contoh `event` yang dikirim ESP32:

- `info`: `Queued (1/10): Blinding Lights - The Weeknd`, `Playing from queue: ...`
- `warn`: `Song queue full ...`, `Not found on Spotify: ...`, `Unknown command: ...`, `Format: vol <0-100>`
- `error`: `Spotify next failed: no active Spotify device ...` (pengganti 2x beep buzzer untuk pengguna dashboard)

> Perintah **jangan** dikirim dengan flag retained. Kalau retained, broker akan mengirim ulang perintah lama setiap kali ESP32 reconnect.

## Setup

### 1. Firmware

1. Kalau belum ada, salin `include/secrets_example.h` menjadi `include/secrets.h`. Kalau `secrets.h` sudah ada dari Fase 5, tambahkan blok `// ---- MQTT (Fase 6) ----` dari `secrets_example.h`. Tanpa blok itu firmware tetap jalan dengan broker default `broker.emqx.io` dan device id dari MAC.
2. Isi `MQTT_DEVICE_ID` dengan nama yang **unik dan sulit ditebak**, misalnya `trackify-kel5-x7q2`. Broker publik dipakai banyak orang, dan siapa pun yang tahu device id bisa mengirim perintah.
3. Build & upload, buka Serial Monitor (115200). Harus muncul:
   ```
   [MQTT] Device ID: trackify-kel5-x7q2  (isi nilai ini di Node-RED: env var DEVICE_ID)
   [MQTT] Broker: broker.emqx.io:1883, topic prefix: trackify/trackify-kel5-x7q2/
   [WiFi] Connected (IP 192.168.x.x)
   [MQTT] Connected to broker.emqx.io:1883 as trackify-trackify-kel5-x7q2
   [MQTT] Subscribed: trackify/trackify-kel5-x7q2/cmd
   ```

### 2. Node-RED

Diuji dengan Node-RED 4.1 + `@flowfuse/node-red-dashboard` 1.38 (Dashboard 2.0).

1. Install Node.js (LTS), lalu Node-RED:
   ```
   npm install -g --unsafe-perm node-red
   node-red
   ```
2. Buka editor di <http://127.0.0.1:1880>. Menu ☰ → **Manage palette** → **Install** → cari `@flowfuse/node-red-dashboard` → Install.
3. Menu ☰ → **Import** → **select a file to import** → pilih `nodered/trackify_flow.json` → **Import**.
4. **Isi DEVICE_ID**: double click tab **Trackify** → bagian **Environment Variables** → ubah `DEVICE_ID` dari `ganti-dengan-device-id` menjadi device id ESP32 (sama persis dengan yang tercetak di Serial Monitor) → **Done**.
5. Klik **Deploy**, lalu buka dashboard di <http://127.0.0.1:1880/dashboard/trackify>. Dashboard juga bisa dibuka dari HP di jaringan yang sama lewat `http://<IP-laptop>:1880/dashboard/trackify`.

> Lupa device id? Node **Filter DEVICE_ID** di editor menampilkan status kuning berisi device id lain yang terlihat di broker, misalnya `terlihat: esp32-a1b2c3`.

### 3. Tes tanpa Node-RED (opsional)

Pakai [MQTTX](https://mqttx.app) (GUI) atau `mosquitto_pub`/`mosquitto_sub`:

```
mosquitto_sub -h broker.emqx.io -t "trackify/<id>/#" -v
mosquitto_pub -h broker.emqx.io -t "trackify/<id>/cmd" -m "vol 30"
mosquitto_pub -h broker.emqx.io -t "trackify/<id>/cmd" -m "!play Blinding Lights | The Weeknd"
```

## Skenario uji

1. Nyalakan ESP32. Di dashboard, **Perangkat** menunjukkan `🟢 <id> (online)` dan Now Playing terisi.
2. Klik **Play/Pause/Next/Prev**. Serial Monitor menampilkan `Executor received [...] from MQTT`, dan Spotify (atau executor dummy) ikut berubah.
3. Geser **slider Volume** lalu lepas. Serial: `VOL SET`, volume Spotify berubah ke nilai slider.
4. Isi form **Request Lagu** lalu **Tambah ke antrean**. Notifikasi hijau `Queued (1/10): ...` muncul, **Antrean** bertambah. Klik **Next**, lagu diputar dan antrean berkurang.
5. Tekan tombol fisik (play/pause/mode). Dashboard ikut berubah dalam waktu < 1 detik (Status, Mode tombol).
6. Ganti lagu langsung dari aplikasi Spotify. Dalam ~5 detik dashboard ikut berubah (dari polling Spotify Fase 5).
7. Tutup aplikasi Spotify lalu klik **Next** di dashboard. Notifikasi merah `Error: Spotify next failed: no active Spotify device ...` muncul.
8. Cabut daya ESP32. Dalam ~45 detik **Perangkat** berubah menjadi `🔴 ... (offline)` (LWT). Nyalakan lagi, kembali online.
9. Tekan tombol sleep, lalu bangunkan. Serial: `[WiFi] Reconnecting after sleep...` → `[WiFi] Connected` → `[MQTT] Connected ...`, dashboard kembali online.

## Catatan & keterbatasan

- **Keamanan broker publik.** Tanpa login dan tanpa TLS: siapa pun yang tahu device id bisa membaca state dan mengirim perintah. Untuk demo cukup pakai device id yang sulit ditebak. Kalau nanti perlu lebih aman, ganti ke broker dengan login/TLS (mis. HiveMQ Cloud): isi `MQTT_HOST/USER/PASS`, ganti `WiFiClient` di `mqtt_bridge.cpp` dengan `WiFiClientSecure`, dan aktifkan TLS di node broker Node-RED.
- **Sleep.** WiFi dimatikan saat Light Sleep tanpa pamit ke broker, jadi dashboard baru menampilkan `offline` setelah keepalive habis (~45 detik).
- **Panjang perintah** maksimal 128 karakter. Karakter `|` di judul/artis diganti `/` oleh form dashboard karena `|` adalah pemisah judul dan artis.
- **Flash** sekarang terpakai sekitar 75%.

## Catatan untuk Fase 7

- Sudah ada: reconnect MQTT otomatis (tiap 5 detik), LWT `offline`, state langsung di-publish ulang setelah reconnect.
- Belum ada: monitoring stack/heap (`uxTaskGetStackHighWaterMark` untuk `MQTT` dan `COMMAND`), uji jalan > 1 jam dengan dashboard terbuka.
- Opsional: publish `status` = `sleep` sebelum Light Sleep supaya dashboard tidak menunggu LWT, dan indikator MQTT di layar TFT.
