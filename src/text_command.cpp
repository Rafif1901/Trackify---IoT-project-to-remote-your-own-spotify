#include "text_command.h"
#include "shared_resources.h"
#include "buzzer_feedback.h"
#include "mqtt_bridge.h"
#include "system_monitor.h"
#include "app_types.h"
#include "config.h"

static bool enqueueCommand(CommandType type, const char* source, int value = 0){
  CommandData cmd;
  cmd.type = type;
  cmd.value = value;
  snprintf(cmd.source, sizeof(cmd.source), "%s", source);

  if(xQueueSend(command_queue, &cmd, 0) != pdPASS){
    Serial.printf("[%s] Command queue is full!\n", source);
    mqttPublishEvent(EVENT_WARN, "Command queue full, %s ignored", getCommandName(type));
    return false;
  }
  return true;
}

// "70" -> 70. Hanya angka 0-100, tanpa tanda/desimal.
static bool parseVolume(String text, int &out){
  text.trim();
  if(text.length() == 0 || text.length() > 3){
    return false;
  }
  for(size_t i = 0; i < text.length(); i++){
    if(!isDigit(text[i])){
      return false;
    }
  }
  int value = text.toInt();
  if(value < VOL_MIN || value > VOL_MAX){
    return false;
  }
  out = value;
  return true;
}

static bool handleSongRequest(String payload, const char* source){
  payload.trim();
  if(payload.length() == 0){
    Serial.printf("[%s] Format: !play <Song Title> | <Artist Name (optional)>\n", source);
    mqttPublishEvent(EVENT_WARN, "Format: !play <title> | <artist>");
    return false;
  }

  String titleStr = "";
  String artistStr = "Unknown Artist";
  int sepIndex = payload.indexOf('|');

  if(sepIndex != -1){
    titleStr = payload.substring(0, sepIndex);
    artistStr = payload.substring(sepIndex + 1);
    titleStr.trim();
    artistStr.trim();
    if(artistStr.length() == 0){
      artistStr = "Unknown Artist";
    }
  }
  else{
    titleStr = payload;
  }

  if(titleStr.length() == 0){
    Serial.printf("[%s] Song title cant be empty.\n", source);
    mqttPublishEvent(EVENT_WARN, "Song title can't be empty");
    return false;
  }

  SongRequest req;
  snprintf(req.title, TITLE_MAX_LEN, "%s", titleStr.c_str());
  snprintf(req.artist, ARTIST_MAX_LEN, "%s", artistStr.c_str());

  if(xQueueSend(song_queue, &req, 0) != pdPASS){
    Serial.printf("[%lu] %s : [WARN] Song queue full (max %d)! Song rejected: %s\n",
      xTaskGetTickCount(), source, SONG_QUEUE_CAP, req.title);
    mqttPublishEvent(EVENT_WARN, "Song queue full (max %d): %s rejected", SONG_QUEUE_CAP, req.title);
    buzzerBeep(2);
    return false;
  }

  uint8_t currentCount = (uint8_t)uxQueueMessagesWaiting(song_queue);
  if(xSemaphoreTake(mutexState, pdMS_TO_TICKS(100)) == pdTRUE){
    globalPlayerState.queuedCount = currentCount;
    markStateDirty(globalPlayerState);
    xSemaphoreGive(mutexState);
  }
  Serial.printf("[%lu] %s : Song added to queue (%u/%d) -> %s | %s\n",
    xTaskGetTickCount(), source, currentCount, SONG_QUEUE_CAP, req.title, req.artist);
  mqttPublishEvent(EVENT_INFO, "Queued (%u/%d): %s - %s",
    currentCount, SONG_QUEUE_CAP, req.title, req.artist);
  return true;
}

bool handleTextCommand(const String &rawLine, const char* source){
  String line = rawLine;
  line.trim();
  if(line.length() == 0){
    return false;
  }

  String lowerLine = line;
  lowerLine.toLowerCase();

  if(lowerLine == "play"){
    return enqueueCommand(CMD_PLAY, source);
  }
  if(lowerLine == "pause"){
    return enqueueCommand(CMD_PAUSE, source);
  }
  if(lowerLine == "next"){
    return enqueueCommand(CMD_NEXT, source);
  }
  if(lowerLine == "prev" || lowerLine == "rewind"){
    return enqueueCommand(CMD_PREV, source);
  }
  if(lowerLine == "vol+" || lowerLine == "volup"){
    return enqueueCommand(CMD_VOL_UP, source);
  }
  if(lowerLine == "vol-" || lowerLine == "voldown"){
    return enqueueCommand(CMD_VOL_DOWN, source);
  }
  if(lowerLine.startsWith("vol ")){
    int volume;
    if(!parseVolume(line.substring(4), volume)){
      Serial.printf("[%s] Format: vol <%d-%d>\n", source, VOL_MIN, VOL_MAX);
      mqttPublishEvent(EVENT_WARN, "Format: vol <%d-%d>", VOL_MIN, VOL_MAX);
      return false;
    }
    return enqueueCommand(CMD_VOL_SET, source, volume);
  }
  if(lowerLine == "health"){
    // Fase 7: laporan kesehatan sekarang juga (Serial + MQTT health)
    systemMonitorRequestReport();
    return true;
  }
  if(lowerLine == "!play" || lowerLine.startsWith("!play ")){
    return handleSongRequest(line.substring(5), source);
  }

  Serial.printf("[%s] Unknown command: '%s'\n", source, line.c_str());
  mqttPublishEvent(EVENT_WARN, "Unknown command: %s", line.c_str());
  return false;
}
