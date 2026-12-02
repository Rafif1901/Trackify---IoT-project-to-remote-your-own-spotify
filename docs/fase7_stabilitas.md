# Fase 7: Stabilisasi, Monitoring & Uji Jangka Panjang

Fase ini tidak menambah fitur yang terlihat oleh pengguna. Fokusnya membuat sistem tetap jalan lama tanpa crash dan bisa dibuktikan lewat data. Isinya ada empat:

1. **Monitoring kesehatan sistem**: sisa stack setiap task, heap, uptime, sinyal WiFi, dan jumlah reconnect. Datanya tampil di Serial Monitor dan dashboard.
2. **Sleep yang rapi**: ESP32 pamit ke dashboard sebelum Light Sleep, lalu langsung reconnect setelah bangun.
3. **Pemulihan WiFi**: koneksi dimulai ulang kalau auto-reconnect bawaan ESP32 macet.
4. **Refresh token disimpan di NVS**: kalau Spotify mengirim refresh token baru, token itu tetap dipakai setelah restart.

Hal yang sudah ada sejak Fase 5–6 dan tetap dipakai: refresh access token otomatis (60 detik sebelum kedaluwarsa, dan diulang saat dapat HTTP 401), reconnect MQTT tiap 5 detik, dan LWT `offline`.

## Ringkasan perubahan

| File | Perubahan |
| :--- | :--- |
| `src/system_monitor.cpp`, `include/system_monitor.h` | **Baru.** `HealthTask` (core 0, prio 1, stack 3072 byte): laporan kesehatan tiap 60 detik, peringatan kalau stack atau heap menipis. |
| `src/mqtt_bridge.cpp`, `include/mqtt_bridge.h` | Publish `trackify/<id>/health`, handshake sleep (`mqttPrepareForSleep` / `mqttResumeAfterSleep`), penghitung reconnect MQTT, dan memanggil `wifiMaintain()`. |
| `src/wifi_manager.cpp`, `include/wifi_manager.h` | `wifiMaintain()` untuk restart koneksi kalau putus lebih dari 20 detik, penghitung reconnect WiFi, dan flag sleep. |
| `src/power_manager.cpp` | Sebelum sleep: pamit ke MQTT dulu, baru WiFi dimatikan. Setelah bangun: MQTT langsung reconnect. |
| `src/spotify_client.cpp`, `include/spotify_client.h` | Refresh token baru disimpan ke NVS (`Preferences`), ada fallback ke token `secrets.h`, dan penghitung refresh token. |
| `src/text_command.cpp`, `include/text_command.h` | Perintah baru `health`. |
| `src/main.cpp` | Membuat `HealthTask` dan mendaftarkan semua task untuk dipantau. |
| `include/config.h` | Konstanta `HEALTH_*`, `WIFI_RECOVER_MS`, `SLEEP_MQTT_ACK_TIMEOUT_MS`. |
| `nodered/trackify_flow.json` | Grup baru **Kesehatan Sistem** dan status 💤 sleep. |

## 1. Monitoring kesehatan sistem

`HealthTask` membuat laporan 10 detik setelah boot, lalu **setiap 60 detik**. Contoh di Serial Monitor:

```
[Health] up 01:02:05 | heap 154320 B (min 121880, max block 110580)
[Health] WiFi up (RSSI -61 dBm), reconnect WiFi 1 / MQTT 2 | token refresh 1
[Health] stack free (byte): COMMAND=2900/8192 BUTTON=2600/4096 POWER=2700/4096 SERIAL=2500/4096 DISPLAY=2300/4096 MQTT=2100/6144 HEALTH=1500/3072
```

| Nilai | Arti | Yang perlu diperhatikan |
| :--- | :--- | :--- |
| `heap` | Heap bebas saat ini | Harus stabil. Kalau turun terus dari jam ke jam, berarti ada **memory leak**. |
| `min` | Heap terendah sejak boot | Titik paling kritis, biasanya saat handshake TLS. Jangan sampai mendekati 0. |
| `max block` | Blok heap terbesar | Kalau jauh lebih kecil dari `heap`, heap terfragmentasi. TLS butuh blok besar (sekitar 40 KB). |
| `stack free` | Sisa stack **paling sedikit** yang pernah terjadi (*high water mark*) per task, dalam **byte**, dari total stack | Di bawah sekitar 512 byte berarti rawan *stack overflow*, jadi naikkan ukuran stack task itu. Jauh di atas 2 KB berarti stack bisa dikecilkan untuk menghemat RAM. |
| `reconnect WiFi / MQTT` | Berapa kali tersambung ulang setelah sempat putus (termasuk setelah sleep) | Naik sedikit itu wajar. Kalau naik terus tanpa sebab, sinyal atau broker bermasalah. |
| `token refresh` | Berapa kali access token Spotify berhasil di-refresh | Setelah lebih dari 1 jam harus **minimal 2** (sekali saat boot, sekali setelah sekitar 59 menit). Ini bukti auto-refresh berjalan. |

**Peringatan otomatis.** Kalau sisa stack suatu task di bawah 512 byte, atau heap bebas di bawah 20.000 byte, Serial mencetak `[Health] [WARN] ...` dan dashboard menampilkan notifikasi. Peringatan hanya dikirim sekali saat kondisi itu pertama terjadi, tidak berulang di setiap laporan.

**Laporan saat itu juga:** kirim `health` lewat Serial Monitor atau topik MQTT `cmd`.

**Topik MQTT:** `trackify/<id>/health` (tidak retained), berisi JSON:

```json
{"uptime":3725,"heap":154320,"heapMin":121880,"maxBlock":110580,"rssi":-61,
 "wifiReconnects":1,"mqttReconnects":2,"tokenRefresh":1,"warn":false,
 "stacks":{"COMMAND":2900,"BUTTON":2600,"POWER":2700,"SERIAL":2500,"DISPLAY":2300,"MQTT":2100,"HEALTH":1500}}
```

Dashboard Node-RED menampilkannya di grup **Kesehatan Sistem**: uptime, heap, sinyal WiFi, reconnect, refresh token, 3 task dengan sisa stack paling sedikit, dan kondisi (✅ Normal / ⚠️).

## 2. Light Sleep yang rapi

Sebelumnya, dashboard baru tahu ESP32 tidur setelah broker mengirim LWT `offline`, sekitar 45 detik kemudian, dan statusnya juga tidak membedakan "tidur" dengan "mati".

Alurnya sekarang:

```
PowerTask                                   MqttTask
   │ tombol sleep ditekan                      │
   ├── mqttPrepareForSleep() ── sleepRequested ─►│ publish status "sleep" (retained)
   │        (tunggu maks 1,5 dtk)              │ disconnect bersih (broker TIDAK kirim LWT)
   │◄──────────────────────── sleepAck ────────┤ sleeping = true (jangan connect ulang)
   ├── networkPrepareForSleep()  (WiFi off)
   ├── esp_light_sleep_start()
   │   ... tidur ...
   ├── networkResumeAfterSleep() (WiFi on)
   └── mqttResumeAfterSleep() ────────────────►│ connect secepatnya (tanpa jeda 5 dtk)
                                               │ publish "online" + state terbaru
```

- Dashboard langsung menampilkan **💤 sleep**, bukan 🔴 offline.
- Kalau MqttTask sedang blocking (misalnya baru mencoba connect ke broker) dan tidak menjawab dalam 1,5 detik, ESP32 **tetap tidur**. Dashboard lalu menerima LWT `offline` seperti sebelumnya.
- Hanya MqttTask yang menyentuh objek MQTT. PowerTask cukup memberi sinyal lewat flag dan semaphore, jadi aturan Fase 6 tetap terjaga.

## 3. Pemulihan WiFi

`WiFi.setAutoReconnect(true)` kadang tidak tersambung lagi, misalnya setelah router atau hotspot dimatikan cukup lama. Karena itu `wifiMaintain()` (dipanggil MqttTask tiap 50 ms) akan menjalankan `WiFi.disconnect()` lalu `WiFi.begin()` ulang **kalau WiFi masih putus 20 detik setelah percobaan terakhir**. Log yang muncul:

```
[WiFi] Still disconnected after 20 s, restarting connection...
```

Selama Light Sleep fungsi ini tidak melakukan apa-apa, supaya tidak bentrok dengan PowerTask.

## 4. Refresh token di NVS

Spotify kadang mengembalikan **refresh token baru** saat refresh. Sebelumnya token baru itu hanya disimpan di RAM, jadi setelah restart ESP32 kembali memakai token lama dari `secrets.h`, yang bisa saja sudah tidak berlaku.

- Token baru disimpan ke NVS (namespace `spotify`) dan dipakai lagi saat boot. Log-nya: `[Spotify] Using refresh token saved in NVS`.
- Token di NVS hanya dipakai kalau `SPOTIFY_REFRESH_TOKEN` di `secrets.h` **masih sama** dengan saat token itu disimpan. Jadi kalau kamu mengganti token di `secrets.h`, token baru itulah yang dipakai.
- Kalau token dari NVS ditolak Spotify (HTTP 400/401), firmware kembali ke token `secrets.h` dan menghapus isi NVS.

## Prosedur uji (Spec §7 no. 6)

Siapkan ESP32 dengan kredensial WiFi, Spotify, dan MQTT lengkap. Buka Serial Monitor (115200) dan dashboard Node-RED. **Simpan log Serial Monitor** sebagai bukti, misalnya dari terminal PowerShell: `pio device monitor | Tee-Object -FilePath log_fase7.txt`.

### A. Putus-sambung WiFi

1. Saat semuanya tersambung, matikan hotspot atau router.
2. Harapan: muncul `[WiFi] Disconnected` dan `[MQTT] Disconnected (WiFi lost)`, perintah Spotify gagal dengan 2x beep, dan **tidak ada crash/reboot**.
3. Biarkan mati lebih dari 30 detik. Log `[WiFi] Still disconnected after 20 s, restarting connection...` muncul berkala.
4. Nyalakan lagi hotspot. Dalam sekitar 20 detik muncul `[WiFi] Connected` dan `[MQTT] Connected`, dashboard kembali 🟢, dan `reconnect WiFi` di laporan bertambah 1.

### B. Sleep lalu langsung tekan tombol

1. Tekan tombol sleep. Dashboard harus menampilkan **💤 sleep dalam 1–2 detik**, dan di Serial muncul `[MQTT] Status 'sleep' published...`.
2. Bangunkan ESP32, lalu **langsung** tekan tombol aksi (misalnya PLAY).
3. Harapan: tidak crash. Perintah pertama mungkin gagal (`WiFi not connected`, 2x beep) karena WiFi belum tersambung, dan itu wajar. Setelah sekitar 2–5 detik dashboard kembali 🟢 dan perintah berikutnya berhasil.
4. Ulangi 5–10 kali berturut-turut.

### C. Jalan lebih dari 1 jam

1. Biarkan sistem menyala **minimal 70 menit** dengan Spotify memutar lagu dan dashboard terbuka. Sesekali kirim perintah dari tombol, Serial, atau dashboard.
2. Catat laporan `[Health]` di menit ke-1, 30, 60, dan 70, lalu isi tabel berikut untuk laporan:

| Menit | Uptime | Heap bebas | Heap min | Max block | Stack terendah (task) | Token refresh | Reconnect WiFi/MQTT |
| :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| 1 | | | | | | | |
| 30 | | | | | | | |
| 60 | | | | | | | |
| 70 | | | | | | | |

3. Kriteria lulus:
   - Uptime terus naik (tidak pernah kembali ke 0, artinya **tidak ada reboot**).
   - `token refresh` minimal **2** setelah menit ke-60, dan perintah Spotify tetap berhasil setelahnya.
   - Heap bebas **tidak turun terus-menerus**. Naik-turun sedikit itu normal.
   - Tidak ada `[Health] [WARN]`.

## Catatan & saran lanjutan

- **Ukuran stack.** Setelah uji lebih dari 1 jam, lihat nilai `stack free`. Task yang sisanya jauh di atas 2 KB bisa dikecilkan stack-nya di `main.cpp` atau `config.h` untuk menghemat RAM. Sisakan margin minimal sekitar 1 KB.
- **Tombol kadang tidak terbaca saat TLS.** `CommandExecutorTask` (prio 3, core 1) memakai CPU cukup berat saat handshake TLS, dan ini juga terjadi di polling tiap 5 detik. Kalau di uji B atau C tekanan tombol singkat sering tidak terbaca, coba naikkan prioritas `ButtonModeTask` di atas executor (misalnya 4). Task tombol hanya bekerja sebentar tiap 20 ms, jadi aman dijadikan prioritas lebih tinggi.
- **Flash** sekarang terpakai sekitar 75,7%. Kalau penuh, tambahkan `board_build.partitions = huge_app.csv` di `platformio.ini`.
- **Menghapus token di NVS secara manual:** cukup ganti `SPOTIFY_REFRESH_TOKEN` di `secrets.h`. Token NVS lama otomatis diabaikan.
