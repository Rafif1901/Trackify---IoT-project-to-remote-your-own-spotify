#include "spotify_client.h"
#include "spotify_ca.h"
#include "wifi_manager.h"
#include "app_secrets.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
static const char* API_BASE = "https://api.spotify.com/v1";
static const char* TOKEN_URL = "https://accounts.spotify.com/api/token";

static WiFiClientSecure tlsClient;
static bool configured = false;
static String accessToken;
static String refreshToken;
static uint32_t tokenExpiresAtMs = 0;
static volatile uint32_t tokenRefreshCount = 0;  // Fase 7: bukti auto-refresh saat uji > 1 jam

// Fase 7: refresh token baru dari Spotify disimpan di NVS supaya tetap dipakai setelah restart.
// Kunci "src" menyimpan token dari secrets.h saat itu: kalau secrets.h diganti, token NVS diabaikan.
static const char* NVS_NAMESPACE = "spotify";

// ---------- helper ----------

static bool isBlank(const char* s){
  return s == nullptr || s[0] == '\0';
}

static void copyText(char* dst, size_t size, const char* src){
  snprintf(dst, size, "%s", src ? src : "");
}

static String urlEncode(const char* s){
  static const char hex[] = "0123456789ABCDEF";
  String out;
  out.reserve(strlen(s) * 3);
  for(const unsigned char* p = (const unsigned char*)s; *p; p++){
    unsigned char c = *p;
    if(isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~'){
      out += (char)c;
    }
    else{
      out += '%';
      out += hex[c >> 4];
      out += hex[c & 0x0F];
    }
  }
  return out;
}

static bool tokenExpired(){
  return accessToken.isEmpty() || (int32_t)(millis() - tokenExpiresAtMs) >= 0;
}

static void logErrorBody(int code, const String &body){
  // Body error Spotify berupa JSON pendek berisi alasan; dipotong biar log tidak kepanjangan
  Serial.printf("  [Spotify] HTTP %d: %s\n", code, body.substring(0, 200).c_str());
}

// ---------- refresh token di NVS (Fase 7) ----------

static void loadSavedRefreshToken(){
  Preferences prefs;
  if(!prefs.begin(NVS_NAMESPACE, true)){
    return;  // namespace belum pernah dibuat -> pakai token dari secrets.h
  }
  String savedFor = prefs.getString("src", "");
  String saved = prefs.getString("rt", "");
  prefs.end();

  if(saved.length() > 0 && savedFor == SPOTIFY_REFRESH_TOKEN){
    refreshToken = saved;
    Serial.println("[Spotify] Using refresh token saved in NVS");
  }
}

static void saveRefreshToken(const String &token){
  Preferences prefs;
  if(!prefs.begin(NVS_NAMESPACE, false)){
    Serial.println("[Spotify] [WARN] Cannot open NVS, new refresh token kept in RAM only");
    return;
  }
  prefs.putString("src", SPOTIFY_REFRESH_TOKEN);
  prefs.putString("rt", token);
  prefs.end();
  Serial.println("[Spotify] New refresh token saved to NVS");
}

static void clearSavedRefreshToken(){
  Preferences prefs;
  if(prefs.begin(NVS_NAMESPACE, false)){
    prefs.clear();
    prefs.end();
  }
}

uint32_t spotifyGetTokenRefreshCount(){
  return tokenRefreshCount;
}

// ---------- init ----------
// Koneksi WiFi sekarang diurus wifi_manager (Fase 6); initWiFi() harus dipanggil lebih dulu.

void initSpotifyClient(){
  configured = wifiIsConfigured() && !isBlank(SPOTIFY_CLIENT_ID) &&
               !isBlank(SPOTIFY_CLIENT_SECRET) && !isBlank(SPOTIFY_REFRESH_TOKEN);

  if(!configured){
    Serial.println("[Spotify] Kredensial Spotify belum diisi -> MODE OFFLINE (executor dummy Fase 0-4)");
    return;
  }

  refreshToken = SPOTIFY_REFRESH_TOKEN;
  loadSavedRefreshToken();
  tlsClient.setCACert(SPOTIFY_ROOT_CA);
  tlsClient.setHandshakeTimeout(TLS_HANDSHAKE_TIMEOUT_S);
}

bool spotifyIsConfigured(){
  return configured;
}

// ---------- OAuth2: refresh token -> access token ----------

static SpotifyStatus refreshAccessToken(){
  HTTPClient http;
  http.setReuse(false);
  if(!http.begin(tlsClient, TOKEN_URL)){
    return SPOTIFY_HTTP_ERROR;
  }
  http.setConnectTimeout(HTTP_TIMEOUT_MS);
  http.setTimeout(HTTP_TIMEOUT_MS);
  http.setAuthorization(SPOTIFY_CLIENT_ID, SPOTIFY_CLIENT_SECRET);  // Basic base64(id:secret)
  http.addHeader("Content-Type", "application/x-www-form-urlencoded");

  String body = "grant_type=refresh_token&refresh_token=" + urlEncode(refreshToken.c_str());
  int code = http.POST(body);
  String resp = (code > 0) ? http.getString() : String();
  http.end();

  if(code != 200){
    accessToken = "";
    if(code < 0){
      Serial.printf("  [Spotify] Token request failed: %s\n", HTTPClient::errorToString(code).c_str());
      return SPOTIFY_HTTP_ERROR;
    }
    logErrorBody(code, resp);
    bool authFailed = (code == 400 || code == 401);
    // Fase 7: token dari NVS ditolak (mis. dicabut) -> kembali ke token secrets.h untuk request berikutnya
    if(authFailed && refreshToken != SPOTIFY_REFRESH_TOKEN){
      Serial.println("  [Spotify] Saved refresh token rejected, falling back to secrets.h token");
      refreshToken = SPOTIFY_REFRESH_TOKEN;
      clearSavedRefreshToken();
    }
    return authFailed ? SPOTIFY_AUTH_FAILED : SPOTIFY_HTTP_ERROR;
  }

  JsonDocument doc;
  if(deserializeJson(doc, resp)){
    return SPOTIFY_BAD_RESPONSE;
  }

  accessToken = doc["access_token"] | "";
  uint32_t expiresIn = doc["expires_in"] | 3600;
  if(accessToken.isEmpty()){
    return SPOTIFY_BAD_RESPONSE;
  }
  if(expiresIn > SPOTIFY_TOKEN_MARGIN_S){
    expiresIn -= SPOTIFY_TOKEN_MARGIN_S;
  }
  tokenExpiresAtMs = millis() + expiresIn * 1000UL;

  // Spotify kadang mengirim refresh token baru. Fase 7: simpan juga ke NVS supaya
  // tetap dipakai setelah restart (token lama bisa saja sudah tidak berlaku).
  const char* newRefresh = doc["refresh_token"] | "";
  if(!isBlank(newRefresh) && refreshToken != newRefresh){
    refreshToken = newRefresh;
    saveRefreshToken(refreshToken);
  }
  tokenRefreshCount++;

  Serial.printf("  [Spotify] Access token refreshed (valid %lu s)\n", (unsigned long)expiresIn);
  return SPOTIFY_OK;
}

// ---------- request generik ke Spotify Web API ----------

// method: "GET"/"PUT"/"POST". respBody boleh nullptr kalau isi respons tidak dibutuhkan.
static SpotifyStatus apiRequest(const char* method, const String &path, const String &jsonBody,
                                int &httpCode, String* respBody){
  httpCode = 0;
  if(!configured){
    return SPOTIFY_NOT_CONFIGURED;
  }
  if(!wifiIsConnected()){
    return SPOTIFY_NO_WIFI;
  }

  for(int attempt = 0; attempt < 2; attempt++){
    if(tokenExpired()){
      SpotifyStatus s = refreshAccessToken();
      if(s != SPOTIFY_OK){
        return s;
      }
    }

    HTTPClient http;
    http.setReuse(false);  // tlsClient dipakai bergantian ke 2 host berbeda, jangan keep-alive
    if(!http.begin(tlsClient, String(API_BASE) + path)){
      return SPOTIFY_HTTP_ERROR;
    }
    http.setConnectTimeout(HTTP_TIMEOUT_MS);
    http.setTimeout(HTTP_TIMEOUT_MS);
    http.addHeader("Authorization", "Bearer " + accessToken);

    int code;
    if(jsonBody.length() > 0){
      http.addHeader("Content-Type", "application/json");
      code = http.sendRequest(method, jsonBody);
    }
    else{
      // HTTPClient tidak mengirim Content-Length untuk body kosong,
      // padahal Spotify membalas 411 Length Required untuk PUT/POST tanpa header itu.
      if(strcmp(method, "GET") != 0){
        http.addHeader("Content-Length", "0");
      }
      code = http.sendRequest(method, (uint8_t*)nullptr, 0);
    }
    httpCode = code;

    if(code == 401 && attempt == 0){
      // access token ditolak (kedaluwarsa/dicabut) -> refresh lalu ulangi sekali
      http.end();
      accessToken = "";
      continue;
    }

    if(code < 0){
      Serial.printf("  [Spotify] %s %s failed: %s\n", method, path.c_str(),
        HTTPClient::errorToString(code).c_str());
      http.end();
      return SPOTIFY_HTTP_ERROR;
    }

    String resp = http.getString();
    http.end();

    if(code >= 200 && code < 300){
      if(respBody){
        *respBody = resp;
      }
      return SPOTIFY_OK;
    }

    logErrorBody(code, resp);
    switch(code){
      case 401: return SPOTIFY_AUTH_FAILED;
      case 403: return SPOTIFY_FORBIDDEN;
      case 404: return SPOTIFY_NO_ACTIVE_DEVICE;
      case 429: return SPOTIFY_RATE_LIMITED;
      default:  return SPOTIFY_HTTP_ERROR;
    }
  }
  return SPOTIFY_AUTH_FAILED;
}

static SpotifyStatus playerCommand(const char* method, const char* path, const String &jsonBody = String()){
  int code;
  return apiRequest(method, path, jsonBody, code, nullptr);
}

// ---------- kontrol playback ----------

SpotifyStatus spotifyPlay(){
  return playerCommand("PUT", "/me/player/play");
}

SpotifyStatus spotifyPlayUri(const char* uri){
  JsonDocument doc;
  doc["uris"].to<JsonArray>().add(uri);
  String body;
  serializeJson(doc, body);
  return playerCommand("PUT", "/me/player/play", body);
}

SpotifyStatus spotifyPause(){
  return playerCommand("PUT", "/me/player/pause");
}

SpotifyStatus spotifyNext(){
  return playerCommand("POST", "/me/player/next");
}

SpotifyStatus spotifyPrevious(){
  return playerCommand("POST", "/me/player/previous");
}

SpotifyStatus spotifySetVolume(int percent){
  String path = "/me/player/volume?volume_percent=" + String(percent);
  return playerCommand("PUT", path.c_str());
}

// ---------- pencarian lagu ----------

static SpotifyStatus searchOnce(const String &query, SpotifyTrack &out){
  String path = "/search?type=track&limit=1&market=from_token&q=" + urlEncode(query.c_str());
  String resp;
  int code;
  SpotifyStatus s = apiRequest("GET", path, String(), code, &resp);
  if(s != SPOTIFY_OK){
    return s;
  }

  JsonDocument filter;
  filter["tracks"]["items"][0]["uri"] = true;
  filter["tracks"]["items"][0]["name"] = true;
  filter["tracks"]["items"][0]["artists"][0]["name"] = true;

  JsonDocument doc;
  if(deserializeJson(doc, resp, DeserializationOption::Filter(filter))){
    return SPOTIFY_BAD_RESPONSE;
  }

  JsonObject item = doc["tracks"]["items"][0];
  const char* uri = item["uri"] | "";
  if(isBlank(uri)){
    return SPOTIFY_NOT_FOUND;
  }
  copyText(out.uri, sizeof(out.uri), uri);
  copyText(out.title, sizeof(out.title), item["name"] | "");
  copyText(out.artist, sizeof(out.artist), item["artists"][0]["name"] | "Unknown Artist");
  return SPOTIFY_OK;
}

SpotifyStatus spotifySearchTrack(const char* title, const char* artist, SpotifyTrack &out){
  bool hasArtist = !isBlank(artist) && strcmp(artist, "Unknown Artist") != 0;

  if(hasArtist){
    // Coba pencarian ketat dulu (field filter), kalau kosong pakai pencarian bebas
    SpotifyStatus s = searchOnce(String("track:") + title + " artist:" + artist, out);
    if(s != SPOTIFY_NOT_FOUND){
      return s;
    }
    return searchOnce(String(title) + " " + artist, out);
  }
  return searchOnce(String(title), out);
}

// ---------- sinkronisasi now playing ----------

SpotifyStatus spotifyGetPlayback(SpotifyPlayback &out){
  out.hasTrack = false;
  out.isPlaying = false;
  out.volume = -1;
  out.durationMs = 0;
  out.positionMs = 0;
  out.title[0] = '\0';
  out.artist[0] = '\0';
  out.artUrl[0] = '\0';

  String resp;
  int code;
  SpotifyStatus s = apiRequest("GET", "/me/player?market=from_token&additional_types=track,episode",
                               String(), code, &resp);
  if(s != SPOTIFY_OK){
    return s;
  }
  if(code == 204 || resp.length() == 0){
    return SPOTIFY_OK;  // tidak ada playback aktif
  }

  JsonDocument filter;
  filter["is_playing"] = true;
  filter["progress_ms"] = true;
  filter["item"]["duration_ms"] = true;
  filter["device"]["volume_percent"] = true;
  filter["item"]["name"] = true;
  filter["item"]["artists"][0]["name"] = true;  // lagu
  filter["item"]["show"]["name"] = true;        // podcast
  filter["item"]["album"]["images"][0]["url"] = true;  // cover lagu (urutan besar -> kecil)
  filter["item"]["images"][0]["url"] = true;           // cover episode podcast

  JsonDocument doc;
  if(deserializeJson(doc, resp, DeserializationOption::Filter(filter))){
    return SPOTIFY_BAD_RESPONSE;
  }

  out.isPlaying = doc["is_playing"] | false;
  if(doc["device"]["volume_percent"].is<int>()){
    out.volume = doc["device"]["volume_percent"].as<int>();
  }

  JsonObject item = doc["item"];
  if(!item.isNull()){
    out.hasTrack = true;
    out.durationMs = item["duration_ms"] | 0;
    out.positionMs = doc["progress_ms"] | 0;
    copyText(out.title, sizeof(out.title), item["name"] | "Unknown");
    JsonVariant trackArtist = item["artists"][0]["name"];
    const char* artist = trackArtist.is<const char*>()
      ? trackArtist.as<const char*>()
      : (item["show"]["name"] | "Unknown Artist");
    copyText(out.artist, sizeof(out.artist), artist);

    // Ambil gambar paling akhir = paling kecil (64x64), cukup untuk layar 160x128
    JsonArray images = item["album"]["images"].is<JsonArray>()
      ? item["album"]["images"].as<JsonArray>()
      : item["images"].as<JsonArray>();
    if(!images.isNull() && images.size() > 0){
      copyText(out.artUrl, sizeof(out.artUrl), images[images.size() - 1]["url"] | "");
    }
  }
  return SPOTIFY_OK;
}

// ---------- download gambar cover ----------

int spotifyDownloadImage(const char* url, uint8_t* buf, size_t cap){
  if(!configured || isBlank(url) || WiFi.status() != WL_CONNECTED){
    return -1;
  }

  // Cover di-host di CDN (i.scdn.co) dengan CA berbeda dari api.spotify.com.
  // Isinya gambar publik tanpa token, jadi verifikasi sertifikat dilewati.
  WiFiClientSecure imgClient;
  imgClient.setInsecure();
  imgClient.setHandshakeTimeout(TLS_HANDSHAKE_TIMEOUT_S);

  HTTPClient http;
  http.setReuse(false);
  if(!http.begin(imgClient, url)){
    return -1;
  }
  http.setConnectTimeout(HTTP_TIMEOUT_MS);
  http.setTimeout(HTTP_TIMEOUT_MS);

  int code = http.GET();
  if(code != 200){
    Serial.printf("  [Spotify] Album art download failed: %d\n", code);
    http.end();
    return -1;
  }

  int total = http.getSize();  // -1 kalau server tidak kirim Content-Length
  if(total > (int)cap){
    Serial.printf("  [Spotify] Album art too big (%d bytes)\n", total);
    http.end();
    return -1;
  }

  WiFiClient* stream = http.getStreamPtr();
  size_t received = 0;
  uint32_t lastData = millis();
  while(total < 0 || received < (size_t)total){
    size_t avail = stream->available();
    if(avail > 0){
      if(received + avail > cap){
        http.end();
        return -1;
      }
      received += stream->readBytes(buf + received, avail);
      lastData = millis();
    }
    else if(!stream->connected() || millis() - lastData > HTTP_TIMEOUT_MS){
      break;
    }
    else{
      vTaskDelay(pdMS_TO_TICKS(2));
    }
  }
  http.end();

  if(received == 0 || (total >= 0 && received != (size_t)total)){
    return -1;
  }
  return (int)received;
}

const char* spotifyStatusText(SpotifyStatus status){
  switch(status){
    case SPOTIFY_OK:               return "OK";
    case SPOTIFY_NOT_CONFIGURED:   return "secrets.h not configured";
    case SPOTIFY_NO_WIFI:          return "WiFi not connected";
    case SPOTIFY_AUTH_FAILED:      return "auth failed (check client id/secret/refresh token)";
    case SPOTIFY_NO_ACTIVE_DEVICE: return "no active Spotify device (open Spotify on phone/laptop)";
    case SPOTIFY_FORBIDDEN:        return "forbidden (Premium required / device rejected command)";
    case SPOTIFY_NOT_FOUND:        return "track not found";
    case SPOTIFY_RATE_LIMITED:     return "rate limited, try again later";
    case SPOTIFY_HTTP_ERROR:       return "network/HTTP error";
    case SPOTIFY_BAD_RESPONSE:     return "invalid response from Spotify";
    default:                       return "unknown error";
  }
}
