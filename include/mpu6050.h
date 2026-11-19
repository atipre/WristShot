#ifndef WRISTSHOT_MPU6050_H
#define WRISTSHOT_MPU6050_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    float ax_g, ay_g, az_g;
    float gx_dps, gy_dps, gz_dps;
} mpu6050_sample_t;

// Verify identity, reset, wake, and select 200 Hz, +/-8 g, +/-1000 deg/s.
bool mpu6050_init(void);
// False on an I2C error or before successful initialization.
bool mpu6050_read(mpu6050_sample_t *sample);

#endif
