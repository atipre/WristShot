#include "shot.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#define SAMPLE_PERIOD_MS       5u
#define PREPARATION_MS      1000u
#define BUTTON_DEBOUNCE_MS    30u
#define MAX_DATA_GAP_MS       50u
#define MIN_DURATION_MS      100u
#define RING_CAPACITY         64u
#define SAMPLE_CAPACITY ((SHOT_MAX_DURATION_MS + SHOT_PRETRIGGER_MS + SHOT_CONFIRM_MS) / SAMPLE_PERIOD_MS + 32u)

typedef struct {
    uint32_t time_ms;
    uint16_t raw, filtered;
    mpu6050_sample_t motion;
    bool valid;
} sample_t;

static shot_view_t view;
static sample_t ring[RING_CAPACITY], recording[SAMPLE_CAPACITY];
static size_t ring_head, ring_count, recording_count;
static uint16_t filter[5];
static unsigned filter_index, filter_count;
static bool button_initialized, button_raw, button_stable;
static uint32_t button_change_ms, phase_start_ms, candidate_ms, start_ms;
static uint32_t last_valid_ms, last_record_ms;
static bool candidate, have_last_valid;
static bool have_last_update;
static uint32_t last_update_ms;
static float bias[3], calibration_mean[6], calibration_m2[6];
static unsigned calibration_count;
static uint32_t calibration_start_ms;
static float duration_m2;

static bool valid_motion(const mpu6050_sample_t *m) {
    return m && isfinite(m->ax_g) && isfinite(m->ay_g) && isfinite(m->az_g) &&
        isfinite(m->gx_dps) && isfinite(m->gy_dps) && isfinite(m->gz_dps);
}

static uint16_t filtered_flex(uint16_t raw) {
    filter[filter_index] = raw;
    filter_index = (filter_index + 1) % 5;
    if (filter_count < 5) filter_count++;
    uint16_t sorted[5];
    memcpy(sorted, filter, filter_count * sizeof(*sorted));
    for (unsigned i = 1; i < filter_count; ++i) {
        const uint16_t value = sorted[i];
        unsigned j = i;
        while (j && sorted[j - 1] > value) { sorted[j] = sorted[j - 1]; j--; }
        sorted[j] = value;
    }
    return sorted[filter_count / 2];
}

static bool button_event(uint32_t now, bool pressed) {
    if (!button_initialized) {
        button_initialized = true;
        button_raw = button_stable = pressed;
        button_change_ms = now;
        return false; // A button held through startup must be released first.
    }
    if (pressed != button_raw) { button_raw = pressed; button_change_ms = now; }
    if (pressed != button_stable && (uint32_t)(now - button_change_ms) >= BUTTON_DEBOUNCE_MS) {
        button_stable = pressed;
        return pressed;
    }
    return false;
}

bool shot_active(void) {
    return view.phase == SHOT_PREPARING || view.phase == SHOT_WAITING ||
        view.phase == SHOT_RECORDING;
}

static void fail(shot_error_t error) {
    view.phase = SHOT_ERROR;
    view.error = error;
    candidate = false;
}

static void reset_calibration(void) {
    calibration_count = 0;
    view.preparation_percent = 0;
    memset(calibration_mean, 0, sizeof(calibration_mean));
    memset(calibration_m2, 0, sizeof(calibration_m2));
}

static void arm(uint32_t now) {
    view.phase = SHOT_PREPARING;
    view.error = SHOT_NO_ERROR;
    view.elapsed_ms = 0;
    phase_start_ms = now;
    recording_count = 0;
    candidate = false;
    reset_calibration();
}

static void prepare(uint32_t now, const sample_t *s) {
    if ((uint32_t)(now - phase_start_ms) >= SHOT_WAIT_TIMEOUT_MS) {
        fail(SHOT_ARM_TIMEOUT);
        return;
    }
    if (!s->valid || s->filtered <= SHOT_RETURN_ADC || s->raw >= 4085) {
        reset_calibration();
        return;
    }
    const mpu6050_sample_t *m = &s->motion;
    const float a2 = m->ax_g*m->ax_g + m->ay_g*m->ay_g + m->az_g*m->az_g;
    const float w2 = m->gx_dps*m->gx_dps + m->gy_dps*m->gy_dps + m->gz_dps*m->gz_dps;
    if (a2 < 0.64f || a2 > 1.69f || w2 > 144.0f) {
        reset_calibration();
        return;
    }
    if (!calibration_count) calibration_start_ms = now;
    const float values[] = {m->gx_dps, m->gy_dps, m->gz_dps, m->ax_g, m->ay_g, m->az_g};
    calibration_count++;
    for (unsigned i = 0; i < 6; ++i) {
        const float delta = values[i] - calibration_mean[i];
        calibration_mean[i] += delta / (float)calibration_count;
        calibration_m2[i] += delta * (values[i] - calibration_mean[i]);
    }
    const uint32_t elapsed = now - calibration_start_ms;
    view.preparation_percent = elapsed >= PREPARATION_MS ? 100 : elapsed * 100 / PREPARATION_MS;
    if (elapsed < PREPARATION_MS || calibration_count < 150) return;
    for (unsigned i = 0; i < 6; ++i) {
        const float variance = calibration_m2[i] / (float)(calibration_count - 1);
        if (variance > (i < 3 ? 0.5625f : 0.0025f)) {
            reset_calibration();
            return;
        }
    }
    memcpy(bias, calibration_mean, sizeof(bias));
    view.phase = SHOT_WAITING;
    phase_start_ms = now;
    candidate = false;
}

static float speed_of(const sample_t *s, float axes[3]) {
    axes[0] = s->motion.gx_dps - bias[0];
    axes[1] = s->motion.gy_dps - bias[1];
    axes[2] = s->motion.gz_dps - bias[2];
    return sqrtf(axes[0]*axes[0] + axes[1]*axes[1] + axes[2]*axes[2]);
}

static void begin_recording(uint32_t now) {
    start_ms = candidate_ms;
    recording_count = 0;
    for (size_t i = 0; i < ring_count; ++i) {
        const sample_t *s = &ring[(ring_head + RING_CAPACITY - ring_count + i) % RING_CAPACITY];
        if ((int32_t)(s->time_ms - start_ms) >= -(int32_t)SHOT_PRETRIGGER_MS) {
            recording[recording_count++] = *s;
        }
    }
    last_record_ms = now;
    view.phase = SHOT_RECORDING;
    view.elapsed_ms = now - start_ms;
    candidate = false;
}

static void finish(uint32_t end_ms) {
    shot_result_t *r = &view.result;
    memset(r, 0, sizeof(*r));
    r->duration_ms = end_ms - start_ms;
    if (r->duration_ms < MIN_DURATION_MS) { fail(SHOT_TOO_SHORT); return; }
    r->flex_min = 4095;
    bool have_previous = false;
    uint32_t previous_ms = 0;
    for (size_t i = 0; i < recording_count; ++i) {
        const sample_t *s = &recording[i];
        const int32_t relative = (int32_t)(s->time_ms - start_ms);
        if (relative < 0 || (uint32_t)relative > r->duration_ms) continue;
        if (have_previous) {
            const uint32_t gap = s->time_ms - previous_ms;
            if (gap > r->max_sample_gap_ms) r->max_sample_gap_ms = gap;
            if (gap > SAMPLE_PERIOD_MS + 2) r->timing_gaps++;
        }
        previous_ms = s->time_ms;
        have_previous = true;
        r->sample_count++;
        if (s->raw < r->flex_min) r->flex_min = s->raw;
        if (s->raw > r->flex_max) r->flex_max = s->raw;
        if (!s->valid) { r->missing_samples++; continue; }
        float axes[3];
        const float speed = speed_of(s, axes);
        if (speed > r->peak_speed_dps) {
            r->peak_speed_dps = speed;
            r->time_to_peak_ms = (uint32_t)relative;
        }
        for (unsigned axis = 0; axis < 3; ++axis) {
            if (fabsf(axes[axis]) > r->peak_axis_dps[axis]) r->peak_axis_dps[axis] = fabsf(axes[axis]);
        }
        const mpu6050_sample_t *m = &s->motion;
        const float accel = sqrtf(m->ax_g*m->ax_g + m->ay_g*m->ay_g + m->az_g*m->az_g);
        if (accel > r->peak_accel_g) r->peak_accel_g = accel;
        if (fabsf(m->ax_g) >= 7.95f || fabsf(m->ay_g) >= 7.95f || fabsf(m->az_g) >= 7.95f ||
            fabsf(m->gx_dps) >= 995.0f || fabsf(m->gy_dps) >= 995.0f || fabsf(m->gz_dps) >= 995.0f) {
            r->near_range_limit = true;
        }
    }
    if (!r->sample_count || r->missing_samples * 20 > r->sample_count) {
        fail(SHOT_IMU_ERROR);
        return;
    }
    r->trace_start_ms = (int32_t)(recording[0].time_ms - start_ms);
    r->trace_end_ms = (int32_t)(recording[recording_count - 1].time_ms - start_ms);
    const uint32_t span = (uint32_t)(r->trace_end_ms - r->trace_start_ms);
    for (size_t i = 0; i < recording_count; ++i) {
        const sample_t *s = &recording[i];
        const uint32_t offset = s->time_ms - recording[0].time_ms;
        size_t bin = span ? (uint64_t)offset * (SHOT_GRAPH_BINS - 1) / span : 0;
        if (bin >= SHOT_GRAPH_BINS) bin = SHOT_GRAPH_BINS - 1;
        shot_graph_bin_t *b = &r->graph[bin];
        if (!b->valid) { b->flex_min = b->flex_max = s->filtered; b->valid = true; }
        if (s->filtered < b->flex_min) b->flex_min = s->filtered;
        if (s->filtered > b->flex_max) b->flex_max = s->filtered;
        if (s->valid) {
            float axes[3];
            const float speed = speed_of(s, axes);
            if (speed > b->speed_max) b->speed_max = speed;
            b->speed_valid = true;
        }
    }
    view.completed_count++;
    const float delta = (float)r->duration_ms - view.mean_duration_ms;
    view.mean_duration_ms += delta / (float)view.completed_count;
    duration_m2 += delta * ((float)r->duration_ms - view.mean_duration_ms);
    view.duration_variation_percent = view.completed_count > 1 ?
        100.0f * sqrtf(duration_m2 / (float)view.completed_count) / view.mean_duration_ms : 0.0f;
    view.phase = SHOT_COMPLETE;
    view.elapsed_ms = r->duration_ms;
}

void shot_init(void) {
    memset(&view, 0, sizeof(view));
    memset(bias, 0, sizeof(bias));
    ring_head = ring_count = recording_count = 0;
    filter_index = filter_count = 0;
    button_initialized = candidate = have_last_valid = have_last_update = false;
    duration_m2 = 0;
    reset_calibration();
}

void shot_update(uint32_t now_ms, uint16_t flex_raw,
                   const mpu6050_sample_t *motion, bool valid, bool button) {
    const bool update_gap = have_last_update && (uint32_t)(now_ms - last_update_ms) > MAX_DATA_GAP_MS;
    last_update_ms = now_ms;
    have_last_update = true;
    sample_t current = {.time_ms = now_ms, .raw = flex_raw,
                         .filtered = filtered_flex(flex_raw),
                         .valid = valid && valid_motion(motion)};
    if (current.valid) {
        current.motion = *motion;
        last_valid_ms = now_ms;
        have_last_valid = true;
    }
    view.flex_raw = current.raw;
    view.flex_filtered = current.filtered;
    view.imu_valid = current.valid;
    ring[ring_head] = current;
    ring_head = (ring_head + 1) % RING_CAPACITY;
    if (ring_count < RING_CAPACITY) ring_count++;

    if (button_event(now_ms, button)) {
        if (shot_active()) fail(SHOT_CANCELLED);
        else if (!current.valid) fail(SHOT_IMU_ERROR);
        else if (current.raw < 10 || current.raw >= 4085) fail(SHOT_FLEX_ERROR);
        else arm(now_ms);
        return;
    }
    if (!shot_active()) return;
    if (update_gap) { fail(SHOT_DATA_GAP); return; }
    if (current.raw < 10 || current.raw >= 4085) { fail(SHOT_FLEX_ERROR); return; }
    if (!have_last_valid || (uint32_t)(now_ms - last_valid_ms) > MAX_DATA_GAP_MS) {
        fail(SHOT_IMU_ERROR);
        return;
    }
    if (view.phase == SHOT_PREPARING) { prepare(now_ms, &current); return; }
    if (view.phase == SHOT_WAITING) {
        view.elapsed_ms = now_ms - phase_start_ms;
        if (view.elapsed_ms >= SHOT_WAIT_TIMEOUT_MS) { fail(SHOT_ARM_TIMEOUT); return; }
        if (current.filtered < SHOT_START_ADC) {
            if (!candidate) { candidate = true; candidate_ms = now_ms; }
            if ((uint32_t)(now_ms - candidate_ms) >= SHOT_CONFIRM_MS) begin_recording(now_ms);
        } else candidate = false;
        return;
    }
    view.elapsed_ms = now_ms - start_ms;
    if ((uint32_t)(now_ms - last_record_ms) > MAX_DATA_GAP_MS) { fail(SHOT_DATA_GAP); return; }
    last_record_ms = now_ms;
    if (view.elapsed_ms >= SHOT_MAX_DURATION_MS || recording_count >= SAMPLE_CAPACITY) {
        fail(SHOT_NO_RETURN);
        return;
    }
    recording[recording_count++] = current;
    if (current.filtered > SHOT_RETURN_ADC) {
        if (!candidate) { candidate = true; candidate_ms = now_ms; }
        if ((uint32_t)(now_ms - candidate_ms) >= SHOT_CONFIRM_MS) finish(candidate_ms);
    } else candidate = false;
}

const shot_view_t *shot_view(void) { return &view; }

const char *shot_error_text(shot_error_t error) {
    switch (error) {
        case SHOT_CANCELLED: return "CANCELLED";
        case SHOT_IMU_ERROR: return "IMU DATA MISSING";
        case SHOT_FLEX_ERROR: return "CHECK FLEX WIRING";
        case SHOT_ARM_TIMEOUT: return "NO READY BEND - RETRY";
        case SHOT_NO_RETURN: return "NO STRAIGHT RETURN";
        case SHOT_TOO_SHORT: return "BEND TOO BRIEF";
        case SHOT_DATA_GAP: return "SAMPLING GAP";
        default: return "";
    }
}
