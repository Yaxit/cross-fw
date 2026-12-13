#ifndef MFCC_EXTRACTOR_H
#define MFCC_EXTRACTOR_H

#include <stdbool.h>

#include "audio_dsp.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int sample_rate_hz;
    int n_fft;
    int hop_length;
    int n_mels;
    int n_mfcc;
    float f_min_hz;
    float f_max_hz;
    float log_epsilon;
} mfcc_extractor_config_t;

typedef struct {
    mfcc_extractor_config_t config;
    float effective_f_max_hz;
    bool initialized;
    float mel_filterbank[KEYWORD_MEL_BINS * AUDIO_DSP_FFT_BINS];
    float dct_matrix[KEYWORD_MFCC_COEFFS * KEYWORD_MEL_BINS];
    float mel_energies[KEYWORD_MEL_BINS];
    float log_mel_energies[KEYWORD_MEL_BINS];
} mfcc_extractor_t;

mfcc_extractor_config_t mfcc_extractor_default_config(void);
bool mfcc_extractor_init(mfcc_extractor_t *extractor, const mfcc_extractor_config_t *config);
void mfcc_extractor_reset(mfcc_extractor_t *extractor);
bool mfcc_extractor_process_frame(mfcc_extractor_t *extractor,
                                  const audio_dsp_analysis_frame_t *analysis,
                                  float *mfcc_out,
                                  int mfcc_out_len);

#ifdef __cplusplus
}
#endif

#endif