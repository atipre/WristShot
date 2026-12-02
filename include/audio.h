#ifndef WRISTSHOT_AUDIO_H
#define WRISTSHOT_AUDIO_H

#include <stdbool.h>

void audio_init(void);
// Nonblocking, attenuated PWM/DMA playback. False if busy or resources unavailable.
bool audio_play_feedback(void);
// Service DMA completion from the main loop; no audio interrupt handler is used.
void audio_update(void);
// Fade to silence; DMA pacing and PWM stop when the fade completes.
void audio_stop(void);

#endif
