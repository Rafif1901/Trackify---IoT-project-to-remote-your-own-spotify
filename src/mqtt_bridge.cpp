#include "mqtt_bridge.h"
#include "shared_resources.h"
#include "wifi_manager.h"
#include "spotify_client.h"
#include "text_command.h"
#include "system_monitor.h"
#include "app_secrets.h"
#include "config.h"
#include <WiFi.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <stdarg.h>

#define MQTT_CMD_MAX_LEN 128  // perintah lebih panjang dari ini diabaikan

struct MqttEvent{
  MqttEventLevel level;
  char msg[MQTT_EVENT_MAX_LEN];
};

static WiFiClient netClient;          // TCP biasa (port 1883), terpisah dari TLS client Spotify
static PubSubClient mqtt(netClient);
static QueueHandle_t eventQueue = NULL;
static bool enabled = false;

static char deviceId[32];
static char clientId[48];
static char topicCmd[MQTT_TOPIC_MAX_LEN];
static char topicState[MQTT_TOPIC_MAX_LEN];
static char topicStatus[MQTT_TOPIC_MAX_LEN];
static char topicEvent[MQTT_TOPIC_MAX_LEN];
static char topicHealth[MQTT_TOPIC_MAX_LEN];

// Fase 7: handshake Light Sleep antara PowerTask dan MqttTask
static volatile bool sleepRequested = false;  // PowerTask minta MqttTask pamit ("sleep") lalu disconnect
static volatile bool sleeping = false;        // MqttTask tidak connect ulang sampai bangun
static volatile bool wakeRequested = false;   // setelah bangun: connect secepatnya, tanpa jeda reconnect
static SemaphoreHandle_t sleepAck = NULL;
static volatile uint32_t reconnectCount = 0;

// ---------- helper ----------

static void buildTopic(char* dst, const char* leaf){
  snprintf(dst, MQTT_TOPIC_MAX_LEN, "%s/%s/%s", MQTT_TOPIC_ROOT, deviceId, leaf);
}

// Karakter '/', '+', '#', dan spasi akan merusak struktur topik -> ganti dengan '-'
static void sanitizeDeviceId(char* id){
  for(char* p = id; *p; p++){
    if(*p == '/' || *p == '+' || *p == '#' || *p == ' '){
      *p = '-';
    }
  }
}

static const char* levelName(MqttEventLevel level){
  switch(level){
    case EVENT_INFO:  return "info";
    case EVENT_WARN:  return "warn";
    case EVENT_ERROR: return "error";
    default:          return "info";
  }
}

// ---------- callback pesan masuk (dijalankan di dalam mqtt.loop() -> MqttTask) ----------

static void onMessage(char* topic, byte* payload, unsigned int length){
  if(strcmp(topic, topicCmd) != 0){
    return;
  }
  if(length == 0 || length > MQTT_CMD_MAX_LEN){
    Serial.printf("[MQTT] Ignored command with length %u\n", length);
    return;
  }

  // payload dari PubSubClient tidak diakhiri '\0'
  char text[MQTT_CMD_MAX_LEN + 1];
  memcpy(text, payload, length);
  text[length] = '\0';

  Serial.printf("[%lu] MQTT : received '%s'\n", xTaskGetTickCount(), text);
  handleTextCommand(String(text), "MQTT");
}

// ---------- publish ----------

static bool publishState(){
  PlayerState snapshot;
  if(xSemaphoreTake(mutexState, pdMS_TO_TICKS(50)) != pdTRUE){
    return false;
  }
  snapshot = globalPlayerState;
  globalPlayerState.mqttDirty = false;
  xSemaphoreGive(mutexState);

  JsonDocument doc;
  doc["title"] = snapshot.currentTitle;
  doc["artist"] = snapshot.currentArtist;
  doc["playing"] = snapshot.isPlaying;
  doc["volume"] = snapshot.volume;
  doc["mode"] = getModeName(snapshot.activeMode);
  doc["queued"] = snapshot.queuedCount;
  doc["queueCap"] = SONG_QUEUE_CAP;
  doc["wifi"] = snapshot.wifiConnected;
  doc["backend"] = spotifyIsConfigured() ? "spotify" : "offline";

  char buf[MQTT_BUFFER_BYTES - MQTT_TOPIC_MAX_LEN];
  size_t len = serializeJson(doc, buf, sizeof(buf));
  return mqtt.publish(topicState, (const uint8_t*)buf, len, true);
}

static void publishPendingEvents(){
  MqttEvent ev;
  while(xQueueReceive(eventQueue, &ev, 0) == pdPASS){
    JsonDocument doc;
    doc["level"] = levelName(ev.level);
    doc["msg"] = ev.msg;

    char buf[MQTT_EVENT_MAX_LEN + 64];
    size_t len = serializeJson(doc, buf, sizeof(buf));
    mqtt.publish(topicEvent, (const uint8_t*)buf, len, false);
  }
}

// Fase 7: laporan HealthTask (tidak retained: data lama tidak berguna kalau ESP32 mati)
static void publishHealthIfAvailable(){
  char json[HEALTH_JSON_MAX];
  if(systemMonitorTakeJson(json, sizeof(json))){
    mqtt.publish(topicHealth, json, false);
  }
}

// Fase 7: pamit sebelum Light Sleep. Disconnect yang "bersih" membuat broker TIDAK mengirim LWT,
// jadi status retained tetap "sleep" (bukan "offline") selama ESP32 tidur.
static void handleSleepRequest(){
  if(mqtt.connected()){
    mqtt.publish(topicStatus, "sleep", true);
    mqtt.disconnect();
    Serial.println("[MQTT] Status 'sleep' published, disconnected before Light Sleep");
  }
  sleeping = true;
  sleepRequested = false;
  xSemaphoreGive(sleepAck);
}

static bool connectBroker(){
  static bool everConnected = false;
  const char* user = (MQTT_USER[0] != '\0') ? MQTT_USER : nullptr;
  const char* pass = (MQTT_PASS[0] != '\0') ? MQTT_PASS : nullptr;

  // LWT: kalau ESP32 hilang tanpa pamit, broker yang mem-publish "offline" (retained)
  bool ok = mqtt.connect(clientId, user, pass, topicStatus, 1, true, "offline", true);
  if(!ok){
    Serial.printf("[MQTT] Connect to %s:%d failed (state %d), retry in %d s\n",
      MQTT_HOST, MQTT_PORT, mqtt.state(), MQTT_RECONNECT_MS / 1000);
    return false;
  }

  if(everConnected){
    reconnectCount++;
  }
  everConnected = true;

  mqtt.publish(topicStatus, "online", true);
  mqtt.subscribe(topicCmd, 0);
  Serial.printf("[MQTT] Connected to %s:%d as %s\n", MQTT_HOST, MQTT_PORT, clientId);
  Serial.printf("[MQTT] Subscribed: %s\n", topicCmd);
  return true;
}

// ---------- API publik ----------

void initMqttBridge(){
  enabled = wifiIsConfigured() && MQTT_HOST[0] != '\0';
  if(!enabled){
    Serial.println("[MQTT] Nonaktif (WIFI_SSID atau MQTT_HOST kosong)");
    return;
  }

  if(MQTT_DEVICE_ID[0] != '\0'){
    snprintf(deviceId, sizeof(deviceId), "%s", MQTT_DEVICE_ID);
  }
  else{
    uint8_t mac[6];
    WiFi.macAddress(mac);  // initWiFi() sudah menyalakan WiFi STA
    snprintf(deviceId, sizeof(deviceId), "esp32-%02x%02x%02x", mac[3], mac[4], mac[5]);
  }
  sanitizeDeviceId(deviceId);
  snprintf(clientId, sizeof(clientId), "trackify-%s", deviceId);

  buildTopic(topicCmd, "cmd");
  buildTopic(topicState, "state");
  buildTopic(topicStatus, "status");
  buildTopic(topicEvent, "event");
  buildTopic(topicHealth, "health");

  eventQueue = xQueueCreate(MQTT_EVENT_QUEUE_CAP, sizeof(MqttEvent));
  sleepAck = xSemaphoreCreateBinary();
  if(eventQueue == NULL || sleepAck == NULL){
    Serial.println("[MQTT] Failed to create event queue / sleep semaphore, MQTT disabled");
    enabled = false;
    return;
  }

  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setCallback(onMessage);
  mqtt.setBufferSize(MQTT_BUFFER_BYTES);
  mqtt.setKeepAlive(MQTT_KEEPALIVE_S);
  mqtt.setSocketTimeout(MQTT_SOCKET_TIMEOUT_S);

  Serial.printf("[MQTT] Device ID: %s  (isi nilai ini di Node-RED: env var DEVICE_ID)\n", deviceId);
  Serial.printf("[MQTT] Broker: %s:%d, topic prefix: %s/%s/\n",
    MQTT_HOST, MQTT_PORT, MQTT_TOPIC_ROOT, deviceId);
}

bool mqttIsEnabled(){
  return enabled;
}

uint32_t mqttGetReconnectCount(){
  return reconnectCount;
}

bool mqttPrepareForSleep(uint32_t timeoutMs){
  if(!enabled || sleepAck == NULL){
    return true;
  }
  xSemaphoreTake(sleepAck, 0);  // buang ack basi dari sleep sebelumnya
  sleepRequested = true;
  if(xSemaphoreTake(sleepAck, pdMS_TO_TICKS(timeoutMs)) == pdTRUE){
    return true;
  }
  // MqttTask sedang blocking (mis. connect ke broker): tetap tidur, dashboard akan dapat LWT "offline"
  Serial.println("[MQTT] No sleep ack from MqttTask, continuing (dashboard will get LWT)");
  return false;
}

void mqttResumeAfterSleep(){
  if(!enabled){
    return;
  }
  sleepRequested = false;
  sleeping = false;
  wakeRequested = true;
}

void mqttPublishEvent(MqttEventLevel level, const char* fmt, ...){
  if(!enabled || eventQueue == NULL){
    return;
  }
  MqttEvent ev;
  ev.level = level;
  va_list args;
  va_start(args, fmt);
  vsnprintf(ev.msg, sizeof(ev.msg), fmt, args);
  va_end(args);
  xQueueSend(eventQueue, &ev, 0);  // antrean penuh -> event dibuang, bukan memblokir pemanggil
}

// Satu-satunya task yang menyentuh objek mqtt. Juga mengurus status WiFi di globalPlayerState,
// jadi task ini dibuat setiap kali WiFi dikonfigurasi (meskipun MQTT_HOST kosong).
void MqttTask(void * pvParameters){
  bool wasConnected = false;
  bool attempted = false;
  bool forceState = true;
  uint32_t lastAttemptMs = 0;
  uint32_t lastStateMs = 0;

  while(true){
    wifiUpdateState();
    wifiMaintain();  // Fase 7: restart koneksi WiFi kalau auto-reconnect macet

    if(enabled){
      // Fase 7: PowerTask mau Light Sleep -> pamit dulu ke dashboard
      if(sleepRequested){
        handleSleepRequest();
        wasConnected = false;
      }
      // Fase 7: baru bangun -> connect secepatnya begitu WiFi tersambung
      if(wakeRequested){
        wakeRequested = false;
        attempted = false;
      }

      if(sleeping){
        // Jangan connect ulang di sela-sela pamit dan WiFi dimatikan
      }
      else if(!wifiIsConnected()){
        if(wasConnected){
          mqtt.disconnect();
          wasConnected = false;
          Serial.println("[MQTT] Disconnected (WiFi lost)");
        }
      }
      else{
        if(!mqtt.connected()){
          if(wasConnected){
            wasConnected = false;
            Serial.printf("[MQTT] Connection lost (state %d)\n", mqtt.state());
          }
          uint32_t now = millis();
          if(!attempted || now - lastAttemptMs >= MQTT_RECONNECT_MS){
            attempted = true;
            lastAttemptMs = now;
            if(connectBroker()){
              wasConnected = true;
              forceState = true;  // dashboard langsung dapat state terbaru setelah (re)connect
            }
          }
        }

        if(mqtt.connected()){
          mqtt.loop();
          publishPendingEvents();
          publishHealthIfAvailable();

          uint32_t now = millis();
          if(now - lastStateMs >= MQTT_STATE_MIN_INTERVAL_MS){
            bool dirty = forceState;
            if(!dirty && xSemaphoreTake(mutexState, pdMS_TO_TICKS(50)) == pdTRUE){
              dirty = globalPlayerState.mqttDirty;
              xSemaphoreGive(mutexState);
            }
            if(dirty){
              // Gagal publish -> coba lagi di putaran berikutnya
              forceState = !publishState();
              lastStateMs = now;
            }
          }
        }
      }

      // Event yang menumpuk saat offline sudah basi, jangan dikirim belakangan
      if(!mqtt.connected()){
        xQueueReset(eventQueue);
      }
    }

    // vTaskDelay (bukan DelayUntil) supaya tidak "mengejar" tick yang terlewat setelah Light Sleep
    vTaskDelay(pdMS_TO_TICKS(MQTT_TASK_PERIOD_MS));
  }
}
