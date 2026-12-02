#pragma once
#include <Arduino.h>

// Fase 6: parser perintah teks yang dipakai bersama oleh Serial dan MQTT,
// supaya kedua sumber punya format perintah yang sama persis.
//
//   play | pause | next | prev | vol+ | vol- | vol <0-100> | !play <Judul> | <Artis (opsional)>
//   health  (Fase 7: cetak & publish laporan kesehatan sistem sekarang juga)
//
// Perintah kontrol dikirim ke command_queue, permintaan lagu (!play) ke song_queue.
// source dipakai untuk log & CommandData.source (maks 11 karakter), mis. "Serial" / "MQTT".
// Mengembalikan false kalau perintah tidak dikenali, formatnya salah, atau antrean penuh.

#define TEXT_COMMAND_HELP "play | pause | next | prev | vol+ | vol- | vol <0-100> | !play <Song Title> | <Artist Name> | health"

bool handleTextCommand(const String &rawLine, const char* source);
