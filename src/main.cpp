#include <Arduino.h>
#include "config.h"
#include "shared_resources.h"
#include "command_executor.h"
#include "serial_input.h"
#include "buzzer_feedback.h"
#include "button_mode.h"
#include "display_ui.h"
#include "power_manager.h"
#include "spotify_client.h"
#include "wifi_manager.h"
#include "mqtt_bridge.h"
#include "system_monitor.h"

// Catatan: di ESP32, ukuran stack xTaskCreatePinnedToCore dalam BYTE (bukan word)
const uint32_t STACK_WORDS = 4096;

TaskHandle_t xCommandTaskHandle = NULL;
TaskHandle_t xSerialTaskHandle = NULL;
TaskHandle_t xButtonTaskHandle = NULL;
TaskHandle_t xDisplayTaskHandle = NULL;
TaskHandle_t xPowerTaskHandle = NULL;
TaskHandle_t xMqttTaskHandle = NULL;
TaskHandle_t xHealthTaskHandle = NULL;

void setup(){
  Serial.begin(SERIAL_BAUD);
  vTaskDelay(pdMS_TO_TICKS(300));
  Serial.println("\n=== TRACKIFY IoT Controller ===");

  if(!initSharedResources()){
    while(1);
  }
  if(!initBuzzerFeedback()){
    while(1);
  }
  if(!initButtonMode()){
    while(1);
  }

  initDisplayUI();
  initPowerManager();
  initWiFi();           // Fase 6: WiFi dipisah dari Spotify, mulai koneksi (non-blocking)
  initSpotifyClient();  // Fase 5: butuh initWiFi() lebih dulu
  initMqttBridge();     // Fase 6: butuh initWiFi() lebih dulu (device id dari MAC)
  initSystemMonitor();  // Fase 7: monitoring stack & heap

  const UBaseType_t PRIO_COMMAND = 3;
  const UBaseType_t PRIO_BUTTON = 2;
  const UBaseType_t PRIO_POWER = 2;
  const UBaseType_t PRIO_MQTT = 2;
  const UBaseType_t PRIO_SERIAL = 1;
  const UBaseType_t PRIO_DISPLAY = 1;

  xTaskCreatePinnedToCore(CommandExecutorTask, "COMMAND", EXECUTOR_STACK_BYTES, NULL, PRIO_COMMAND, &xCommandTaskHandle, 1);
  xTaskCreatePinnedToCore(ButtonModeTask, "BUTTON", STACK_WORDS, NULL, PRIO_BUTTON, &xButtonTaskHandle, 1);
  xTaskCreatePinnedToCore(PowerTask, "POWER", STACK_WORDS, NULL, PRIO_POWER, &xPowerTaskHandle, 1);
  xTaskCreatePinnedToCore(InputSerialTask, "SERIAL", STACK_WORDS, NULL, PRIO_SERIAL, &xSerialTaskHandle, 0);
  xTaskCreatePinnedToCore(DisplayTask, "DISPLAY", DISPLAY_STACK_BYTES, NULL, PRIO_DISPLAY, &xDisplayTaskHandle, 0);

  // Fase 6: MqttTask juga mengurus status WiFi, jadi dibuat setiap kali WiFi dikonfigurasi
  // (core 0 supaya tidak berebut CPU dengan handshake TLS executor di core 1)
  if(wifiIsConfigured()){
    xTaskCreatePinnedToCore(MqttTask, "MQTT", MQTT_STACK_BYTES, NULL, PRIO_MQTT, &xMqttTaskHandle, 0);
  }

  // Fase 7: HealthTask memantau sisa stack semua task di atas + heap (prio terendah, core 0)
  const UBaseType_t PRIO_HEALTH = 1;
  xTaskCreatePinnedToCore(HealthTask, "HEALTH", HEALTH_STACK_BYTES, NULL, PRIO_HEALTH, &xHealthTaskHandle, 0);

  systemMonitorRegisterTask(xCommandTaskHandle, "COMMAND", EXECUTOR_STACK_BYTES);
  systemMonitorRegisterTask(xButtonTaskHandle, "BUTTON", STACK_WORDS);
  systemMonitorRegisterTask(xPowerTaskHandle, "POWER", STACK_WORDS);
  systemMonitorRegisterTask(xSerialTaskHandle, "SERIAL", STACK_WORDS);
  systemMonitorRegisterTask(xDisplayTaskHandle, "DISPLAY", DISPLAY_STACK_BYTES);
  systemMonitorRegisterTask(xMqttTaskHandle, "MQTT", MQTT_STACK_BYTES);  // diabaikan kalau NULL
  systemMonitorRegisterTask(xHealthTaskHandle, "HEALTH", HEALTH_STACK_BYTES);

  Serial.println("[Init] All tasks have been successfully created.\n");
}

void loop(){
  vTaskDelay(portMAX_DELAY);
}