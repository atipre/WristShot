#include "mpu6050.h"

#include "board.h"
#include "pins.h"
#include "pico/stdlib.h"

#define REG_SMPLRT_DIV    0x19u
#define REG_CONFIG        0x1Au
#define REG_GYRO_CONFIG   0x1Bu
#define REG_ACCEL_CONFIG  0x1Cu
#define REG_ACCEL_XOUT_H  0x3Bu
#define REG_PWR_MGMT_1    0x6Bu
#define REG_WHO_AM_I      0x75u
#define MPU6050_CHIP_ID   0x68u

static bool initialized = false;

static int32_t signed_word(const uint8_t *bytes) {
    const uint32_t word = ((uint32_t)bytes[0] << 8) | bytes[1];
    return (word & 0x8000u) ? (int32_t)word - 65536 : (int32_t)word;
}

static bool read_identity(uint8_t *identity) {
    return board_i2c_read_register(MPU6050_I2C_ADDRESS, REG_WHO_AM_I,
                                    identity);
}

bool mpu6050_init(void) {
    initialized = false;
    uint8_t identity;
    if (!read_identity(&identity) || identity != MPU6050_CHIP_ID) {
        return false;
    }
    if (!board_i2c_write_register(MPU6050_I2C_ADDRESS, REG_PWR_MGMT_1, 0x80)) {
        return false;
    }
    sleep_ms(100);
    // Clear SLEEP and select the X gyro PLL clock.
    if (!board_i2c_write_register(MPU6050_I2C_ADDRESS, REG_PWR_MGMT_1, 0x01)) {
        return false;
    }
    sleep_ms(100);
    // DLPF_CFG=2: approximately 94 Hz accel / 98 Hz gyro bandwidth.
    // Filtered gyro rate is 1 kHz; divide by (4+1) for 200 Hz output.
    if (!board_i2c_write_register(MPU6050_I2C_ADDRESS, REG_CONFIG, 0x02) ||
        !board_i2c_write_register(MPU6050_I2C_ADDRESS, REG_SMPLRT_DIV, 4) ||
        !board_i2c_write_register(MPU6050_I2C_ADDRESS, REG_GYRO_CONFIG, 0x10) ||
        !board_i2c_write_register(MPU6050_I2C_ADDRESS, REG_ACCEL_CONFIG, 0x10)) {
        return false;
    }
    sleep_ms(100);
    initialized = true;
    return true;
}

bool mpu6050_read(mpu6050_sample_t *sample) {
    uint8_t data[14];
    if (!initialized || sample == NULL ||
        !board_i2c_read_registers(MPU6050_I2C_ADDRESS, REG_ACCEL_XOUT_H,
                                  data, sizeof(data))) {
        return false;
    }
    // One burst captures acceleration, temperature (skipped), and rotation.
    // Sensitivities correspond to the ranges selected in mpu6050_init().
    sample->ax_g = signed_word(data + 0) / 4096.0f;
    sample->ay_g = signed_word(data + 2) / 4096.0f;
    sample->az_g = signed_word(data + 4) / 4096.0f;
    sample->gx_dps = signed_word(data + 8) / 32.8f;
    sample->gy_dps = signed_word(data + 10) / 32.8f;
    sample->gz_dps = signed_word(data + 12) / 32.8f;
    return true;
}
