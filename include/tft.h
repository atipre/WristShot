#ifndef WRISTSHOT_TFT_H
#define WRISTSHOT_TFT_H

#include <stdint.h>

#define TFT_WIDTH  320
#define TFT_HEIGHT 240
#define TFT_BLACK   0x0000u
#define TFT_WHITE   0xFFFFu
#define TFT_RED     0xF800u
#define TFT_GREEN   0x07E0u
#define TFT_BLUE    0x001Fu
#define TFT_CYAN    0x07FFu
#define TFT_ORANGE  0xFD20u

// MSP2202 / ILI9341, landscape RGB565, SPI0 mode 0 at 12 MHz.
// Write-only: command transmission cannot confirm a working panel.
// All drawing calls must be made on the display core only.
void tft_init(void);
void tft_fill_rect(int x, int y, int width, int height, uint16_t color);
void tft_draw_line(int x0, int y0, int x1, int y1, uint16_t color);
typedef enum {
    TFT_FONT_SMALL = 12,  // 6x12.
    TFT_FONT_NORMAL = 16, // 8x16.
    TFT_FONT_TITLE = 32,  // 8x16 enlarged 2x.
} tft_font_t;

// Printable ASCII fonts, including lowercase and punctuation.
void tft_draw_text(int x, int y, const char *text, uint16_t foreground,
                   uint16_t background, tft_font_t font);

#endif
