#pragma once
#include <Arduino.h>
#include "config.h"

// Fase 5: WiFi + Spotify OAuth2 (refresh token) + Spotify Web API via HTTPS/JSON.
// Semua fungsi request (spotifyPlay, spotifyGetPlayback, dst.) bersifat blocking
// (bisa ~1 detik) dan HANYA boleh dipanggil dari CommandExecutorTask.

enum SpotifyStatus{
  SPOTIFY_OK,
  SPOTIFY_NOT_CONFIGURED,   // kredensial Spotify kosong -> mode offline
  SPOTIFY_NO_WIFI,
  SPOTIFY_AUTH_FAILED,      // refresh token / client secret salah
  SPOTIFY_NO_ACTIVE_DEVICE, // tidak ada aplikasi Spotify yang aktif (HTTP 404)
  SPOTIFY_FORBIDDEN,        // HTTP 403: bukan Premium, atau device menolak (mis. volume di HP)
  SPOTIFY_NOT_FOUND,        // hasil pencarian lagu kosong
  SPOTIFY_RATE_LIMITED,     // HTTP 429
  SPOTIFY_HTTP_ERROR,       // koneksi/TLS gagal atau HTTP error lain
  SPOTIFY_BAD_RESPONSE      // JSON tidak bisa di-parse
};

struct SpotifyTrack{
  char uri[SPOTIFY_URI_MAX_LEN];
  char title[TITLE_MAX_LEN];
  char artist[ARTIST_MAX_LEN];
};

struct SpotifyPlayback{
  bool hasTrack;   // false kalau Spotify tidak sedang memutar apa pun
  bool isPlaying;
  int volume;      // -1 kalau device tidak melaporkan volume
  uint32_t durationMs;
  uint32_t positionMs;
  char title[TITLE_MAX_LEN];
  char artist[ARTIST_MAX_LEN];
  char artUrl[ART_URL_MAX_LEN];  // URL cover terkecil (64x64), kosong kalau tidak ada
};

// WiFi diurus wifi_manager.h (Fase 6). initWiFi() harus dipanggil sebelum initSpotifyClient().
void initSpotifyClient();
bool spotifyIsConfigured();
uint32_t spotifyGetTokenRefreshCount();  // Fase 7: berapa kali access token berhasil di-refresh

SpotifyStatus spotifyPlay();                      // resume
SpotifyStatus spotifyPlayUri(const char* uri);    // putar satu lagu spesifik
SpotifyStatus spotifyPause();
SpotifyStatus spotifyNext();
SpotifyStatus spotifyPrevious();
SpotifyStatus spotifySetVolume(int percent);
SpotifyStatus spotifySearchTrack(const char* title, const char* artist, SpotifyTrack &out);
SpotifyStatus spotifyGetPlayback(SpotifyPlayback &out);

// Download file (mis. JPEG cover dari i.scdn.co) ke buf. Return jumlah byte, atau -1 kalau gagal.
int spotifyDownloadImage(const char* url, uint8_t* buf, size_t cap);

const char* spotifyStatusText(SpotifyStatus status);
