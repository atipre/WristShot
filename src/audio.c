#include "audio.h"
#include "pins.h"
#include "feedback_samples.h"
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/pwm.h"
#include "hardware/sync.h"
#include "pico/stdlib.h"

#define OVERSAMPLE          8u
#define OUTPUT_RATE_HZ      (FEEDBACK_SAMPLE_RATE_HZ * OVERSAMPLE)
#define PWM_MIDPOINT        16u
#define RAMP_STEPS          (OUTPUT_RATE_HZ * 32u / 1000u)
#define WAVE_STEPS          (RAMP_STEPS * 2u + FEEDBACK_SAMPLE_COUNT * OVERSAMPLE)

static uint slice_num, channel_num;
static int dma_channel = -1, pacing_timer = -1;
static uint16_t timer_numerator, timer_denominator;
static uint32_t waveform[WAVE_STEPS], stop_wave[RAMP_STEPS];
static bool playing, stopping;

static void quiet_output(void) {
    pwm_set_chan_level(slice_num, channel_num, 0);
    gpio_put(PIN_SPEAKER_PWM, false);
    gpio_set_dir(PIN_SPEAKER_PWM, GPIO_OUT);
    gpio_set_function(PIN_SPEAKER_PWM, GPIO_FUNC_SIO);
    pwm_set_enabled(slice_num, false);
    if (pacing_timer >= 0) dma_timer_set_fraction((uint)pacing_timer, 0, 1);
}

// Q3 duty values preserve the /8 volume reduction without rounding away PCM.
// Error diffusion across eight updates gives each source sample its exact mean.
static uint32_t pwm_word(unsigned duty_q3, unsigned *error) {
    unsigned level = duty_q3 / OVERSAMPLE;
    *error += duty_q3 % OVERSAMPLE;
    if (*error >= OVERSAMPLE) { ++level; *error -= OVERSAMPLE; }
    return (uint32_t)level << (16u * channel_num);
}

static void prepare_waveform(void) {
    unsigned out = 0, error = 0;
    for (unsigned i = 0; i < RAMP_STEPS; ++i)
        waveform[out++] = pwm_word(PWM_MIDPOINT * OVERSAMPLE * (i+1) / RAMP_STEPS, &error);
    for (unsigned i = 0; i < FEEDBACK_SAMPLE_COUNT; ++i) {
        int delta = (int)feedback_samples[i] - 128;
        unsigned target = (unsigned)((int)(PWM_MIDPOINT * OVERSAMPLE) + delta);
        for (unsigned j = 0; j < OVERSAMPLE; ++j) waveform[out++] = pwm_word(target, &error);
    }
    for (unsigned i = 0; i < RAMP_STEPS; ++i)
        waveform[out++] = pwm_word(PWM_MIDPOINT * OVERSAMPLE * (RAMP_STEPS-1-i) / RAMP_STEPS, &error);
}

static uint32_t gcd(uint32_t a, uint32_t b) {
    while (b) { uint32_t r = a % b; a = b; b = r; }
    return a;
}

static void start_dma(const uint32_t *data, unsigned count) {
    dma_channel_config cfg = dma_channel_get_default_config((uint)dma_channel);
    channel_config_set_transfer_data_size(&cfg, DMA_SIZE_32);
    channel_config_set_read_increment(&cfg, true);
    channel_config_set_write_increment(&cfg, false);
    channel_config_set_dreq(&cfg, dma_get_timer_dreq((uint)pacing_timer));
    // Only this slice is owned by audio. Its A output (GP30) is not muxed to
    // PWM: SD keeps driving that pin through SIO, independent of the CC register.
    __dmb();
    dma_channel_configure((uint)dma_channel, &cfg, &pwm_hw->slice[slice_num].cc, data, count, false);
    dma_timer_set_fraction((uint)pacing_timer, timer_numerator, timer_denominator);
    dma_start_channel_mask(1u << dma_channel);
}

void audio_init(void) {
    if (dma_channel >= 0) {
        dma_channel_abort((uint)dma_channel);
        dma_channel_unclaim((uint)dma_channel);
        dma_channel = -1;
    }
    if (pacing_timer >= 0) {
        dma_timer_set_fraction((uint)pacing_timer, 0, 1);
        dma_timer_unclaim((uint)pacing_timer);
        pacing_timer = -1;
    }
    slice_num = pwm_gpio_to_slice_num(PIN_SPEAKER_PWM);
    channel_num = pwm_gpio_to_channel(PIN_SPEAKER_PWM);
    pwm_config cfg = pwm_get_default_config();
    pwm_config_set_wrap(&cfg, 255);
    pwm_init(slice_num, &cfg, false);
    playing = stopping = false;
    quiet_output();
    uint32_t clock = clock_get_hz(clk_sys), divisor = gcd(clock, OUTPUT_RATE_HZ);
    uint32_t numerator = OUTPUT_RATE_HZ / divisor, denominator = clock / divisor;
    if (!clock || !numerator || numerator > UINT16_MAX || !denominator || denominator > UINT16_MAX) return;
    timer_numerator = (uint16_t)numerator;
    timer_denominator = (uint16_t)denominator;
    dma_channel = dma_claim_unused_channel(false);
    if (dma_channel < 0) return;
    pacing_timer = dma_claim_unused_timer(false);
    if (pacing_timer < 0) {
        dma_channel_unclaim((uint)dma_channel);
        dma_channel = -1;
        return;
    }
    dma_timer_set_fraction((uint)pacing_timer, 0, 1);
    prepare_waveform();
}

bool audio_play_feedback(void) {
    audio_update();
    if (playing || dma_channel < 0 || pacing_timer < 0) return false;
    pwm_set_chan_level(slice_num, channel_num, 0);
    pwm_set_counter(slice_num, 0);
    gpio_set_function(PIN_SPEAKER_PWM, GPIO_FUNC_PWM);
    pwm_set_enabled(slice_num, true);
    playing = true;
    stopping = false;
    start_dma(waveform, WAVE_STEPS);
    return true;
}

void audio_update(void) {
    if (playing && !dma_channel_is_busy((uint)dma_channel)) {
        quiet_output();
        playing = stopping = false;
    }
}

void audio_stop(void) {
    audio_update();
    if (!playing || stopping) return;
    dma_timer_set_fraction((uint)pacing_timer, 0, 1);
    dma_channel_abort((uint)dma_channel);
    unsigned level = (pwm_hw->slice[slice_num].cc >> (16u * channel_num)) & 0xFFFFu;
    unsigned error = 0;
    for (unsigned i = 0; i < RAMP_STEPS; ++i)
        stop_wave[i] = pwm_word(level * OVERSAMPLE * (RAMP_STEPS-1-i) / RAMP_STEPS, &error);
    stopping = true;
    start_dma(stop_wave, RAMP_STEPS);
}
