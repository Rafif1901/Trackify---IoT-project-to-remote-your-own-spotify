#pragma once
#include <Arduino.h>

// Fase 7: monitoring kesehatan sistem (stack tiap task, heap, uptime, koneksi).
//
// HealthTask membuat laporan tiap HEALTH_REPORT_MS:
//   - dicetak ke Serial Monitor ([Health] ...)
//   - disimpan sebagai JSON, lalu di-publish MqttTask ke trackify/<id>/health
//   - kalau sisa stack / heap di bawah ambang batas: log [WARN] + event ke dashboard
//
// Laporan juga bisa diminta kapan saja lewat perintah teks "health" (Serial / MQTT).

void initSystemMonitor();

// Daftarkan task yang mau dipantau (panggil di setup() setelah xTaskCreatePinnedToCore).
// stackBytes = ukuran stack saat task dibuat, untuk menghitung persentase pemakaian.
void systemMonitorRegisterTask(TaskHandle_t handle, const char* name, uint32_t stackBytes);

// Minta laporan dibuat secepatnya (non-blocking, aman dari task mana pun)
void systemMonitorRequestReport();

// Dipakai MqttTask: salin JSON laporan terbaru kalau ada yang belum di-publish.
bool systemMonitorTakeJson(char* out, size_t size);

void HealthTask(void * pvParameters);
