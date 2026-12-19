/*
 * tft.h - Driver LCD TFT SPI (ILI9341 atau ST7735) untuk STM32F411 Black Pill
 *
 * Sambungan (SPI1, hanya kirim):
 *   PA5 -> SCK      PA7 -> SDI/SDA (MOSI)
 *   PA4 -> CS       PB0 -> DC/A0       PB1 -> RESET
 *   VCC -> 3V3      LED/BL -> 3V3      GND -> GND      SDO tidak disambung
 *
 * Pilih modul dengan mengubah TFT_CONTROLLER di bawah.
 */
#ifndef INC_TFT_H_
#define INC_TFT_H_

#include "main.h"
#include <stdint.h>

/* ===== Pilih modul: 1 = ILI9341 (2.4"/2.8", 320x240), 2 = ST7735 (1.8", 160x128) ===== */
#define TFT_ILI9341      1
#define TFT_ST7735       2
#define TFT_CONTROLLER   TFT_ST7735

#if TFT_CONTROLLER == TFT_ILI9341
  #define TFT_WIDTH      320
  #define TFT_HEIGHT     240
  /* Orientasi landscape. Kalau gambar terbalik 180 derajat ganti ke 0xE8 */
  #define TFT_MADCTL     0x28
  #define TFT_SPI_BR     1        /* SPI clock = 100 MHz / 4 = 25 MHz */
  #define TFT_COL_OFFSET 0
  #define TFT_ROW_OFFSET 0
#else
  /* Orientasi layar: 1 = portrait (128x160, berdiri), 0 = landscape (160x128) */
  #define TFT_PORTRAIT   1
  #if TFT_PORTRAIT
    #define TFT_WIDTH    128
    #define TFT_HEIGHT   160
    /* Portrait. Kalau gambar terbalik 180 derajat ganti ke 0x08;
       kalau merah/biru tertukar hapus bit 0x08 (jadi 0xC0) */
    #define TFT_MADCTL   0xC8
  #else
    #define TFT_WIDTH    160
    #define TFT_HEIGHT   128
    /* Landscape. Kalau terbalik ganti ke 0x68; kalau merah/biru tertukar hapus bit 0x08 */
    #define TFT_MADCTL   0xA8
  #endif
  #define TFT_SPI_BR     2        /* SPI clock = 100 MHz / 8 = 12.5 MHz */
  /* Beberapa modul ST7735 butuh offset (mis. kolom 1, baris 2) kalau ada garis acak di tepi */
  #define TFT_COL_OFFSET 0
  #define TFT_ROW_OFFSET 0
#endif

/* Warna RGB565 */
#define COLOR_BLACK      0x0000
#define COLOR_WHITE      0xFFFF
#define COLOR_RED        0xF800
#define COLOR_GREEN      0x07E0
#define COLOR_DARKGREEN  0x03E0
#define COLOR_YELLOW     0xFFE0
#define COLOR_GRAY       0x7BEF
#define COLOR_DARKGRAY   0x2104
#define COLOR_NAVY       0x000F

void TFT_Init(void);
void TFT_FillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint16_t color);
void TFT_FillScreen(uint16_t color);
void TFT_DrawChar(int16_t x, int16_t y, char c, uint16_t fg, uint16_t bg, uint8_t scale);
void TFT_DrawString(int16_t x, int16_t y, const char *s, uint16_t fg, uint16_t bg, uint8_t scale);
void TFT_DrawStringCenter(int16_t y, const char *s, uint16_t fg, uint16_t bg, uint8_t scale);
int16_t TFT_StringWidth(const char *s, uint8_t scale);

#endif /* INC_TFT_H_ */
