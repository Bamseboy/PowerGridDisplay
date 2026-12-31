// Waveshare ESP32-C6-Touch-LCD-1.47: skärm (JD9853), pekpanel (AXS5106L) och bakgrundsljus.
#pragma once
#include <stdint.h>

static const int LCD_W = 172, LCD_H = 320;

void boardInit(bool flip, uint8_t brightness);
void boardFlip(bool flip);
void boardBrightness(uint8_t percent);
void boardDraw(int x1, int y1, int x2, int y2, const uint8_t *rgb565be);
bool boardTouch(int *x, int *y);      // true medan ett finger ligger på skärmen
