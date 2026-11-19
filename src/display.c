#include "display.h"
#include "tft.h"
#include "rotation.h"

#include <math.h>
#include <stdio.h>
#include "pico/critical_section.h"
#include "pico/multicore.h"
#include "pico/stdlib.h"

typedef enum { PAGE_LIVE, PAGE_ROTATION, PAGE_SHOT } page_t;
typedef struct {
    uint32_t reads, errors, page_version;
    mpu6050_sample_t motion;
    bool valid;
    page_t page;
    rotation_tracker_t rotation;
    shot_view_t shot;
} display_state_t;

static critical_section_t state_lock;
static display_state_t state;

static void text(int x, int y, const char *s, uint16_t color, tft_font_t font) {
    tft_draw_text(x, y, s, color, TFT_BLACK, font);
}

static void live_layout(bool polar) {
    tft_fill_rect(0, 0, TFT_WIDTH, TFT_HEIGHT, TFT_BLACK);
    text(8, 4, "WRISTSHOT", TFT_CYAN, TFT_FONT_TITLE);
    text(8, 38, polar ? "L LIVE R ZERO GP26 SHOT A:DEG S:D/S" : "MPU-6050 / I2C0 / LIVE",
         TFT_WHITE, TFT_FONT_SMALL);
    tft_draw_line(8, 54, 311, 54, TFT_BLUE);
    text(8, 62, "ACCELERATION G", TFT_CYAN, TFT_FONT_SMALL);
    text(8, 100, "ROTATION DEG/S", TFT_CYAN, TFT_FONT_SMALL);
    if (!polar) {
        text(8, 154, "AZ HISTORY -2 TO +2 G", TFT_WHITE, TFT_FONT_SMALL);
        tft_draw_line(8, 196, 311, 196, TFT_BLUE);
        text(8, 226, "L LIVE / R ROTATION / GP26 SHOT", TFT_WHITE, TFT_FONT_SMALL);
    }
}

static void draw_rotation_gauges(const display_state_t *s) {
    const float rates[] = {s->motion.gx_dps, s->motion.gy_dps, s->motion.gz_dps};
    const char *names[] = {"X", "Y", "Z"};
    const int centers[] = {54, 160, 266};
    const int cy = 190, radius = 23;
    const float radians = 0.01745329252f;
    for (unsigned axis = 0; axis < 3; ++axis) {
        const int cx = centers[axis];
        // Only clear this gauge's region, keeping the live readouts above it.
        tft_fill_rect(cx - 48, 153, 96, 87, TFT_BLACK);
        text(cx - 3, 154, names[axis], TFT_CYAN, TFT_FONT_SMALL);
        for (unsigned degree = 0; degree < 360; degree += 15) {
            const float a = (float)degree * radians;
            const float b = (float)(degree + 15) * radians;
            tft_draw_line(cx + (int)lroundf(sinf(a) * radius),
                          cy - (int)lroundf(cosf(a) * radius),
                          cx + (int)lroundf(sinf(b) * radius),
                          cy - (int)lroundf(cosf(b) * radius), TFT_BLUE);
        }
        // Zero is at the top; positive accumulated rotation sweeps clockwise.
        tft_draw_line(cx, cy - radius, cx, cy - radius + 3, TFT_WHITE);
        tft_draw_line(cx - 2, cy, cx + 2, cy, TFT_WHITE);
        tft_draw_line(cx, cy - 2, cx, cy + 2, TFT_WHITE);
        char label[24];
        if (s->valid) {
            const float speed = fabsf(rates[axis]);
            // Keep a short pointer visible at rest; saturate length at 180 deg/s.
            const float fraction = speed < 180.0f ? speed / 180.0f : 1.0f;
            const float length = 6.0f + fraction * 17.0f;
            const float angle = s->rotation.angle_deg[axis] * radians;
            const uint16_t color = speed < 0.5f ? TFT_WHITE :
                (rates[axis] > 0.0f ? TFT_GREEN : TFT_ORANGE);
            tft_draw_line(cx, cy, cx + (int)lroundf(sinf(angle) * length),
                          cy - (int)lroundf(cosf(angle) * length), color);
            snprintf(label, sizeof(label), "A%+6.1f", (double)s->rotation.angle_deg[axis]);
            text(cx - 21, 215, label, TFT_WHITE, TFT_FONT_SMALL);
            snprintf(label, sizeof(label), "S%+6.1f", (double)rates[axis]);
            text(cx - 21, 227, label, color, TFT_FONT_SMALL);
        } else {
            text(cx - 21, 215, "A   --", TFT_WHITE, TFT_FONT_SMALL);
            text(cx - 21, 227, "S   --", TFT_RED, TFT_FONT_SMALL);
        }
    }
}

static void update_live(const display_state_t *s) {
    char line[40];
    if (s->valid) {
        snprintf(line, sizeof(line), "X%+6.2f Y%+6.2f Z%+6.2f ",
                 (double)s->motion.ax_g, (double)s->motion.ay_g,
                 (double)s->motion.az_g);
        text(8, 78, line, TFT_WHITE, TFT_FONT_NORMAL);
        snprintf(line, sizeof(line), "X%+6.1f Y%+6.1f Z%+6.1f ",
                 (double)s->motion.gx_dps, (double)s->motion.gy_dps,
                 (double)s->motion.gz_dps);
        text(8, 116, line, TFT_WHITE, TFT_FONT_NORMAL);
    } else {
        tft_fill_rect(8, 78, 304, 16, TFT_BLACK);
        tft_fill_rect(8, 116, 304, 16, TFT_BLACK);
        text(8, 78, "IMU READ FAILED", TFT_RED, TFT_FONT_NORMAL);
    }
    snprintf(line, sizeof(line), "READS %lu ERR %lu          ",
             (unsigned long)s->reads, (unsigned long)s->errors);
    text(8, 136, line, s->valid ? TFT_GREEN : TFT_RED, TFT_FONT_SMALL);
}

static int graph_y(float value, float low, float high) {
    float fraction = (value - low) / (high - low);
    if (fraction < 0) fraction = 0;
    if (fraction > 1) fraction = 1;
    return 218 - (int)lroundf(fraction * 50.0f);
}

static void result_graph(const shot_result_t *r) {
    uint16_t low = 4095, high = 0;
    float speed_high = 20.0f;
    for (unsigned i = 0; i < SHOT_GRAPH_BINS; ++i) {
        const shot_graph_bin_t *b = &r->graph[i];
        if (!b->valid) continue;
        if (b->flex_min < low) low = b->flex_min;
        if (b->flex_max > high) high = b->flex_max;
        if (b->speed_max > speed_high) speed_high = b->speed_max;
    }
    const float flex_low = low > 50 ? (float)(low - 50) : 0;
    const float flex_high = high < 4045 ? (float)(high + 50) : 4095;
    text(8, 152, "FLEX", TFT_CYAN, TFT_FONT_SMALL);
    text(56, 152, "ROT SPEED", TFT_GREEN, TFT_FONT_SMALL);
    text(144, 152, "START/END |", TFT_WHITE, TFT_FONT_SMALL);
    const int32_t span = r->trace_end_ms - r->trace_start_ms;
    if (span > 0) {
        const int32_t marks[] = {0, (int32_t)r->duration_ms};
        for (unsigned m = 0; m < 2; ++m) {
            const int x = 8 + (int)((int64_t)(marks[m] - r->trace_start_ms) * 303 / span);
            for (int y = 168; y <= 218; y += 4) tft_fill_rect(x, y, 1, 2, TFT_WHITE);
        }
    }
    bool prior_flex = false, prior_speed = false;
    int old_x = 0, old_flex_y = 0, old_speed_y = 0;
    for (unsigned i = 0; i < SHOT_GRAPH_BINS; ++i) {
        const shot_graph_bin_t *b = &r->graph[i];
        const int x = 8 + (int)(i * 303 / (SHOT_GRAPH_BINS - 1));
        if (!b->valid) { prior_flex = prior_speed = false; continue; }
        const int y1 = graph_y(b->flex_min, flex_low, flex_high);
        const int y2 = graph_y(b->flex_max, flex_low, flex_high);
        const int middle = (y1 + y2) / 2;
        tft_draw_line(x, y1, x, y2, TFT_CYAN);
        if (prior_flex) tft_draw_line(old_x, old_flex_y, x, middle, TFT_CYAN);
        prior_flex = true;
        old_flex_y = middle;
        if (b->speed_valid) {
            const int y = graph_y(b->speed_max, 0, speed_high);
            if (prior_speed) tft_draw_line(old_x, old_speed_y, x, y, TFT_GREEN);
            else tft_fill_rect(x, y, 1, 1, TFT_GREEN);
            old_speed_y = y;
        }
        prior_speed = b->speed_valid;
        old_x = x;
    }
    char line[40];
    snprintf(line, sizeof(line), "%.2f TO %.2f S", (double)r->trace_start_ms / 1000.0,
             (double)r->trace_end_ms / 1000.0);
    text(8, 226, line, TFT_WHITE, TFT_FONT_SMALL);
    text(230, 226, "GP26 NEXT", TFT_CYAN, TFT_FONT_SMALL);
}

static void result_page(const shot_view_t *s) {
    char line[52];
    const shot_result_t *r = &s->result;
    snprintf(line, sizeof(line), "SHOT %lu COMPLETE", (unsigned long)s->completed_count);
    text(8, 38, line, TFT_GREEN, TFT_FONT_NORMAL);
    snprintf(line, sizeof(line), "TIME %.3f S PEAK %.1f D/S",
             (double)r->duration_ms / 1000.0, (double)r->peak_speed_dps);
    text(8, 62, line, TFT_WHITE, TFT_FONT_NORMAL);
    snprintf(line, sizeof(line), "MAX X %.1f Y %.1f Z %.1f D/S",
             (double)r->peak_axis_dps[0], (double)r->peak_axis_dps[1], (double)r->peak_axis_dps[2]);
    text(8, 82, line, TFT_WHITE, TFT_FONT_SMALL);
    snprintf(line, sizeof(line), "PEAK |A| %.2f G  PEAK AT %lu MS",
             (double)r->peak_accel_g, (unsigned long)r->time_to_peak_ms);
    text(8, 96, line, TFT_WHITE, TFT_FONT_SMALL);
    if (s->completed_count > 1) {
        snprintf(line, sizeof(line), "SESSION %lu AVG %.3f S VAR %.1f%%",
                 (unsigned long)s->completed_count, (double)s->mean_duration_ms / 1000.0,
                 (double)s->duration_variation_percent);
    } else {
        snprintf(line, sizeof(line), "SESSION 1 AVG %.3f S VAR --", (double)s->mean_duration_ms / 1000.0);
    }
    text(8, 110, line, TFT_WHITE, TFT_FONT_SMALL);
    text(8, 124, r->near_range_limit ? "RANGE LIMIT - REVIEW MOTION" :
         (r->missing_samples || r->timing_gaps ? "DATA GAPS - REVIEW MOTION" : "RETURNED STRAIGHT - CAPTURED"),
         r->near_range_limit || r->missing_samples || r->timing_gaps ? TFT_ORANGE : TFT_GREEN, TFT_FONT_SMALL);
    snprintf(line, sizeof(line), "FLEX %u-%u N%lu DROP%lu GAP%lu",
             (unsigned)r->flex_min, (unsigned)r->flex_max,
             (unsigned long)r->sample_count, (unsigned long)r->missing_samples,
             (unsigned long)r->timing_gaps);
    text(8, 138, line, TFT_WHITE, TFT_FONT_SMALL);
    result_graph(r);
}

static void shot_layout(const shot_view_t *s) {
    tft_fill_rect(0, 0, TFT_WIDTH, TFT_HEIGHT, TFT_BLACK);
    text(8, 4, "WRISTSHOT", TFT_CYAN, TFT_FONT_TITLE);
    tft_draw_line(8, 58, 311, 58, TFT_BLUE);
    if (s->phase == SHOT_COMPLETE) { result_page(s); return; }
    if (s->phase == SHOT_ERROR) {
        text(8, 38, "CAPTURE STOPPED", TFT_RED, TFT_FONT_NORMAL);
        text(8, 70, shot_error_text(s->error), TFT_ORANGE, TFT_FONT_NORMAL);
        text(8, 102, "GP26 RETRY / L R LIVE", TFT_WHITE, TFT_FONT_SMALL);
        return;
    }
    text(8, 38, s->phase == SHOT_PREPARING ? "HOLD STRAIGHT AND STILL" :
         (s->phase == SHOT_WAITING ? "READY - WAITING FOR BEND" : "RECORDING"),
         s->phase == SHOT_RECORDING ? TFT_ORANGE : TFT_GREEN, TFT_FONT_NORMAL);
    text(8, 64, "BEND <1000 / RETURN >1180", TFT_WHITE, TFT_FONT_SMALL);
    text(8, 226, "GP26 CANCEL", TFT_WHITE, TFT_FONT_SMALL);
}

static void update_shot(const display_state_t *s) {
    const shot_view_t *v = &s->shot;
    if (v->phase == SHOT_COMPLETE || v->phase == SHOT_ERROR) return;
    char line[48];
    snprintf(line, sizeof(line), "FLEX %4u FILTER %4u      ",
             (unsigned)v->flex_raw, (unsigned)v->flex_filtered);
    text(8, 82, line, TFT_WHITE, TFT_FONT_NORMAL);
    if (v->phase == SHOT_PREPARING) {
        tft_fill_rect(8, 104, 300, 6, TFT_BLUE);
        tft_fill_rect(8, 104, (int)(v->preparation_percent * 3), 6, TFT_GREEN);
        snprintf(line, sizeof(line), "NEUTRAL + GYRO BIAS %3u%%", v->preparation_percent);
    } else if (v->phase == SHOT_WAITING) {
        snprintf(line, sizeof(line), "WAITING %.1f S          ", (double)v->elapsed_ms / 1000.0);
    } else {
        snprintf(line, sizeof(line), "TIME %.3f S / RETURN STRAIGHT", (double)v->elapsed_ms / 1000.0);
    }
    text(8, 116, line, TFT_CYAN, TFT_FONT_SMALL);
    if (s->valid) {
        text(8, 138, "ACCELERATION G", TFT_CYAN, TFT_FONT_SMALL);
        snprintf(line, sizeof(line), "X%+6.2f Y%+6.2f Z%+6.2f",
                 (double)s->motion.ax_g, (double)s->motion.ay_g, (double)s->motion.az_g);
        text(8, 150, line, TFT_WHITE, TFT_FONT_NORMAL);
        text(8, 174, "ROTATION DEG/S", TFT_CYAN, TFT_FONT_SMALL);
        snprintf(line, sizeof(line), "X%+6.1f Y%+6.1f Z%+6.1f",
                 (double)s->motion.gx_dps, (double)s->motion.gy_dps, (double)s->motion.gz_dps);
        text(8, 186, line, TFT_WHITE, TFT_FONT_NORMAL);
    } else {
        tft_fill_rect(8, 138, 304, 64, TFT_BLACK);
        text(8, 150, "IMU READ FAILED", TFT_RED, TFT_FONT_NORMAL);
    }
}

static void display_task(void) {
    tft_init();
    uint32_t version = UINT32_MAX;
    unsigned chart_x = 8;
    while (true) {
        display_state_t snapshot;
        critical_section_enter_blocking(&state_lock);
        snapshot = state;
        critical_section_exit(&state_lock);
        if (snapshot.page_version != version) {
            version = snapshot.page_version;
            chart_x = 8;
            if (snapshot.page == PAGE_SHOT) shot_layout(&snapshot.shot);
            else live_layout(snapshot.page == PAGE_ROTATION);
        }
        if (snapshot.page == PAGE_SHOT) {
            update_shot(&snapshot);
            sleep_ms(200);
            continue;
        }
        update_live(&snapshot);
        if (snapshot.page == PAGE_ROTATION) {
            draw_rotation_gauges(&snapshot);
        } else {
            tft_fill_rect((int)chart_x, 172, 2, 48, TFT_BLACK);
            tft_fill_rect((int)chart_x, 196, 2, 1, TFT_BLUE);
            if (snapshot.valid) {
                float az = snapshot.motion.az_g;
                if (az < -2.0f) az = -2.0f;
                if (az > 2.0f) az = 2.0f;
                const int y = 196 - (int)(az * 11.0f);
                tft_fill_rect((int)chart_x, y, 2, 2, TFT_GREEN);
            }
            chart_x = chart_x >= 310 ? 8 : chart_x + 2;
        }
        sleep_ms(200);
    }
}

void display_start(void) {
    critical_section_init(&state_lock);
    multicore_launch_core1(display_task);
}

void display_submit_motion(uint32_t time_ms, const mpu6050_sample_t *motion,
                            bool valid) {
    critical_section_enter_blocking(&state_lock);
    state.valid = valid && motion != NULL;
    if (state.valid) state.motion = *motion;
    rotation_update(&state.rotation, time_ms, motion, state.valid);
    state.reads++;
    if (!state.valid) state.errors++;
    critical_section_exit(&state_lock);
}

void display_show_live(void) {
    critical_section_enter_blocking(&state_lock);
    state.page = PAGE_LIVE;
    state.page_version++;
    critical_section_exit(&state_lock);
}

void display_show_rotation(void) {
    critical_section_enter_blocking(&state_lock);
    rotation_reset(&state.rotation);
    state.page = PAGE_ROTATION;
    state.page_version++;
    critical_section_exit(&state_lock);
}

void display_publish_shot(const shot_view_t *shot) {
    critical_section_enter_blocking(&state_lock);
    if (shot->phase != state.shot.phase && shot->phase != SHOT_IDLE) {
        state.page = PAGE_SHOT;
        state.page_version++;
    }
    state.shot = *shot;
    critical_section_exit(&state_lock);
}

