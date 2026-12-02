// Satu-satunya pintu masuk ke secrets.h. Semua file yang butuh kredensial include file ini,
// bukan secrets.h langsung, supaya nilai default di bawah selalu ikut.
#pragma once

#if __has_include("secrets.h")
#include "secrets.h"
#else
#error "include/secrets.h tidak ditemukan. Salin include/secrets_example.h menjadi include/secrets.h lalu isi kredensialnya (lihat docs/fase5_spotify.md dan docs/fase6_mqtt.md)."
#endif

// Default Fase 6. secrets.h buatan Fase 5 belum punya define MQTT_*, jadi tetap bisa di-build.
#ifndef MQTT_HOST
#define MQTT_HOST "broker.emqx.io"
#endif

#ifndef MQTT_PORT
#define MQTT_PORT 1883
#endif

// Kosong = tanpa login (broker publik)
#ifndef MQTT_USER
#define MQTT_USER ""
#endif

#ifndef MQTT_PASS
#define MQTT_PASS ""
#endif

// Bagian unik dari topik: trackify/<MQTT_DEVICE_ID>/...
// Kosong = dibuat otomatis dari MAC ESP32 (mis. "esp32-a1b2c3"), lihat log Serial saat boot.
#ifndef MQTT_DEVICE_ID
#define MQTT_DEVICE_ID ""
#endif
