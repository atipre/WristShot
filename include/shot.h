#ifndef WRISTSHOT_SHOT_H
#define WRISTSHOT_SHOT_H

#include <stdbool.h>
#include <stdint.h>
#include "mpu6050.h"

// Initial flex-sensor calibration thresholds, in raw ADC counts.
#define SHOT_START_ADC        1000u
#define SHOT_RETURN_ADC       1180u
#define SHOT_CONFIRM_MS         50u
#define SHOT_PRETRIGGER_MS     200u
#define SHOT_MAX_DURATION_MS  5000u
#define SHOT_WAIT_TIMEOUT_MS 30000u
#define SHOT_GRAPH_BINS         76u

typedef enum {
    SHOT_IDLE, SHOT_PREPARING, SHOT_WAITING, SHOT_RECORDING,
    SHOT_COMPLETE, SHOT_ERROR,
} shot_phase_t;

typedef enum {
    SHOT_NO_ERROR, SHOT_CANCELLED, SHOT_IMU_ERROR, SHOT_FLEX_ERROR,
    SHOT_ARM_TIMEOUT, SHOT_NO_RETURN, SHOT_TOO_SHORT, SHOT_DATA_GAP,
} shot_error_t;

typedef struct {
    bool valid;
    bool speed_valid;
    uint16_t flex_min, flex_max;
    float speed_max;
} shot_graph_bin_t;

typedef struct {
    uint32_t duration_ms, time_to_peak_ms, sample_count, missing_samples;
    uint32_t timing_gaps, max_sample_gap_ms;
    float peak_speed_dps, peak_axis_dps[3], peak_accel_g;
    uint16_t flex_min, flex_max;
    bool near_range_limit;
    int32_t trace_start_ms, trace_end_ms;
    shot_graph_bin_t graph[SHOT_GRAPH_BINS];
} shot_result_t;

typedef struct {
    shot_phase_t phase;
    shot_error_t error;
    uint16_t flex_raw, flex_filtered;
    bool imu_valid;
    unsigned preparation_percent;
    uint32_t elapsed_ms, completed_count;
    float mean_duration_ms, duration_variation_percent;
    shot_result_t result;
} shot_view_t;

// All shot functions run on the acquisition core. No drawing or USB I/O here.
void shot_init(void);
void shot_update(uint32_t now_ms, uint16_t flex_raw,
                   const mpu6050_sample_t *motion, bool valid, bool button);
const shot_view_t *shot_view(void);
bool shot_active(void);
const char *shot_error_text(shot_error_t error);

#endif
