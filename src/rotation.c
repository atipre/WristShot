#include "rotation.h"

#include <math.h>
#include <string.h>

void rotation_reset(rotation_tracker_t *tracker) {
    memset(tracker, 0, sizeof(*tracker));
}

void rotation_update(rotation_tracker_t *tracker, uint32_t time_ms,
                       const mpu6050_sample_t *motion, bool valid) {
    if (!valid || motion == NULL || !isfinite(motion->gx_dps) ||
        !isfinite(motion->gy_dps) || !isfinite(motion->gz_dps)) {
        tracker->previous_valid = false;
        return;
    }
    const float rates[] = {motion->gx_dps, motion->gy_dps, motion->gz_dps};
    const uint32_t elapsed_ms = time_ms - tracker->previous_ms;
    if (tracker->previous_valid && elapsed_ms <= 100) {
        const float half_dt = (float)elapsed_ms * 0.0005f;
        for (unsigned i = 0; i < 3; ++i) {
            const float angle = tracker->angle_deg[i] +
                (tracker->previous_dps[i] + rates[i]) * half_dt;
            // Keep signed readouts in [-180,180), with a continuous circular needle.
            float wrapped = fmodf(angle + 180.0f, 360.0f);
            if (wrapped < 0.0f) wrapped += 360.0f;
            tracker->angle_deg[i] = wrapped - 180.0f;
        }
    }
    memcpy(tracker->previous_dps, rates, sizeof(rates));
    tracker->previous_ms = time_ms;
    tracker->previous_valid = true;
}
