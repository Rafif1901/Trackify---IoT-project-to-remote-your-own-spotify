#pragma once
#include <Arduino.h>

// Fase 6: WiFi dipisah dari Spotify supaya MQTT tetap bisa jalan di mode offline
// (WiFi diisi tapi kredensial Spotify kosong).

void initWiFi();
bool wifiIsConfigured();   // WIFI_SSID di secrets.h tidak kosong
bool wifiIsConnected();

// Sinkronkan globalPlayerState.wifiConnected dengan status WiFi (dipanggil berkala oleh MqttTask)
void wifiUpdateState();

// Fase 7: mulai ulang koneksi kalau putus terlalu lama (dipanggil berkala oleh MqttTask)
void wifiMaintain();
uint32_t wifiGetReconnectCount();  // jumlah tersambung ulang setelah sempat putus (termasuk setelah sleep)

// Dipanggil PowerTask sebelum/sesudah Light Sleep (WiFi harus dimatikan sebelum sleep)
void networkPrepareForSleep();
void networkResumeAfterSleep();
