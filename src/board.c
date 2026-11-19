#include "board.h"
#include "pins.h"

#include "hardware/adc.h"
#include "hardware/i2c.h"
#include "pico/stdlib.h"

static void output_low(uint pin) {
    gpio_init(pin);
    gpio_put(pin, false);
    gpio_set_dir(pin, GPIO_OUT);
}

static void i2c_start(void) {
    i2c_init(WRISTSHOT_I2C, 100000);
    gpio_set_function(PIN_IMU_SDA, GPIO_FUNC_I2C);
    gpio_set_function(PIN_IMU_SCL, GPIO_FUNC_I2C);
    gpio_pull_up(PIN_IMU_SDA);
    gpio_pull_up(PIN_IMU_SCL);
}

static bool wait_scl_high(void) {
    // Bound clock stretching / a stuck clock so recovery cannot hang.
    for (uint i = 0; i < 100; ++i) {
        if (gpio_get(PIN_IMU_SCL)) return true;
        sleep_us(5);
    }
    return false;
}

bool board_i2c_recover(void) {
    i2c_deinit(WRISTSHOT_I2C);
    // Open drain: drive only LOW, release to the pull-ups for HIGH.
    gpio_init(PIN_IMU_SDA);
    gpio_init(PIN_IMU_SCL);
    gpio_put(PIN_IMU_SDA, false);
    gpio_put(PIN_IMU_SCL, false);
    gpio_pull_up(PIN_IMU_SDA);
    gpio_pull_up(PIN_IMU_SCL);

    bool cleared = wait_scl_high();
    // NXP UM10204 section 3.1.16: up to nine clocks to free SDA.
    for (uint i = 0; cleared && !gpio_get(PIN_IMU_SDA) && i < 9; ++i) {
        gpio_set_dir(PIN_IMU_SCL, GPIO_OUT);
        sleep_us(5);
        gpio_set_dir(PIN_IMU_SCL, GPIO_IN);
        cleared = wait_scl_high();
        sleep_us(5);
    }
    if (cleared) {
        // STOP: SDA rises while SCL is high. Establish SDA low with SCL low.
        gpio_set_dir(PIN_IMU_SCL, GPIO_OUT);
        gpio_set_dir(PIN_IMU_SDA, GPIO_OUT);
        sleep_us(5);
        gpio_set_dir(PIN_IMU_SCL, GPIO_IN);
        cleared = wait_scl_high();
        sleep_us(5);
        gpio_set_dir(PIN_IMU_SDA, GPIO_IN);
        sleep_us(5);
        cleared = cleared && gpio_get(PIN_IMU_SDA) && gpio_get(PIN_IMU_SCL);
    }
    // Release both pins and restore the peripheral even if clearing failed.
    gpio_set_dir(PIN_IMU_SDA, GPIO_IN);
    gpio_set_dir(PIN_IMU_SCL, GPIO_IN);
    i2c_start();
    return cleared;
}

void board_init(void) {
    // Keep unused actuator outputs inactive on the assembled device.
    output_low(PIN_HAPTIC_EN);
    output_low(PIN_SPEAKER_PWM);

    adc_init();
    adc_gpio_init(PIN_FLEX_ADC);
    adc_select_input(FLEX_ADC_CHANNEL);

    gpio_init(PIN_SHOT_BUTTON);
    gpio_set_dir(PIN_SHOT_BUTTON, GPIO_IN);
    gpio_pull_down(PIN_SHOT_BUTTON);

    // External pull-ups are shown in the schematic; internal ones also help
    // during development. Use suitable external pull-ups in hardware.
    i2c_start();

    // The TFT worker configures its own pins on core 1.
}

uint16_t board_read_flex(void) {
    adc_select_input(FLEX_ADC_CHANNEL);
    return adc_read();
}

bool board_shot_button_pressed(void) {
    return gpio_get(PIN_SHOT_BUTTON);
}

bool board_i2c_read_register(uint8_t address, uint8_t reg, uint8_t *value) {
    return board_i2c_read_registers(address, reg, value, 1);
}

bool board_i2c_read_registers(uint8_t address, uint8_t reg, uint8_t *data,
                              size_t length) {
    if (data == NULL || length == 0) {
        return false;
    }
    const uint timeout_us = 2000;
    if (i2c_write_timeout_us(WRISTSHOT_I2C, address, &reg, 1, true,
                            timeout_us) != 1) {
        return false;
    }
    return i2c_read_timeout_us(WRISTSHOT_I2C, address, data, length, false,
                               timeout_us) == (int)length;
}

bool board_i2c_write_register(uint8_t address, uint8_t reg, uint8_t value) {
    const uint8_t data[] = {reg, value};
    return i2c_write_timeout_us(WRISTSHOT_I2C, address, data, sizeof(data),
                                false, 2000) == (int)sizeof(data);
}
