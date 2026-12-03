#include "command_executor.h"
#include "shared_resources.h"
#include "spotify_client.h"
#include "wifi_manager.h"
#include "mqtt_bridge.h"
#include "buzzer_feedback.h"
#include "display_ui.h"
#include "app_types.h"
#include "config.h"
#include <string.h>

// Ubah globalPlayerState di dalam mutexState. fn mengembalikan true kalau ada perubahan
// (supaya DisplayTask hanya redraw & MqttTask hanya publish kalau perlu).
// Jangan panggil request HTTPS di dalam fn.
template<typename F>
static void modifyState(F fn){
  if(xSemaphoreTake(mutexState, portMAX_DELAY) == pdTRUE){
    if(fn(globalPlayerState)){
      markStateDirty(globalPlayerState);
    }
    xSemaphoreGive(mutexState);
  }
}

static PlayerState readState(){
  PlayerState snapshot;
  if(xSemaphoreTake(mutexState, portMAX_DELAY) == pdTRUE){
    snapshot = globalPlayerState;
    xSemaphoreGive(mutexState);
  }
  return snapshot;
}

// =====================================================================
// MODE OFFLINE (Fase 0-4): executor dummy, dipakai kalau secrets.h kosong
// =====================================================================

static void setPlaybackPosition(uint32_t positionMs){
  globalPlayerState.positionMs = positionMs;
  globalPlayerState.positionStampMs = millis();
}

static bool loadNextSongFromQueue(){
  SongRequest nextSong;
  if(xQueueReceive(song_queue, &nextSong, 0) == pdPASS){
    snprintf(globalPlayerState.currentTitle, TITLE_MAX_LEN, "%s", nextSong.title);
    snprintf(globalPlayerState.currentArtist, ARTIST_MAX_LEN, "%s", nextSong.artist);
    globalPlayerState.isPlaying = true;
    globalPlayerState.durationMs = SONG_DUMMY_DURATION_MS;
    setPlaybackPosition(0);
    globalPlayerState.queuedCount = (uint8_t)uxQueueMessagesWaiting(song_queue);
    return true;
  }
  return false;
}

static void executeLocalCommand(const CommandData &cmd){
  if(xSemaphoreTake(mutexState, portMAX_DELAY) != pdTRUE){
    return;
  }

  switch(cmd.type){
    case CMD_PLAY:
      if(strcmp(globalPlayerState.currentTitle, NO_SONG_TITLE) == 0){
        if(loadNextSongFromQueue()){
          Serial.printf("  -> Play from queue: %s - %s (remainder: %u)\n",
            globalPlayerState.currentTitle,
            globalPlayerState.currentArtist,
            globalPlayerState.queuedCount);
        }
        else{
          globalPlayerState.isPlaying = true;
          Serial.println("  -> Status: PLAYING (dummy, no songs in the queue yet)");
        }
      }
      else{
        setPlaybackPosition(getPlaybackPositionMs(globalPlayerState));
        globalPlayerState.isPlaying = true;
        Serial.printf("  -> Resume: %s - %s\n",
          globalPlayerState.currentTitle,
          globalPlayerState.currentArtist);
      }
      break;

    case CMD_PAUSE:
      setPlaybackPosition(getPlaybackPositionMs(globalPlayerState));
      globalPlayerState.isPlaying = false;
      Serial.println("  -> Status: PAUSED");
      break;

    case CMD_NEXT:
      if(loadNextSongFromQueue()){
        Serial.printf("  -> Next from queue: %s - %s (remainder: %u)\n",
          globalPlayerState.currentTitle,
          globalPlayerState.currentArtist,
          globalPlayerState.queuedCount);
      }
      else{
        Serial.println("  -> empty song queue, skip to the next Spotify track (dummy)");
      }
      break;

    case CMD_PREV:
      setPlaybackPosition(0);
      Serial.printf("  -> Rewind / Previous track: %s\n", globalPlayerState.currentTitle);
      break;

    case CMD_VOL_UP:
      globalPlayerState.volume = globalPlayerState.volume + VOL_STEP;
      if(globalPlayerState.volume > VOL_MAX){
        globalPlayerState.volume = VOL_MAX;
      }
      Serial.printf("  -> Volume up: %d%%\n", globalPlayerState.volume);
      break;

    case CMD_VOL_DOWN:
      globalPlayerState.volume = globalPlayerState.volume - VOL_STEP;
      if(globalPlayerState.volume < VOL_MIN){
        globalPlayerState.volume = VOL_MIN;
      }
      Serial.printf("  -> Volume down: %d%%\n", globalPlayerState.volume);
      break;

    case CMD_VOL_SET:
      globalPlayerState.volume = constrain(cmd.value, VOL_MIN, VOL_MAX);
      Serial.printf("  -> Volume set: %d%%\n", globalPlayerState.volume);
      break;
  }

  markStateDirty(globalPlayerState);
  xSemaphoreGive(mutexState);
}

// =====================================================================
// MODE ONLINE (Fase 5): perintah dikirim ke Spotify Web API
// =====================================================================

// Cetak hasil request; kalau gagal bunyikan buzzer 2x (spec: 2x beep = error jaringan)
// dan kirim event ke dashboard (Fase 6) karena pengguna dashboard tidak mendengar buzzer.
static bool reportResult(const char* action, SpotifyStatus status){
  if(status == SPOTIFY_OK){
    Serial.printf("  -> Spotify %s: OK\n", action);
    return true;
  }
  Serial.printf("  -> [ERROR] Spotify %s failed: %s\n", action, spotifyStatusText(status));
  mqttPublishEvent(EVENT_ERROR, "Spotify %s failed: %s", action, spotifyStatusText(status));
  buzzerBeep(2);
  return false;
}

static void updateQueuedCount(){
  uint8_t count = (uint8_t)uxQueueMessagesWaiting(song_queue);
  modifyState([count](PlayerState &st){
    st.queuedCount = count;
    return true;
  });
}

// Ambil lagu terdepan dari song_queue, cari di Spotify, lalu putar.
// Lagu hanya di-pop setelah berhasil diputar, jadi tidak hilang kalau jaringan gagal.
static void playFromSongQueue(){
  SongRequest req;
  if(xQueuePeek(song_queue, &req, 0) != pdPASS){
    return;
  }

  Serial.printf("  -> Searching Spotify: %s | %s\n", req.title, req.artist);
  SpotifyTrack track;
  SpotifyStatus status = spotifySearchTrack(req.title, req.artist, track);

  if(status == SPOTIFY_NOT_FOUND){
    // Buang dari antrean supaya tidak menyumbat lagu berikutnya
    xQueueReceive(song_queue, &req, 0);
    updateQueuedCount();
    Serial.printf("  -> [WARN] Not found on Spotify, removed from queue: %s\n", req.title);
    mqttPublishEvent(EVENT_WARN, "Not found on Spotify: %s", req.title);
    buzzerBeep(2);
    return;
  }
  if(!reportResult("search", status)){
    return;
  }

  if(!reportResult("play track", spotifyPlayUri(track.uri))){
    return;
  }

  xQueueReceive(song_queue, &req, 0);
  uint8_t remaining = (uint8_t)uxQueueMessagesWaiting(song_queue);
  modifyState([&track, remaining](PlayerState &st){
    snprintf(st.currentTitle, TITLE_MAX_LEN, "%s", track.title);
    snprintf(st.currentArtist, ARTIST_MAX_LEN, "%s", track.artist);
    st.isPlaying = true;
    st.durationMs = 0;  // durasi asli diisi saat sync berikutnya
    st.positionMs = 0;
    st.positionStampMs = millis();
    st.queuedCount = remaining;
    return true;
  });
  Serial.printf("  -> Playing from the queue: %s - %s (remainder: %u)\n",
    track.title, track.artist, remaining);
  mqttPublishEvent(EVENT_INFO, "Playing from queue: %s - %s", track.title, track.artist);
}

static void setVolume(int target){
  target = constrain(target, VOL_MIN, VOL_MAX);

  if(reportResult("volume", spotifySetVolume(target))){
    modifyState([target](PlayerState &s){
      s.volume = target;
      return true;
    });
    Serial.printf("  -> Volume: %d%%\n", target);
  }
}

static void setPlaying(bool playing){
  modifyState([playing](PlayerState &st){
    bool changed = (st.isPlaying != playing);
    st.positionMs = getPlaybackPositionMs(st);  // bekukan/lanjutkan progress dari posisi sekarang
    st.positionStampMs = millis();
    st.isPlaying = playing;
    return changed;
  });
}

static void executeSpotifyCommand(const CommandData &cmd){
  bool songsWaiting = uxQueueMessagesWaiting(song_queue) > 0;

  switch(cmd.type){
    case CMD_PLAY: {
      PlayerState st = readState();
      bool noActiveTrack = strcmp(st.currentTitle, NO_SONG_TITLE) == 0;
      if(noActiveTrack && songsWaiting){
        playFromSongQueue();
      }
      else if(reportResult("play", spotifyPlay())){
        setPlaying(true);
      }
      break;
    }

    case CMD_PAUSE:
      if(reportResult("pause", spotifyPause())){
        setPlaying(false);
      }
      break;

    case CMD_NEXT:
      // Prioritas: antrean lokal (!play). Kalau kosong, skip track di Spotify.
      if(songsWaiting){
        playFromSongQueue();
      }
      else{
        reportResult("next", spotifyNext());
      }
      break;

    case CMD_PREV:
      reportResult("previous", spotifyPrevious());
      break;

    case CMD_VOL_UP:
      setVolume(readState().volume + VOL_STEP);
      break;

    case CMD_VOL_DOWN:
      setVolume(readState().volume - VOL_STEP);
      break;

    case CMD_VOL_SET:
      setVolume(cmd.value);
      break;
  }
}

// Samakan cover di layar dengan lagu aktif. Download hanya saat URL berubah.
static void updateAlbumArt(const char* url){
  static char currentUrl[ART_URL_MAX_LEN] = "";
  static uint8_t triesLeft = 0;

  if(strcmp(url, currentUrl) != 0){
    snprintf(currentUrl, sizeof(currentUrl), "%s", url);
    triesLeft = (url[0] != '\0') ? ALBUM_ART_MAX_TRIES : 0;
    displaySetAlbumArt(nullptr, 0);  // cover lama dibuang dulu, sekalian melegakan heap untuk TLS
  }
  if(triesLeft == 0){
    return;  // sudah tampil, tidak ada cover, atau sudah menyerah
  }
  triesLeft--;

  uint8_t* buf = (uint8_t*)malloc(ALBUM_ART_MAX_BYTES);
  if(buf == nullptr){
    Serial.println("[Spotify] Not enough heap for album art");
    return;
  }
  int len = spotifyDownloadImage(url, buf, ALBUM_ART_MAX_BYTES);
  if(len <= 0){
    free(buf);
    return;  // dicoba lagi saat sync berikutnya selama triesLeft > 0
  }
  uint8_t* shrunk = (uint8_t*)realloc(buf, len);  // kembalikan sisa heap
  displaySetAlbumArt(shrunk ? shrunk : buf, len);
  triesLeft = 0;
  Serial.printf("[Spotify] Album art loaded (%d bytes)\n", len);
}

// Tarik status "now playing" dari Spotify ke globalPlayerState
static void syncNowPlaying(){
  static SpotifyStatus lastStatus = SPOTIFY_OK;

  SpotifyPlayback pb;
  SpotifyStatus status = spotifyGetPlayback(pb);

  // Log error hanya saat statusnya berubah, biar Serial Monitor tidak banjir tiap 5 detik
  if(status != lastStatus){
    if(status == SPOTIFY_OK){
      Serial.println("[Spotify] Sync OK");
    }
    else{
      Serial.printf("[Spotify] Sync failed: %s\n", spotifyStatusText(status));
    }
    lastStatus = status;
  }
  if(status != SPOTIFY_OK){
    return;
  }

  const char* title = pb.hasTrack ? pb.title : NO_SONG_TITLE;
  const char* artist = pb.hasTrack ? pb.artist : NO_SONG_ARTIST;
  bool trackChanged = false;

  modifyState([&](PlayerState &st){
    bool changed = false;
    if(strcmp(st.currentTitle, title) != 0 || strcmp(st.currentArtist, artist) != 0){
      snprintf(st.currentTitle, TITLE_MAX_LEN, "%s", title);
      snprintf(st.currentArtist, ARTIST_MAX_LEN, "%s", artist);
      changed = true;
      trackChanged = true;
    }
    // Posisi dihitung sebelum isPlaying diubah; selisih kecil diabaikan supaya waktu tidak meloncat
    int32_t drift = (int32_t)(pb.positionMs - getPlaybackPositionMs(st));
    if(changed || st.isPlaying != pb.isPlaying || st.durationMs != pb.durationMs || abs(drift) > POSITION_DRIFT_MS){
      st.isPlaying = pb.isPlaying;
      st.durationMs = pb.durationMs;
      st.positionMs = pb.positionMs;
      st.positionStampMs = millis();
      changed = true;
    }
    if(pb.volume >= 0 && st.volume != pb.volume){
      st.volume = pb.volume;
      changed = true;
    }
    return changed;
  });

  if(trackChanged){
    Serial.printf("[Spotify] Now playing: %s - %s\n", title, artist);
  }

  updateAlbumArt(pb.artUrl);
}

// =====================================================================

void CommandExecutorTask(void * pvParameters){
  CommandData receivedCmd;
  const bool online = spotifyIsConfigured();
  TickType_t nextSyncTick = xTaskGetTickCount();

  Serial.printf("[CommandExecutorTask] set to receive command (%s mode).\n",
    online ? "SPOTIFY" : "OFFLINE");

  while(true){
    // Offline: tunggu perintah selamanya. Online: tunggu sampai jadwal sync berikutnya.
    TickType_t waitTicks = portMAX_DELAY;
    if(online){
      int32_t remaining = (int32_t)(nextSyncTick - xTaskGetTickCount());
      waitTicks = (remaining > 0) ? (TickType_t)remaining : 0;
    }

    if(xQueueReceive(command_queue, &receivedCmd, waitTicks) == pdPASS){
      Serial.printf("\n[%lu] Executor received [%s] from %s\n",
        xTaskGetTickCount(),
        getCommandName(receivedCmd.type),
        receivedCmd.source);

      if(online){
        executeSpotifyCommand(receivedCmd);
        // Spotify butuh jeda sebentar sebelum statusnya ter-update (mis. setelah NEXT)
        nextSyncTick = xTaskGetTickCount() + pdMS_TO_TICKS(SPOTIFY_SYNC_AFTER_CMD_MS);
      }
      else{
        executeLocalCommand(receivedCmd);
      }
    }
    else{
      // Timeout: waktunya sync now playing (status WiFi di globalPlayerState diurus MqttTask)
      if(wifiIsConnected()){
        syncNowPlaying();
        nextSyncTick = xTaskGetTickCount() + pdMS_TO_TICKS(SPOTIFY_POLL_MS);
      }
      else{
        nextSyncTick = xTaskGetTickCount() + pdMS_TO_TICKS(WIFI_CHECK_MS);
      }
    }
  }
}
