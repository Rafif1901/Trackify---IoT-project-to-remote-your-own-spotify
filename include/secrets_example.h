// TEMPLATE kredensial Trackify (Fase 5 + Fase 6).
// 1. Salin file ini menjadi include/secrets.h (secrets.h sudah di-.gitignore, jangan di-commit).
// 2. Isi nilainya. Spotify: lihat docs/fase5_spotify.md. MQTT: lihat docs/fase6_mqtt.md.
//
// - WiFi kosong                      -> tanpa jaringan sama sekali (executor dummy, tanpa MQTT).
// - WiFi diisi, Spotify kosong       -> executor dummy (MODE OFFLINE) + MQTT/dashboard tetap jalan.
// - WiFi + Spotify diisi             -> kontrol Spotify sungguhan + MQTT/dashboard.
#pragma once

#define WIFI_SSID ""
#define WIFI_PASS ""

#define SPOTIFY_CLIENT_ID ""
#define SPOTIFY_CLIENT_SECRET ""
#define SPOTIFY_REFRESH_TOKEN ""

// ---- MQTT (Fase 6) ----
// Broker publik tanpa login. MQTT_HOST "" = MQTT dimatikan.
#define MQTT_HOST "broker.emqx.io"
#define MQTT_PORT 1883
#define MQTT_USER ""
#define MQTT_PASS ""

// WAJIB dibuat unik karena broker publik dipakai banyak orang.
// Nilai yang sama harus diisi di Node-RED (env var DEVICE_ID di tab "Trackify").
// Kosong = otomatis dari MAC ESP32 (lihat log Serial saat boot).
#define MQTT_DEVICE_ID ""
