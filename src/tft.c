#include "tft.h"
#include "font.h"
#include "pins.h"

#include <stddef.h>
#include <stdlib.h>
#include "hardware/spi.h"
#include "pico/stdlib.h"

static void output(uint pin, bool level) {
    gpio_init(pin);
    gpio_put(pin, level);
    gpio_set_dir(pin, GPIO_OUT);
}

static void command(uint8_t cmd, const uint8_t *data, size_t length) {
    gpio_put(PIN_TFT_CS, false);
    gpio_put(PIN_TFT_DC, false);
    spi_write_blocking(WRISTSHOT_TFT_SPI, &cmd, 1);
    if (length) {
        gpio_put(PIN_TFT_DC, true);
        spi_write_blocking(WRISTSHOT_TFT_SPI, data, length);
    }
    gpio_put(PIN_TFT_CS, true);
}

static void window(int x, int y, int width, int height) {
    const uint16_t x1 = (uint16_t)(x + width - 1);
    const uint16_t y1 = (uint16_t)(y + height - 1);
    const uint8_t cols[] = {(uint8_t)(x >> 8), (uint8_t)x,
                            (uint8_t)(x1 >> 8), (uint8_t)x1};
    const uint8_t rows[] = {(uint8_t)(y >> 8), (uint8_t)y,
                            (uint8_t)(y1 >> 8), (uint8_t)y1};
    command(0x2A, cols, sizeof(cols));
    command(0x2B, rows, sizeof(rows));
    command(0x2C, NULL, 0);
    gpio_put(PIN_TFT_CS, false);
    gpio_put(PIN_TFT_DC, true);
}

void tft_init(void) {
    output(PIN_TFT_CS, true);
    output(PIN_TFT_DC, false);
    output(PIN_TFT_RST, true);
    output(PIN_TFT_LED, false);
    spi_init(WRISTSHOT_TFT_SPI, 12000000);
    spi_set_format(WRISTSHOT_TFT_SPI, 8, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);
    gpio_set_function(PIN_TFT_SCK, GPIO_FUNC_SPI);
    gpio_set_function(PIN_TFT_MOSI, GPIO_FUNC_SPI);
    gpio_put(PIN_TFT_RST, false);
    // A slow reset pulse accommodates GP21's onboard debounce circuitry.
    sleep_ms(100);
    gpio_put(PIN_TFT_RST, true);
    sleep_ms(150);
    command(0x01, NULL, 0); // Software reset.
    sleep_ms(150);
    // ILI9341 panel power, RGB565 pixel format, frame rate, and landscape scan.
    static const struct {
        uint8_t cmd, length, data[5];
    } setup[] = {
        {0x28, 0, {0}},
        {0xCF, 3, {0x00, 0xC1, 0x30}},
        {0xED, 4, {0x64, 0x03, 0x12, 0x81}},
        {0xE8, 3, {0x85, 0x00, 0x78}},
        {0xCB, 5, {0x39, 0x2C, 0x00, 0x34, 0x02}},
        {0xF7, 1, {0x20}},
        {0xEA, 2, {0x00, 0x00}},
        {0xC0, 1, {0x23}},
        {0xC1, 1, {0x10}},
        {0xC5, 2, {0x3E, 0x28}},
        {0xC7, 1, {0x86}},
        {0x36, 1, {0x28}}, // MV + BGR: 320x240 landscape.
        {0x3A, 1, {0x55}}, // 16-bit RGB565.
        {0xB1, 2, {0x00, 0x18}},
        {0xB6, 3, {0x08, 0x82, 0x27}},
        {0xF2, 1, {0x00}},
        {0x26, 1, {0x01}},
    };
    for (size_t i = 0; i < sizeof(setup) / sizeof(setup[0]); ++i) {
        command(setup[i].cmd, setup[i].data, setup[i].length);
    }
    command(0x11, NULL, 0); // Sleep out.
    sleep_ms(120);
    command(0x29, NULL, 0); // Display on.
    sleep_ms(20);
    tft_fill_rect(0, 0, TFT_WIDTH, TFT_HEIGHT, TFT_BLACK);
    gpio_put(PIN_TFT_LED, true);
}

void tft_fill_rect(int x, int y, int width, int height, uint16_t color) {
    if (width <= 0 || height <= 0) return;
    if (x < 0) { width += x; x = 0; }
    if (y < 0) { height += y; y = 0; }
    if (x >= TFT_WIDTH || y >= TFT_HEIGHT || width <= 0 || height <= 0) return;
    if (width > TFT_WIDTH - x) width = TFT_WIDTH - x;
    if (height > TFT_HEIGHT - y) height = TFT_HEIGHT - y;
    uint8_t block[128];
    for (size_t i = 0; i < sizeof(block); i += 2) {
        block[i] = (uint8_t)(color >> 8);
        block[i + 1] = (uint8_t)color;
    }
    window(x, y, width, height);
    size_t remaining = (size_t)width * (size_t)height * 2;
    while (remaining) {
        const size_t count = remaining < sizeof(block) ? remaining : sizeof(block);
        spi_write_blocking(WRISTSHOT_TFT_SPI, block, count);
        remaining -= count;
    }
    gpio_put(PIN_TFT_CS, true);
}

void tft_draw_line(int x0, int y0, int x1, int y1, uint16_t color) {
    const int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    const int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int error = dx + dy;
    while (true) {
        tft_fill_rect(x0, y0, 1, 1, color);
        if (x0 == x1 && y0 == y1) break;
        const int twice = 2 * error;
        if (twice >= dy) { error += dy; x0 += sx; }
        if (twice <= dx) { error += dx; y0 += sy; }
    }
}

void tft_draw_text(int x, int y, const char *text, uint16_t foreground,
                   uint16_t background, tft_font_t font) {
    if (!text || (font != TFT_FONT_SMALL && font != TFT_FONT_NORMAL &&
                  font != TFT_FONT_TITLE)) return;
    const unsigned scale = font == TFT_FONT_TITLE ? 2u : 1u;
    const unsigned base_width = font == TFT_FONT_SMALL ? 6u : 8u;
    const int width = (int)(base_width * scale);
    const int height = (int)font;
    if (y < 0 || y > TFT_HEIGHT - height) return;
    for (; *text && x < TFT_WIDTH; ++text, x += width) {
        if (x < 0 || x > TFT_WIDTH - width) continue;
        unsigned char ch = (unsigned char)*text;
        if (ch < ' ' || ch > '~') ch = '?';
        const uint8_t *rows = font == TFT_FONT_SMALL ?
            font6x12[ch - ' '] : font8x16[ch - ' '];
        uint8_t pixels[16 * 32 * 2];
        size_t offset = 0;
        for (int py = 0; py < height; ++py) {
            for (int px = 0; px < width; ++px) {
                // Font tables store horizontal rows, leftmost pixel in bit 0.
                const bool ink = (rows[(unsigned)py / scale] >>
                                  ((unsigned)px / scale)) & 1u;
                const uint16_t color = ink ? foreground : background;
                pixels[offset++] = (uint8_t)(color >> 8);
                pixels[offset++] = (uint8_t)color;
            }
        }
        window(x, y, width, height);
        spi_write_blocking(WRISTSHOT_TFT_SPI, pixels, offset);
        gpio_put(PIN_TFT_CS, true);
    }
}
