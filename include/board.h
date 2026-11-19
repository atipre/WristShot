#ifndef WRISTSHOT_BOARD_H
#define WRISTSHOT_BOARD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void board_init(void);
uint16_t board_read_flex(void);
bool board_shot_button_pressed(void);

// I2C transfers return false on a timeout or bus error.
// Clear an interrupted transfer and restore I2C0; false if a line stays low.
// Call only when no capture or other I2C transfer is active.
bool board_i2c_recover(void);
bool board_i2c_read_register(uint8_t address, uint8_t reg, uint8_t *value);
bool board_i2c_read_registers(uint8_t address, uint8_t reg, uint8_t *data,
                              size_t length);
bool board_i2c_write_register(uint8_t address, uint8_t reg, uint8_t value);

#endif
