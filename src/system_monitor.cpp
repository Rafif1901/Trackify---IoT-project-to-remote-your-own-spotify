#include "system_monitor.h"
#include "wifi_manager.h"
#include "mqtt_bridge.h"
#include "spotify_client.h"
#include "config.h"
#include <WiFi.h>
#include <ArduinoJson.h>

struct MonitoredTask{
  TaskHandle_t handle;
  const char* name;
  uint32_t stackBytes;
  bool warned;  // supaya peringatan stack hanya dikirim sekali (bukan tiap laporan)
};

static MonitoredTask tasks[HEALTH_MAX_TASKS];
static uint8_t taskCount = 0;

static TaskHandle_t healthTaskHandle = NULL;
static SemaphoreHandle_t jsonMutex = NULL;
static char latestJson[HEALTH_JSON_MAX];
static bool jsonPending = false;
static bool heapWarned = false;

void initSystemMonitor(){
  jsonMutex = xSemaphoreCreateMutex();
  latestJson[0] = '\0';
}

void systemMonitorRegisterTask(TaskHandle_t handle, const char* name, uint32_t stackBytes){
  if(handle == NULL || taskCount >= HEALTH_MAX_TASKS){
    return;
  }
  tasks[taskCount++] = {handle, name, stackBytes, false};
}

void systemMonitorRequestReport(){
  if(healthTaskHandle != NULL){
    xTaskNotifyGive(healthTaskHandle);
  }
}

bool systemMonitorTakeJson(char* out, size_t size){
  if(jsonMutex == NULL || xSemaphoreTake(jsonMutex, pdMS_TO_TICKS(20)) != pdTRUE){
    return false;
  }
  bool pending = jsonPending;
  if(pending){
    snprintf(out, size, "%s", latestJson);
    jsonPending = false;
  }
  xSemaphoreGive(jsonMutex);
  return pending;
}

static void formatUptime(char* out, size_t size, uint32_t seconds){
  uint32_t days = seconds / 86400;
  uint32_t h = (seconds / 3600) % 24;
  uint32_t m = (seconds / 60) % 60;
  uint32_t s = seconds % 60;
  if(days > 0){
    snprintf(out, size, "%lud %02lu:%02lu:%02lu", (unsigned long)days, (unsigned long)h, (unsigned long)m, (unsigned long)s);
  }
  else{
    snprintf(out, size, "%02lu:%02lu:%02lu", (unsigned long)h, (unsigned long)m, (unsigned long)s);
  }
}

// Cek ambang batas. Peringatan dikirim saat kondisi BARU terjadi, dan dicatat lagi saat pulih.
static bool checkThresholds(uint32_t freeHeap){
  bool anyWarn = false;

  for(uint8_t i = 0; i < taskCount; i++){
    // Di ESP32 (ESP-IDF), high water mark sudah dalam BYTE
    uint32_t freeStack = uxTaskGetStackHighWaterMark(tasks[i].handle);
    bool low = freeStack < HEALTH_STACK_WARN_BYTES;
    anyWarn |= low;
    if(low && !tasks[i].warned){
      Serial.printf("[Health] [WARN] Stack %s tinggal %lu byte (dari %lu)! Naikkan ukuran stack task ini.\n",
        tasks[i].name, (unsigned long)freeStack, (unsigned long)tasks[i].stackBytes);
      mqttPublishEvent(EVENT_WARN, "Stack %s low: %lu bytes free", tasks[i].name, (unsigned long)freeStack);
    }
    tasks[i].warned = low;
  }

  bool lowHeap = freeHeap < HEALTH_HEAP_WARN_BYTES;
  anyWarn |= lowHeap;
  if(lowHeap && !heapWarned){
    Serial.printf("[Health] [WARN] Free heap tinggal %lu byte! Kemungkinan memory leak.\n", (unsigned long)freeHeap);
    mqttPublishEvent(EVENT_WARN, "Free heap low: %lu bytes", (unsigned long)freeHeap);
  }
  else if(!lowHeap && heapWarned){
    Serial.printf("[Health] Free heap kembali normal (%lu byte)\n", (unsigned long)freeHeap);
  }
  heapWarned = lowHeap;

  return anyWarn;
}

static void buildReport(){
  uint32_t uptimeS = millis() / 1000;
  uint32_t freeHeap = ESP.getFreeHeap();
  uint32_t minHeap = ESP.getMinFreeHeap();     // titik terendah sejak boot
  uint32_t maxBlock = ESP.getMaxAllocHeap();   // blok terbesar (indikator fragmentasi)
  bool wifiUp = wifiIsConnected();
  int rssi = wifiUp ? WiFi.RSSI() : 0;
  bool warn = checkThresholds(freeHeap);

  // ---- Serial ----
  char uptime[24];
  formatUptime(uptime, sizeof(uptime), uptimeS);
  Serial.printf("\n[Health] up %s | heap %lu B (min %lu, max block %lu)\n",
    uptime, (unsigned long)freeHeap, (unsigned long)minHeap, (unsigned long)maxBlock);
  Serial.printf("[Health] WiFi %s (RSSI %d dBm), reconnect WiFi %lu / MQTT %lu | token refresh %lu\n",
    wifiUp ? "up" : "down", rssi,
    (unsigned long)wifiGetReconnectCount(),
    (unsigned long)mqttGetReconnectCount(),
    (unsigned long)spotifyGetTokenRefreshCount());
  Serial.print("[Health] stack free (byte):");
  for(uint8_t i = 0; i < taskCount; i++){
    Serial.printf(" %s=%lu/%lu", tasks[i].name,
      (unsigned long)uxTaskGetStackHighWaterMark(tasks[i].handle), (unsigned long)tasks[i].stackBytes);
  }
  Serial.println();

  // ---- JSON untuk dashboard ----
  JsonDocument doc;
  doc["uptime"] = uptimeS;
  doc["heap"] = freeHeap;
  doc["heapMin"] = minHeap;
  doc["maxBlock"] = maxBlock;
  doc["rssi"] = rssi;
  doc["wifiReconnects"] = wifiGetReconnectCount();
  doc["mqttReconnects"] = mqttGetReconnectCount();
  doc["tokenRefresh"] = spotifyGetTokenRefreshCount();
  doc["warn"] = warn;
  JsonObject stacks = doc["stacks"].to<JsonObject>();
  for(uint8_t i = 0; i < taskCount; i++){
    stacks[tasks[i].name] = uxTaskGetStackHighWaterMark(tasks[i].handle);
  }

  char json[HEALTH_JSON_MAX];
  size_t len = serializeJson(doc, json, sizeof(json));
  if(len == 0 || len >= sizeof(json) - 1){
    Serial.println("[Health] JSON report too large, not published");
    return;
  }

  if(xSemaphoreTake(jsonMutex, pdMS_TO_TICKS(50)) == pdTRUE){
    memcpy(latestJson, json, len + 1);
    jsonPending = true;
    xSemaphoreGive(jsonMutex);
  }
}

void HealthTask(void * pvParameters){
  healthTaskHandle = xTaskGetCurrentTaskHandle();

  // Laporan pertama setelah semua task sempat jalan, lalu periodik.
  // Notifikasi (perintah "health") membangunkan task lebih awal.
  TickType_t waitTicks = pdMS_TO_TICKS(HEALTH_FIRST_REPORT_MS);
  while(true){
    ulTaskNotifyTake(pdTRUE, waitTicks);
    buildReport();
    waitTicks = pdMS_TO_TICKS(HEALTH_REPORT_MS);
  }
}
