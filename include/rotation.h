#ifndef WRISTSHOT_ROTATION_H
#define WRISTSHOT_ROTATION_H

#include <stdbool.h>
#include <stdint.h>
#include "mpu6050.h"

typedef struct {
    float angle_deg[3];
    float previous_dps[3];
    uint32_t previous_ms;
    bool previous_valid;
} rotation_tracker_t;

void rotation_reset(rotation_tracker_t *tracker);
// Integrate each body-axis gyro rate at the acquisition rate. These are relative
// accumulated rotations, not Euler orientation angles or a compass heading.
// Invalid reads and gaps over 100 ms break integration; no missing motion is invented.
void rotation_update(rotation_tracker_t *tracker, uint32_t time_ms,
                       const mpu6050_sample_t *motion, bool valid);

#endif
