#ifndef WRISTSHOT_SD_SPI_H
#define WRISTSHOT_SD_SPI_H

#include <stdbool.h>
#include <stdint.h>

bool sd_spi_init(void);
uint64_t sd_spi_capacity_bytes(void);
const char *sd_spi_type(void);
const char *sd_spi_error(void);

#endif
