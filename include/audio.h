
#ifndef WRISTSHOT_AUDIO_H
#define WRISTSHOT_AUDIO_H

#include <stdbool.h>
#include <stdint.h>

void audio_init(void);
void audio_test_start(uint32_t now_ms);
void audio_update(uint32_t now_ms);

#endif
