
#include <stdint.h>
#include <stdbool.h>

#include "pico/stdlib.h"

#define SD_CS    25u
#define SD_MOSI  27u
#define SD_MISO  24u
#define SD_SCK   30u

// Software SPI, mode 0. No hardware SPI pin remapping needed.
static uint8_t sd_transfer(uint8_t value) {
    uint8_t received = 0;

    for (int bit = 7; bit >= 0; --bit) {
        gpio_put(SD_SCK, 0);
        gpio_put(SD_MOSI, (value >> bit) & 1u);
        sleep_us(1);

        gpio_put(SD_SCK, 1);
        sleep_us(1);
        received = (uint8_t)((received << 1) | gpio_get(SD_MISO));
    }

    gpio_put(SD_SCK, 0);
    return received;
}

static void sd_deselect(void) {
    gpio_put(SD_CS, 1);
    sd_transfer(0xFF);
}

static void sd_select(void) {
    gpio_put(SD_CS, 0);
    sd_transfer(0xFF);
}

static uint8_t sd_command(uint8_t command, uint32_t argument,
                          uint8_t crc) {
    sd_deselect();
    sd_select();

    sd_transfer((uint8_t)(0x40u | command));
    sd_transfer((uint8_t)(argument >> 24));
    sd_transfer((uint8_t)(argument >> 16));
    sd_transfer((uint8_t)(argument >> 8));
    sd_transfer((uint8_t)argument);
    sd_transfer(crc);

    for (int i = 0; i < 10; ++i) {
        uint8_t response = sd_transfer(0xFF);
        if ((response & 0x80u) == 0) {
            return response;
        }
    }

    return 0xFF;
}

bool sd_spi_init(void) {
    gpio_init(SD_CS);
    gpio_set_dir(SD_CS, GPIO_OUT);
    gpio_put(SD_CS, 1);

    gpio_init(SD_MOSI);
    gpio_set_dir(SD_MOSI, GPIO_OUT);
    gpio_put(SD_MOSI, 1);

    gpio_init(SD_SCK);
    gpio_set_dir(SD_SCK, GPIO_OUT);
    gpio_put(SD_SCK, 0);

    gpio_init(SD_MISO);
    gpio_set_dir(SD_MISO, GPIO_IN);
    gpio_pull_up(SD_MISO);

    // At least 74 clock pulses with CS high.
    for (int i = 0; i < 10; ++i) {
        sd_transfer(0xFF);
    }

    bool idle = false;
    for (int attempt = 0; attempt < 20; ++attempt) {
        if (sd_command(0, 0, 0x95) == 0x01) {
            idle = true;
            break;
        }
        sd_deselect();
        sleep_ms(10);
    }

    if (!idle) {
        sd_deselect();
        return false;
    }

    // CMD8: check SD v2 and 2.7–3.6 V support.
    if (sd_command(8, 0x000001AA, 0x87) != 0x01) {
        sd_deselect();
        return false;
    }

    uint8_t r7[4];
    for (int i = 0; i < 4; ++i) {
        r7[i] = sd_transfer(0xFF);
    }

    if (r7[2] != 0x01 || r7[3] != 0xAA) {
        sd_deselect();
        return false;
    }

    sd_deselect();

    // Initialize SD v2 card using ACMD41.
    bool ready = false;
    for (int attempt = 0; attempt < 1000; ++attempt) {
        if (sd_command(55, 0, 0x01) > 0x01) {
            sd_deselect();
            break;
        }

        if (sd_command(41, 0x40000000, 0x01) == 0x00) {
            ready = true;
            break;
        }

        sd_deselect();
        sleep_ms(1);
    }

    if (!ready) {
        sd_deselect();
        return false;
    }

    // CMD58: read OCR, confirm initialization completed.
    if (sd_command(58, 0, 0x01) != 0x00) {
        sd_deselect();
        return false;
    }

    uint8_t ocr[4];
    for (int i = 0; i < 4; ++i) {
        ocr[i] = sd_transfer(0xFF);
    }

    sd_deselect();

    // This first test supports SDHC/SDXC cards.
    return (ocr[0] & 0xC0u) == 0xC0u;
}
