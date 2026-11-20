#include "audio.h"
#include "pins.h"
#include "swish_samples.h"
#include "hardware/pwm.h"
#include "hardware/sync.h"
#include "pico/time.h"
#include "pico/stdlib.h"

static uint slice_num, channel_num;
static repeating_timer_t sample_timer;
static volatile unsigned sample_index;
static volatile bool playing;

// The PWM carrier is much higher than the 8 kHz PCM sample rate.
// Audio is 8-bit unsigned PCM (128 is silence), not a 1 kHz beep.
static bool sample_tick(repeating_timer_t *timer) {
    (void)timer;
    if (!playing) return true;
    unsigned i = sample_index;
    if (i < SWISH_SAMPLE_COUNT) {
        pwm_set_chan_level(slice_num, channel_num, swish_samples[i]);
        sample_index = i + 1;
    } else {
        pwm_set_chan_level(slice_num, channel_num, 128);
        playing = false;
    }
    return true;
}

void audio_init(void) {
    gpio_set_function(PIN_SPEAKER_PWM, GPIO_FUNC_PWM);
    slice_num = pwm_gpio_to_slice_num(PIN_SPEAKER_PWM);
    channel_num = pwm_gpio_to_channel(PIN_SPEAKER_PWM);
    pwm_config cfg = pwm_get_default_config();
    pwm_config_set_wrap(&cfg, 255);
    pwm_init(slice_num, &cfg, true);
    pwm_set_chan_level(slice_num, channel_num, 128);
    sample_index = 0;
    playing = false;
    // 125 us per sample = 8000 samples/s. Negative delay reduces drift.
    if (!add_repeating_timer_us(-125, sample_tick, NULL, &sample_timer)) {
        // Fail silent if timer allocation fails.
        pwm_set_chan_level(slice_num, channel_num, 128);
    }
}

void audio_play_swish(void) {
    uint32_t flags = save_and_disable_interrupts();
    sample_index = 0;
    playing = true;
    restore_interrupts(flags);
}

bool audio_is_playing(void) { return playing; }