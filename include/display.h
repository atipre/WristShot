#ifndef WRISTSHOT_DISPLAY_H
#define WRISTSHOT_DISPLAY_H

#include <stdbool.h>
#include <stdint.h>
#include "mpu6050.h"
#include "shot.h"
#include "sd_log.h"

// Start the display worker on core 1 once, after board_init().
void display_start(void);
// Copy the latest reading into a mailbox; this never draws or waits for SPI.
void display_submit_motion(uint32_t time_ms, const mpu6050_sample_t *motion,
                            bool valid);
void display_show_live(void);
// Show three polar gauges and reset their relative angle estimates to zero.
void display_show_rotation(void);
void display_show_history(void);
void display_publish_storage(const sd_log_view_t *storage);
// Publish shot status/results. A phase change opens the shot flow automatically.
void display_publish_shot(const shot_view_t *shot);

#endif
