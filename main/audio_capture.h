#ifndef AUDIO_CAPTURE_H
#define AUDIO_CAPTURE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"

#ifdef __cplusplus
extern "C" {
#endif

bool audio_capture_init(void);
void audio_capture_deinit(void);
bool audio_capture_read_block(int16_t *pcm_block, size_t samples, TickType_t timeout_ticks);

#ifdef __cplusplus
}
#endif

#endif