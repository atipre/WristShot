#ifndef WRISTSHOT_SD_LOG_H
#define WRISTSHOT_SD_LOG_H
#include <stdbool.h>
#include "shot.h"
// FAT32, SDHC/SDXC, 512-byte sector; root 8.3 file SHOTS.CSV.
bool sd_log_init(void);
bool sd_log_append(const shot_view_t *shot);
const char *sd_log_error(void);
#endif
