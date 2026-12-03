#pragma once
#include <Arduino.h>

//Serial
#define SERIAL_BAUD 115200

//Push Button
#define BTN_ACT1_PIN 32
#define BTN_ACT2_PIN 33
#define BTN_MODE_PIN 25
#define BTN_SLEEP_PIN 26

//Buzzer
#define BUZZER_PIN 27

//TFT 1.77 (Oled)
#define TFT_CS_PIN 5
#define TFT_DC_PIN 16
#define TFT_RST_PIN 4
#define TFT_BL_PIN 17

//System and Capacity
#define CMD_QUEUE_CAP 10
#define SONG_QUEUE_CAP 10
#define TITLE_MAX_LEN 40
#define ARTIST_MAX_LEN 32

//Timing
#define DEBOUNCE_MS 50
#define MODE_HOLD_MS 1000
#define BUZZER_PULSE_MS 100

//Audio dummy
#define VOL_DEFAULT 50
#define VOL_STEP 10
#define VOL_MIN 0
#define VOL_MAX 100

//Durasi lagu dummy (3:20), hanya dipakai di mode offline
#define SONG_DUMMY_DURATION_MS 200000UL

//Teks default kalau belum ada lagu aktif
#define NO_SONG_TITLE "No Song"
#define NO_SONG_ARTIST "-"

//Spotify Web API (Fase 5)
#define SPOTIFY_URI_MAX_LEN 64
#define SPOTIFY_POLL_MS 5000            //interval sync "now playing" dari Spotify
#define SPOTIFY_SYNC_AFTER_CMD_MS 1500  //sync lebih cepat setelah ada perintah
#define WIFI_CHECK_MS 1000              //cek status WiFi selama belum terhubung
#define HTTP_TIMEOUT_MS 8000
#define TLS_HANDSHAKE_TIMEOUT_S 15
#define SPOTIFY_TOKEN_MARGIN_S 60       //refresh access token 60 detik sebelum kedaluwarsa
#define POSITION_DRIFT_MS 1500          //koreksi progress bar hanya kalau selisihnya lebih dari ini

//Cover album
#define ART_URL_MAX_LEN 128
#define ALBUM_ART_MAX_BYTES 16384       //batas ukuran JPEG cover (64x64 biasanya beberapa KB)
#define ALBUM_ART_MAX_TRIES 3           //batas percobaan download per cover

//Stack task (byte)
#define EXECUTOR_STACK_BYTES 8192       //HTTPS/TLS butuh stack lebih besar dari task lain
#define DISPLAY_STACK_BYTES 6144        //decode JPEG cover
#define SPOTIFY_TOKEN_MARGIN_S 60       // refresh access token 60 detik sebelum kedaluwarsa
#define EXECUTOR_STACK_BYTES 8192       // HTTPS/TLS butuh stack lebih besar dari task lain

// MQTT (Fase 6) -- broker & device id ada di secrets.h (lihat app_secrets.h untuk default-nya)
#define MQTT_TOPIC_ROOT "trackify"      // topik: trackify/<deviceId>/{cmd,state,status,event}
#define MQTT_TOPIC_MAX_LEN 64
#define MQTT_BUFFER_BYTES 512           // ukuran paket maks PubSubClient (state JSON ~250 byte)
#define MQTT_KEEPALIVE_S 30             // broker kirim LWT "offline" ~45 dtk setelah ESP32 hilang
#define MQTT_SOCKET_TIMEOUT_S 5         // batas blocking saat connect ke broker
#define MQTT_RECONNECT_MS 5000          // jeda antar percobaan connect ulang
#define MQTT_STATE_MIN_INTERVAL_MS 200  // batasi publish state saat perubahan beruntun
#define MQTT_TASK_PERIOD_MS 50
#define MQTT_EVENT_QUEUE_CAP 8
#define MQTT_EVENT_MAX_LEN 96
#define MQTT_STACK_BYTES 6144           // ArduinoJson + PubSubClient

// Stabilisasi & monitoring (Fase 7)
#define HEALTH_REPORT_MS 60000          // laporan kesehatan (Serial + MQTT) tiap 1 menit
#define HEALTH_FIRST_REPORT_MS 10000    // laporan pertama 10 dtk setelah boot
#define HEALTH_STACK_WARN_BYTES 512     // peringatan kalau sisa stack task < ini
#define HEALTH_HEAP_WARN_BYTES 20000    // peringatan kalau heap bebas < ini (TLS butuh ~40 KB)
#define HEALTH_MAX_TASKS 8
#define HEALTH_JSON_MAX 384
#define HEALTH_STACK_BYTES 3072
#define WIFI_RECOVER_MS 20000           // putus selama ini -> WiFi.begin() ulang (auto-reconnect kadang macet)
#define SLEEP_MQTT_ACK_TIMEOUT_MS 1500  // batas tunggu MqttTask publish "sleep" sebelum WiFi dimatikan
