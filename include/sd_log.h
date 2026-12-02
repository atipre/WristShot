#ifndef WRISTSHOT_SD_LOG_H
#define WRISTSHOT_SD_LOG_H

#include "history.h"

typedef enum {
    SD_LOG_STARTING, SD_LOG_READY, SD_LOG_SAVING, SD_LOG_SAVED,
    SD_LOG_UNAVAILABLE, SD_LOG_ERROR,
} sd_log_state_t;

typedef struct {
    sd_log_state_t state;
    bool csv_ok, recovered;
    uint32_t session, unsaved;
    uint64_t capacity_bytes;
    unsigned fat_bits;
    char card_type[12], detail[64];
    history_stats_t stats;
} sd_log_view_t;

// All storage and filesystem access stays on core 0, between captures.
// Mounts existing FAT12/16/32 media; never formats it.
bool sd_log_init(void);
// Records a completed shot once in RAM; true means the snapshot was saved to SD.
// A separate csv_ok flag reports whether the human-readable export also succeeded.
bool sd_log_append(const shot_view_t *shot, uint32_t session_ms);
const sd_log_view_t *sd_log_view(void);
const char *sd_log_state_text(sd_log_state_t state);

#endif
