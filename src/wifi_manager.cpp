#include "wifi_manager.h"
#include "shared_resources.h"
#include "app_secrets.h"
#include <WiFi.h>

static bool configured = false;

void initWiFi(){
  configured = WIFI_SSID[0] != '\0';
  if(!configured){
    Serial.println("[WiFi] WIFI_SSID kosong -> tanpa jaringan (Spotify & MQTT nonaktif)");
    return;
  }

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.printf("[WiFi] Connecting to \"%s\" (non-blocking)...\n", WIFI_SSID);
}

bool wifiIsConfigured(){
  return configured;
}

bool wifiIsConnected(){
  return configured && WiFi.status() == WL_CONNECTED;
}

void wifiUpdateState(){
  static bool lastConnected = false;
  bool connected = wifiIsConnected();
  if(connected == lastConnected){
    return;
  }
  lastConnected = connected;

  if(connected){
    Serial.printf("[WiFi] Connected (IP %s)\n", WiFi.localIP().toString().c_str());
  }
  else{
    Serial.println("[WiFi] Disconnected");
  }

  if(xSemaphoreTake(mutexState, pdMS_TO_TICKS(100)) == pdTRUE){
    globalPlayerState.wifiConnected = connected;
    markStateDirty(globalPlayerState);
    xSemaphoreGive(mutexState);
  }
}

void networkPrepareForSleep(){
  if(!configured){
    return;
  }
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
}

void networkResumeAfterSleep(){
  if(!configured){
    return;
  }
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.println("[WiFi] Reconnecting after sleep...");
}
