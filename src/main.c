#include <stdio.h>

#include "board.h"
#include "mpu6050.h"
#include "display.h"
#include "shot.h"
#include "pico/stdlib.h"
#include "pico/stdio_usb.h"
#include "sd_spi.h"
#include "audio.h"



#define SAMPLE_PERIOD_US  5000u
#define DISPLAY_PERIOD_MS  200u
#define IMU_RETRY_MS       1000u
#define IMU_FAILED_READS   10u

static bool restore_imu(void) {
    if (!board_i2c_recover()) {
        if (stdio_usb_connected()) printf("MPU-6050 recovery failed: I2C line held low; will retry.\n");
        return false;
    }
    const bool ready = mpu6050_init();
    if (stdio_usb_connected()) {
        printf("MPU-6050 initialization: %s.\n", ready ? "OK" : "FAILED; will retry");
    }
    return ready;
}

static void print_shot_state(const shot_view_t *s) {
    switch (s->phase) {
        case SHOT_IDLE:
            printf("LIVE: press GP26 to arm a shot.\n");
            break;
        case SHOT_PREPARING:
            printf("PREPARING: hold the flex sensor straight and IMU still for one second.\n");
            break;
        case SHOT_WAITING:
            printf("READY - WAITING FOR WRIST BEND.\n");
            break;
        case SHOT_RECORDING:
            printf("RECORDING: return the flex sensor straight to finish.\n");
            break;
        case SHOT_COMPLETE:
            printf("SHOT %lu COMPLETE: %.3f s, peak rotation %.2f deg/s, peak acceleration %.3f g (includes gravity).\n",
                   (unsigned long)s->completed_count, (double)s->result.duration_ms / 1000.0,
                   (double)s->result.peak_speed_dps, (double)s->result.peak_accel_g);
            printf("Peak XYZ: %.2f / %.2f / %.2f deg/s; peak at %lu ms; samples %lu; missing %lu.\n",
                   (double)s->result.peak_axis_dps[0], (double)s->result.peak_axis_dps[1],
                   (double)s->result.peak_axis_dps[2], (unsigned long)s->result.time_to_peak_ms,
                   (unsigned long)s->result.sample_count, (unsigned long)s->result.missing_samples);
            if (s->completed_count > 1) {
                printf("Session mean duration %.3f s; duration variation %.1f%%.\n",
                       (double)s->mean_duration_ms / 1000.0, (double)s->duration_variation_percent);
            } else {
                printf("First completed capture; duration variation is available after two attempts.\n");
            }
            printf("GP26 starts the next attempt.\n");
            printf("Timing gaps: %lu; largest sample interval: %lu ms.\n",
                   (unsigned long)s->result.timing_gaps, (unsigned long)s->result.max_sample_gap_ms);
            if (s->result.near_range_limit) printf("Sensor range limit reached: review the recorded peaks.\n");
            break;
        case SHOT_ERROR:
            printf("CAPTURE STOPPED: %s. Not counted. Press GP26 to retry.\n", shot_error_text(s->error));
            break;
    }
}

int main(void) {
    stdio_init_all();
    board_init();
    audio_init();
    bool sd_ready = sd_spi_init();
    shot_init();
    display_start();
    bool imu_ready = restore_imu();
    uint32_t last_imu_retry_ms = to_ms_since_boot(get_absolute_time());
    uint32_t failed_reads = 0;

    absolute_time_t next_sample = get_absolute_time();
    uint32_t last_display_ms = to_ms_since_boot(next_sample);
    shot_phase_t previous_phase = SHOT_IDLE;
    bool console_was_connected = false;
    while (true) {
        const bool connected = stdio_usb_connected();
        const bool new_console = connected && !console_was_connected;
        console_was_connected = connected;
        if (new_console) {
            printf("\nWristShot: MPU-6050 I2C / ILI9341 SPI / 200 Hz motion capture.\n");
            printf("MPU-6050 status: %s.\n", imu_ready && failed_reads == 0 ? "OK" : "unavailable; automatic retry enabled");
            printf("Regular views: l live, r XYZ rotation. GP26 arms a shot; GP21 remains LCD reset.\n");
            printf("SD card initialization: %s\n", sd_ready ? "OK" : "FAILED");
            printf("Press 'b' to test the speaker.\n");
        }

        const int command = getchar_timeout_us(0);


        if (connected && (command == 'b' || command == 'B')) {
            if (!shot_active()) {
                audio_test_start(to_ms_since_boot(get_absolute_time()));
                printf("PWM speaker test started.\n");
            }
        }


        if (connected && (command == 'l' || command == 'L' || command == 'r' || command == 'R')) {
            if (shot_active()) {
                printf("Capture active. GP26 cancels; views are available after the attempt.\n");
            } else if (command == 'l' || command == 'L') {
                display_show_live();
                printf("Live view.\n");
            } else {
                display_show_rotation();
                printf("XYZ rotation view; relative angles zeroed.\n");
            }
        }

        mpu6050_sample_t motion;
        const bool valid = imu_ready && mpu6050_read(&motion);
        if (valid) failed_reads = 0;
        else if (failed_reads < IMU_FAILED_READS) ++failed_reads;
        const uint16_t flex_raw = board_read_flex();
        const uint32_t now_ms = to_ms_since_boot(get_absolute_time());
        audio_update(now_ms);
        shot_update(now_ms, flex_raw, valid ? &motion : NULL, valid, board_shot_button_pressed());
        display_submit_motion(now_ms, valid ? &motion : NULL, valid);
        const shot_view_t *s = shot_view();
        const bool changed = s->phase != previous_phase;
        if (changed || (uint32_t)(now_ms - last_display_ms) >= DISPLAY_PERIOD_MS) {
            display_publish_shot(s);
            last_display_ms = now_ms;
        }
        if (connected && (changed || new_console)) print_shot_state(s);
        previous_phase = s->phase;

        // A prolonged outage first ends the attempt through shot_update().
        // Resetting/configuring the MPU takes ~300 ms; never do it in a shot.
        if (!shot_active() && (!imu_ready || failed_reads >= IMU_FAILED_READS) &&
            (uint32_t)(now_ms - last_imu_retry_ms) >= IMU_RETRY_MS) {
            if (connected) printf("Retrying MPU-6050: clearing I2C and reinitializing.\n");
            imu_ready = restore_imu();
            failed_reads = 0;
            last_imu_retry_ms = to_ms_since_boot(get_absolute_time());
            next_sample = get_absolute_time();
        }

        next_sample = delayed_by_us(next_sample, SAMPLE_PERIOD_US);
        if (time_reached(next_sample)) {
            next_sample = delayed_by_us(get_absolute_time(), SAMPLE_PERIOD_US);
        }
        sleep_until(next_sample);
    }
}
