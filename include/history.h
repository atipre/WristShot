#ifndef WRISTSHOT_HISTORY_H
#define WRISTSHOT_HISTORY_H

#include <stddef.h>
#include "shot.h"

#define HISTORY_LIMIT 20u
#define HISTORY_BYTES (24u + HISTORY_LIMIT * 64u + 4u)

typedef struct {
    uint32_t session, shot, session_ms;
    uint32_t duration_ms, time_to_peak_ms, samples, missing, gaps, max_gap_ms;
    float peak_speed_dps, peak_accel_g, peak_axis_dps[3];
    uint16_t flex_min, flex_max;
    bool near_range_limit;
} history_record_t;

typedef struct {
    uint32_t revision;
    unsigned count;
    history_record_t records[HISTORY_LIMIT]; // oldest first
} history_t;

typedef struct {
    unsigned count;
    float mean_duration_ms, duration_variation_percent;
    float mean_peak_speed_dps, mean_peak_accel_g, mean_peak_axis_dps[3];
} history_stats_t;

bool history_add(history_t *history, const shot_view_t *shot,
                 uint32_t session, uint32_t session_ms);
void history_stats(const history_t *history, history_stats_t *stats);
// Fixed little-endian format with a version and CRC32; no native struct dump.
bool history_encode(const history_t *history, uint8_t *bytes, size_t size);
bool history_decode(history_t *history, const uint8_t *bytes, size_t size);

#endif
