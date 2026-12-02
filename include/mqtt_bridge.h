#pragma once
#include <Arduino.h>

// Fase 6: jembatan MQTT antara ESP32 dan dashboard (Node-RED).
//
// Topik (prefix = trackify/<deviceId>):
//   <prefix>/cmd     dashboard -> ESP32   teks perintah, format sama dengan Serial (lihat text_command.h)
//   <prefix>/state   ESP32 -> dashboard   JSON status player, retained
//   <prefix>/status  ESP32 -> dashboard   "online" / "offline" (LWT), retained
//   <prefix>/event   ESP32 -> dashboard   JSON {"level","msg"} untuk notifikasi (error Spotify, antrean penuh, dll)
//
// Objek MQTT hanya disentuh oleh MqttTask. Task lain cukup:
//   - mengubah globalPlayerState lewat markStateDirty() -> state otomatis di-publish
//   - memanggil mqttPublishEvent()                     -> event dititipkan lewat queue

enum MqttEventLevel{
  EVENT_INFO,
  EVENT_WARN,
  EVENT_ERROR
};

void initMqttBridge();   // panggil setelah initWiFi()
bool mqttIsEnabled();
void MqttTask(void * pvParameters);

// Aman dipanggil dari task mana pun (non-blocking). Diabaikan kalau MQTT nonaktif/antrean penuh.
void mqttPublishEvent(MqttEventLevel level, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
