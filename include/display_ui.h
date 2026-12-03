#pragma once
#include <Arduino.h>

void initDisplayUI();
void DisplayTask(void * pvParameters);
void displayShowSleepScreen();
void displaySetBacklight(bool on);

// Ganti cover album yang ditampilkan. Display mengambil alih kepemilikan buffer
// (harus dari malloc, akan di-free oleh display). jpg = nullptr untuk menghapus cover.
void displaySetAlbumArt(uint8_t* jpg, size_t len);
