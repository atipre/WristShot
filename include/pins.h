#ifndef WRISTSHOT_PINS_H
#define WRISTSHOT_PINS_H

// RP2350 GPIO numbers, NOT package pins or Proton header positions.
// Breadboard assignments; component substitutions are documented in README.md.
#define PIN_IMU_SDA       4u
#define PIN_IMU_SCL       5u
// Park the assembled device's unused actuator controls low in board_init().
#define PIN_HAPTIC_EN    10u

#define PIN_TFT_CS       17u
#define PIN_TFT_SCK      18u
#define PIN_TFT_MOSI     19u
#define PIN_TFT_DC       20u
// Shared with the Proton's GP21 user button. Keep that button released.
// LCD reset is slow; SPI clock/data use the separate GP18/GP19 pins.
#define PIN_TFT_RST      21u
#define PIN_TFT_LED      22u
#define PIN_SHOT_BUTTON  26u
#define PIN_SD_MISO      24u
#define PIN_SD_CS        25u
#define PIN_SD_MOSI      27u
// Moved off GP26 to preserve the Proton's shot button.
#define PIN_SD_SCK       30u
#define PIN_SPEAKER_PWM  31u

// Flex/bend sensor divider, replacing the FSR in the original schematic.
#define PIN_FLEX_ADC     40u
#define FLEX_ADC_CHANNEL  0u

// Hardware buses used by the IMU and TFT.
#define WRISTSHOT_I2C        i2c0
#define WRISTSHOT_TFT_SPI    spi0

// Actual breadboard uses MPU-6050 in place of the schematic's BMI270.
// MPU-6050 AD0 low selects 0x68; AD0 high selects 0x69.
#define MPU6050_I2C_ADDRESS  0x68u

#endif
