#ifndef AUDIO_DSP_H
#define AUDIO_DSP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "keyword_config.h"

#ifdef __cplusplus
extern "C" {
#endif

#define AUDIO_DSP_BLOCK_SAMPLES KEYWORD_FRAME_FFT_SIZE
#define AUDIO_DSP_HOP_SAMPLES KEYWORD_FRAME_HOP_SAMPLES
#define AUDIO_DSP_FFT_BINS (AUDIO_DSP_BLOCK_SAMPLES / 2 + 1)
#define AUDIO_DSP_ANALYSIS_FRAMES_PER_BLOCK 2

typedef struct {
    float power_spectrum[AUDIO_DSP_FFT_BINS];
} audio_dsp_analysis_frame_t;

typedef struct {
    audio_dsp_analysis_frame_t frames[AUDIO_DSP_ANALYSIS_FRAMES_PER_BLOCK];
} audio_dsp_analysis_block_t;

bool audio_dsp_init(void);
void audio_dsp_reset(void);
bool audio_dsp_analyze_frame_f32(const float *input,
                                 size_t samples,
                                 audio_dsp_analysis_frame_t *analysis);
bool audio_dsp_analyze_block(const int16_t *input,
                             size_t samples,
                             audio_dsp_analysis_block_t *analysis);

#ifdef __cplusplus
}
#endif

#endif