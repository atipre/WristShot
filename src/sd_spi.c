#include "sd_spi.h"
#include "pins.h"
#include "ff.h"
#include "diskio.h"
#include "pico/stdlib.h"

#define SECTOR_BYTES 512u
static DSTATUS status = STA_NOINIT;
static uint32_t sector_count;
static bool block_addressed;
static unsigned half_period_us = 2;
static const char *kind = "unknown";
static const char *error = "not initialized";

uint64_t sd_spi_capacity_bytes(void) { return (uint64_t)sector_count * SECTOR_BYTES; }
const char *sd_spi_type(void) { return kind; }
const char *sd_spi_error(void) { return error; }

// Mode 0, generated on the existing breadboard pins. Initial clock <= 400 kHz.
static uint8_t transfer(uint8_t data) {
    uint8_t value = 0;
    for (int bit = 7; bit >= 0; --bit) {
        gpio_put(PIN_SD_SCK, false);
        gpio_put(PIN_SD_MOSI, (data >> bit) & 1u);
        sleep_us(half_period_us);
        gpio_put(PIN_SD_SCK, true);
        sleep_us(half_period_us);
        value = (uint8_t)((value << 1) | gpio_get(PIN_SD_MISO));
    }
    gpio_put(PIN_SD_SCK, false);
    return value;
}
static void deselect(void) {
    gpio_put(PIN_SD_CS, true);
    transfer(0xFF);
    gpio_put(PIN_SD_MOSI, true);
}
static bool wait_ready(uint32_t timeout_us) {
    const uint64_t start = time_us_64();
    do {
        if (transfer(0xFF) == 0xFF) return true;
    } while (time_us_64() - start < timeout_us);
    return false;
}
// Leaves CS low for response/data; every caller deselects on every exit.
static uint8_t command(uint8_t cmd, uint32_t arg) {
    deselect();
    gpio_put(PIN_SD_CS, false);
    if (!wait_ready(100000)) return 0xFF;
    transfer((uint8_t)(0x40 | cmd));
    transfer((uint8_t)(arg >> 24)); transfer((uint8_t)(arg >> 16));
    transfer((uint8_t)(arg >> 8)); transfer((uint8_t)arg);
    transfer(cmd == 0 ? 0x95 : (cmd == 8 ? 0x87 : 0x01));
    for (unsigned i = 0; i < 16; ++i) {
        uint8_t r = transfer(0xFF);
        if (!(r & 0x80)) return r;
    }
    return 0xFF;
}
static bool receive(uint8_t *data, unsigned size) {
    const uint64_t start = time_us_64();
    uint8_t token;
    do {
        token = transfer(0xFF);
        if (token != 0xFF) break;
    } while (time_us_64() - start < 200000);
    if (token != 0xFE) return false;
    for (unsigned i = 0; i < size; ++i) data[i] = transfer(0xFF);
    transfer(0xFF); transfer(0xFF); // card's data CRC; snapshots have their own CRC32
    return true;
}
static bool fail(const char *message) {
    deselect(); status = STA_NOINIT; error = message; return false;
}

bool sd_spi_init(void) {
    status = STA_NOINIT; sector_count = 0; kind = "unknown";
    block_addressed = false; half_period_us = 2;
    gpio_init(PIN_SD_CS); gpio_put(PIN_SD_CS, true); gpio_set_dir(PIN_SD_CS, GPIO_OUT);
    gpio_init(PIN_SD_MOSI); gpio_put(PIN_SD_MOSI, true); gpio_set_dir(PIN_SD_MOSI, GPIO_OUT);
    gpio_init(PIN_SD_SCK); gpio_put(PIN_SD_SCK, false); gpio_set_dir(PIN_SD_SCK, GPIO_OUT);
    gpio_init(PIN_SD_MISO); gpio_set_dir(PIN_SD_MISO, GPIO_IN); gpio_pull_up(PIN_SD_MISO);
    sleep_ms(2);
    for (unsigned i = 0; i < 10; ++i) transfer(0xFF);
    bool idle = false;
    for (unsigned i = 0; i < 20; ++i) {
        uint8_t r = command(0, 0); deselect();
        if (r == 1) { idle = true; break; }
        sleep_ms(10);
    }
    if (!idle) return fail("no SD response (CMD0)");
    uint8_t r = command(8, 0x1AA);
    bool version2 = r == 1;
    if (version2) {
        uint8_t reply[4];
        for (unsigned i = 0; i < 4; ++i) reply[i] = transfer(0xFF);
        deselect();
        if (reply[2] != 1 || reply[3] != 0xAA) return fail("SD voltage/check pattern failed");
    } else {
        deselect();
        if (r != 0x05) return fail("unsupported SD response (CMD8)");
    }
    const uint64_t start = time_us_64();
    bool initialized = false;
    do {
        r = command(55, 0); deselect();
        if (r > 1) return fail("not a supported SD card (CMD55)");
        r = command(41, version2 ? 0x40000000u : 0); deselect();
        if (r == 0) { initialized = true; break; }
        if (r != 1) return fail("SD initialization rejected (ACMD41)");
        sleep_ms(2);
    } while (time_us_64() - start < 2000000);
    if (!initialized) return fail("SD initialization timed out");
    if (command(58, 0) != 0) return fail("SD OCR read failed");
    uint8_t ocr[4];
    for (unsigned i = 0; i < 4; ++i) ocr[i] = transfer(0xFF);
    deselect();
    if (!(ocr[0] & 0x80) || !(ocr[1] & 0x30)) return fail("SD power/voltage not ready");
    block_addressed = version2 && (ocr[0] & 0x40);
    if (!block_addressed) {
        r = command(16, SECTOR_BYTES); deselect();
        if (r != 0) return fail("SD 512-byte blocks unsupported");
    }
    uint8_t csd[16];
    if (command(9, 0) != 0 || !receive(csd, sizeof(csd))) return fail("SD capacity read failed (CSD)");
    deselect();
    uint64_t sectors;
    if ((csd[0] >> 6) == 1 && block_addressed) {
        uint32_t size = ((uint32_t)(csd[7] & 0x3F) << 16) | (uint32_t)csd[8] << 8 | csd[9];
        sectors = ((uint64_t)size + 1) * 1024;
        kind = sectors > 67108864u ? "SDXC" : "SDHC";
    } else if ((csd[0] >> 6) == 0 && !block_addressed) {
        uint32_t size = ((uint32_t)(csd[6] & 3) << 10) | (uint32_t)csd[7] << 2 | (csd[8] >> 6);
        unsigned shift = (csd[5] & 15) + (((csd[9] & 3) << 1) | (csd[10] >> 7)) + 2;
        uint64_t bytes = ((uint64_t)size + 1) << shift;
        if (bytes % SECTOR_BYTES) return fail("invalid SD capacity");
        sectors = bytes / SECTOR_BYTES;
        kind = version2 ? "SDSC v2" : "SDSC v1";
    } else return fail("unsupported SD capacity format");
    if (!sectors || sectors > UINT32_MAX ||
        (!block_addressed && sectors > (UINT64_C(1)<<32)/SECTOR_BYTES))
        return fail("SD capacity outside supported range");
    sector_count = (uint32_t)sectors;
    status = (csd[14] & 0x30) ? STA_PROTECT : 0;
    half_period_us = 1;
    error = "OK";
    return true;
}

DSTATUS disk_initialize(BYTE drive) {
    if (drive) return STA_NOINIT;
    if (status & STA_NOINIT) sd_spi_init();
    return status;
}
DSTATUS disk_status(BYTE drive) { return drive ? STA_NOINIT : status; }
static bool valid_range(LBA_t sector, UINT count) {
    return count && sector < sector_count && count <= sector_count - sector;
}
DRESULT disk_read(BYTE drive, BYTE *data, LBA_t sector, UINT count) {
    if (drive || !data || !count) return RES_PARERR;
    if (status & STA_NOINIT) return RES_NOTRDY;
    if (!valid_range(sector, count)) return RES_PARERR;
    for (UINT i = 0; i < count; ++i) {
        uint32_t address = block_addressed ? sector+i : (sector+i)*SECTOR_BYTES;
        bool ok = command(17, address) == 0 && receive(data+i*SECTOR_BYTES, SECTOR_BYTES);
        deselect();
        if (!ok) { fail("SD sector read failed"); return RES_ERROR; }
    }
    return RES_OK;
}
DRESULT disk_write(BYTE drive, const BYTE *data, LBA_t sector, UINT count) {
    if (drive || !data || !count) return RES_PARERR;
    if (status & STA_NOINIT) return RES_NOTRDY;
    if (status & STA_PROTECT) return RES_WRPRT;
    if (!valid_range(sector, count)) return RES_PARERR;
    for (UINT i = 0; i < count; ++i) {
        uint32_t address = block_addressed ? sector+i : (sector+i)*SECTOR_BYTES;
        if (command(24, address) != 0) { fail("SD sector write command failed"); return RES_ERROR; }
        transfer(0xFF); transfer(0xFE);
        for (unsigned j = 0; j < SECTOR_BYTES; ++j) transfer(data[i*SECTOR_BYTES+j]);
        transfer(0xFF); transfer(0xFF);
        uint8_t reply = 0xFF;
        for (unsigned j=0;j<16 && reply==0xFF;++j) reply=transfer(0xFF);
        bool ok = (reply & 0x1F) == 0x05 && wait_ready(500000);
        deselect();
        if (!ok) { fail("SD write rejected or timed out"); return RES_ERROR; }
        if (command(13,0) != 0 || transfer(0xFF) != 0) {
            fail("SD reported write status error"); return RES_ERROR;
        }
        deselect();
    }
    return RES_OK;
}
DRESULT disk_ioctl(BYTE drive, BYTE cmd, void *data) {
    if (drive) return RES_PARERR;
    if (status & STA_NOINIT) return RES_NOTRDY;
    if (cmd == CTRL_SYNC) {
        gpio_put(PIN_SD_CS, false);
        bool ok = wait_ready(500000); deselect();
        if (!ok) { fail("SD sync timed out"); return RES_ERROR; }
        return RES_OK;
    }
    if (!data) return RES_PARERR;
    switch (cmd) {
        case GET_SECTOR_COUNT: *(LBA_t *)data = sector_count; return RES_OK;
        case GET_SECTOR_SIZE: *(WORD *)data = SECTOR_BYTES; return RES_OK;
        case GET_BLOCK_SIZE: *(DWORD *)data = 1; return RES_OK;
        default: return RES_PARERR;
    }
}
