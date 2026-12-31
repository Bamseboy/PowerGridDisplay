#include "board.h"
#include <Arduino.h>
#include <SPI.h>
#include <Wire.h>

// Stift enligt docs.waveshare.com/ESP32-C6-Touch-LCD-1.47
static const int LCD_SCK = 1, LCD_MOSI = 2, LCD_CS = 14, LCD_DC = 15, LCD_RST = 22, LCD_BL = 23, SD_CS = 4;
static const int TP_SDA = 18, TP_SCL = 19, TP_RST = 20, TP_INT = 21;
static const uint8_t TP_ADDR = 0x63;
static const int COL_OFFSET = 34;     // panelen sitter mitt i ett 240 bildpunkter brett minne

static const SPISettings SPI_LCD(40000000, MSBFIRST, SPI_MODE0);
static bool flipped;
static volatile bool touchIrq;

static void cmd(uint8_t c, const uint8_t *d = nullptr, size_t n = 0) {
  SPI.beginTransaction(SPI_LCD);
  digitalWrite(LCD_CS, LOW);
  digitalWrite(LCD_DC, LOW); SPI.write(c);
  digitalWrite(LCD_DC, HIGH);
  if (n) SPI.writeBytes(d, n);
  digitalWrite(LCD_CS, HIGH);
  SPI.endTransaction();
}

// Waveshares egen startsekvens: kommando, antal databyte, data ...
static const uint8_t INIT[] = {
  0xDF, 2, 0x98, 0x53,
  0xB2, 1, 0x23,
  0xB7, 4, 0x00, 0x47, 0x00, 0x6F,
  0xBB, 6, 0x1C, 0x1A, 0x55, 0x73, 0x63, 0xF0,
  0xC0, 2, 0x44, 0xA4,
  0xC1, 1, 0x16,
  0xC3, 8, 0x7D, 0x07, 0x14, 0x06, 0xCF, 0x71, 0x72, 0x77,
  0xC4, 12, 0x00, 0x00, 0xA0, 0x79, 0x0B, 0x0A, 0x16, 0x79, 0x0B, 0x0A, 0x16, 0x82,
  0xC8, 32, 0x3F, 0x32, 0x29, 0x29, 0x27, 0x2B, 0x27, 0x28, 0x28, 0x26, 0x25, 0x17, 0x12, 0x0D, 0x04, 0x00,
            0x3F, 0x32, 0x29, 0x29, 0x27, 0x2B, 0x27, 0x28, 0x28, 0x26, 0x25, 0x17, 0x12, 0x0D, 0x04, 0x00,
  0xD0, 5, 0x04, 0x06, 0x6B, 0x0F, 0x00,
  0xD7, 2, 0x00, 0x30,
  0xE6, 1, 0x14,
  0xDE, 1, 0x01,
  0xB7, 5, 0x03, 0x13, 0xEF, 0x35, 0x35,
  0xC1, 3, 0x14, 0x15, 0xC0,
  0xC2, 2, 0x06, 0x3A,
  0xC4, 2, 0x72, 0x12,
  0xBE, 1, 0x00,
  0xDE, 1, 0x02,
  0xE5, 3, 0x00, 0x02, 0x00,
  0xE5, 3, 0x01, 0x02, 0x00,
  0xDE, 1, 0x00,
  0x35, 1, 0x00,
  0x3A, 1, 0x05,                      // RGB565
  0xDE, 1, 0x02,
  0xE5, 3, 0x00, 0x02, 0x00,
  0xDE, 1, 0x00,
  0x21, 0,                            // IPS-panelen vill ha inverterade färger
};

void boardFlip(bool flip) {
  flipped = flip;
  uint8_t madctl = flip ? 0xC0 : 0x00;
  cmd(0x36, &madctl, 1);
}

void boardBrightness(uint8_t percent) { ledcWrite(LCD_BL, percent * 255 / 100); }

void boardDraw(int x1, int y1, int x2, int y2, const uint8_t *px) {
  uint8_t c[4] = {0, uint8_t(x1 + COL_OFFSET), 0, uint8_t(x2 + COL_OFFSET)};
  uint8_t r[4] = {uint8_t(y1 >> 8), uint8_t(y1), uint8_t(y2 >> 8), uint8_t(y2)};
  cmd(0x2A, c, 4);
  cmd(0x2B, r, 4);
  cmd(0x2C, px, size_t(x2 - x1 + 1) * (y2 - y1 + 1) * 2);
}

static void IRAM_ATTR onTouch() { touchIrq = true; }

bool boardTouch(int *x, int *y) {
  static bool down; static int lx, ly; static uint32_t last;
  if (touchIrq) {
    touchIrq = false;
    uint8_t d[6];
    Wire.beginTransmission(TP_ADDR);
    Wire.write(0x01);
    if (Wire.endTransmission() == 0 && Wire.requestFrom(TP_ADDR, (uint8_t)6) == 6 && Wire.readBytes(d, 6) == 6) {
      int n = d[1] & 0x0F, rx = (d[2] & 0x0F) << 8 | d[3], ry = (d[4] & 0x0F) << 8 | d[5];
      down = n > 0;
      if (down && rx < LCD_W && ry < LCD_H) {
        lx = flipped ? rx : LCD_W - 1 - rx;
        ly = flipped ? LCD_H - 1 - ry : ry;
      }
      last = millis();
    }
  } else if (down && millis() - last > 100) down = false;   // släpp-signalen kan utebli
  *x = lx; *y = ly;
  return down;
}

void boardInit(bool flip, uint8_t brightness) {
  ledcAttach(LCD_BL, 5000, 8);
  ledcWrite(LCD_BL, 0);
  pinMode(SD_CS, OUTPUT); digitalWrite(SD_CS, HIGH);        // minneskortet delar SPI-buss
  pinMode(LCD_CS, OUTPUT); digitalWrite(LCD_CS, HIGH);
  pinMode(LCD_DC, OUTPUT);
  pinMode(LCD_RST, OUTPUT);
  SPI.begin(LCD_SCK, -1, LCD_MOSI, -1);
  digitalWrite(LCD_RST, LOW); delay(20);
  digitalWrite(LCD_RST, HIGH); delay(120);
  cmd(0x11); delay(120);
  for (size_t i = 0; i < sizeof INIT; i += 2 + INIT[i + 1]) cmd(INIT[i], INIT + i + 2, INIT[i + 1]);
  boardFlip(flip);
  static uint8_t black[LCD_W * 2 * 8];
  for (int y = 0; y < LCD_H; y += 8) boardDraw(0, y, LCD_W - 1, y + 7, black);
  cmd(0x29); delay(10);
  boardBrightness(brightness);

  pinMode(TP_RST, OUTPUT);
  digitalWrite(TP_RST, LOW); delay(200);
  digitalWrite(TP_RST, HIGH); delay(300);
  Wire.begin(TP_SDA, TP_SCL, 400000);
  pinMode(TP_INT, INPUT_PULLUP);
  attachInterrupt(TP_INT, onTouch, FALLING);
}
