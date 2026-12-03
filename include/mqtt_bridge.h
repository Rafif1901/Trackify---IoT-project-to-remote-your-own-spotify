#pragma once
#include <Arduino.h>

// Fase 6: jembatan MQTT antara ESP32 dan dashboard (Node-RED).
//
// Topik (prefix = trackify/<deviceId>):
//   <prefix>/cmd     dashboard -> ESP32   teks perintah, format sama dengan Serial (lihat text_command.h)
//   <prefix>/state   ESP32 -> dashboard   JSON status player, retained
//   <prefix>/status  ESP32 -> dashboard   "online" / "offline" (LWT), retained
//   <prefix>/event   ESP32 -> dashboard   JSON {"level","msg"} untuk notifikasi (error Spotify, antrean penuh, dll)
//   <prefix>/health  ESP32 -> dashboard   JSON kesehatan sistem tiap 1 menit (Fase 7, lihat system_monitor.h)
//   status juga bisa bernilai "sleep" (Fase 7): ESP32 sedang Light Sleep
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

// Fase 7 (dipanggil PowerTask):
//   sebelum sleep -> MqttTask publish status "sleep" (retained) lalu disconnect bersih (tanpa LWT).
//                    Menunggu maks timeoutMs; false kalau MqttTask tidak sempat menjawab.
//   setelah bangun -> MqttTask connect ulang secepatnya begitu WiFi tersambung.
bool mqttPrepareForSleep(uint32_t timeoutMs);
void mqttResumeAfterSleep();
uint32_t mqttGetReconnectCount();  // jumlah connect ulang ke broker setelah koneksi pertama

// Aman dipanggil dari task mana pun (non-blocking). Diabaikan kalau MQTT nonaktif/antrean penuh.
void mqttPublishEvent(MqttEventLevel level, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
