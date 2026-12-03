#include "wifi_manager.h"
#include "shared_resources.h"
#include "app_secrets.h"
#include "config.h"
#include <WiFi.h>

static bool configured = false;

// Fase 7
static volatile bool sleeping = false;        // true antara networkPrepareForSleep() dan networkResumeAfterSleep()
static uint32_t lastBeginMs = 0;              // kapan WiFi.begin() terakhir dipanggil
static uint32_t disconnectedSinceMs = 0;      // 0 = sedang terhubung
static bool everConnected = false;
static volatile uint32_t reconnectCount = 0;  // berapa kali tersambung LAGI setelah sempat putus

static void beginConnection(){
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  lastBeginMs = millis();
}

void initWiFi(){
  configured = WIFI_SSID[0] != '\0';
  if(!configured){
    Serial.println("[WiFi] WIFI_SSID kosong -> tanpa jaringan (Spotify & MQTT nonaktif)");
    return;
  }

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  beginConnection();
  disconnectedSinceMs = millis();
  Serial.printf("[WiFi] Connecting to \"%s\" (non-blocking)...\n", WIFI_SSID);
}

bool wifiIsConfigured(){
  return configured;
}

bool wifiIsConnected(){
  return configured && WiFi.status() == WL_CONNECTED;
}

uint32_t wifiGetReconnectCount(){
  return reconnectCount;
}

void wifiUpdateState(){
  static bool lastConnected = false;
  bool connected = wifiIsConnected();
  if(connected == lastConnected){
    return;
  }
  lastConnected = connected;

  if(connected){
    if(everConnected){
      reconnectCount++;
    }
    everConnected = true;
    disconnectedSinceMs = 0;
    Serial.printf("[WiFi] Connected (IP %s, RSSI %d dBm)\n", WiFi.localIP().toString().c_str(), WiFi.RSSI());
  }
  else{
    disconnectedSinceMs = millis();
    Serial.println("[WiFi] Disconnected");
  }

  if(xSemaphoreTake(mutexState, pdMS_TO_TICKS(100)) == pdTRUE){
    globalPlayerState.wifiConnected = connected;
    markStateDirty(globalPlayerState);
    xSemaphoreGive(mutexState);
  }
}

// Fase 7: auto-reconnect bawaan ESP32 kadang "macet" (mis. router restart / sinyal hilang lama).
// Kalau masih putus WIFI_RECOVER_MS setelah percobaan terakhir, mulai ulang koneksi dari awal.
void wifiMaintain(){
  if(!configured || sleeping || wifiIsConnected() || disconnectedSinceMs == 0){
    return;
  }
  uint32_t now = millis();
  if(now - lastBeginMs < WIFI_RECOVER_MS){
    return;
  }
  Serial.printf("[WiFi] Still disconnected after %lu s, restarting connection...\n",
    (unsigned long)((now - disconnectedSinceMs) / 1000));
  WiFi.disconnect();
  beginConnection();
}

void networkPrepareForSleep(){
  if(!configured){
    return;
  }
  sleeping = true;
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
}

void networkResumeAfterSleep(){
  if(!configured){
    return;
  }
  WiFi.mode(WIFI_STA);
  beginConnection();
  sleeping = false;
  Serial.println("[WiFi] Reconnecting after sleep...");
}
