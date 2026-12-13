#include "mfcc_extractor.h"

#include <math.h>
#include <string.h>

#include "esp_dsp.h"
#include "esp_log.h"

static const char *TAG = "mfcc";

static float hz_to_mel(float hz)
{
    return 2595.0f * log10f(1.0f + (hz / 700.0f));
}

static float mel_to_hz(float mel)
{
    return 700.0f * (powf(10.0f, mel / 2595.0f) - 1.0f);
}

static void build_mel_filterbank(mfcc_extractor_t *extractor)
{
    const int fft_bins = extractor->config.n_fft / 2 + 1;
    const int n_mels = extractor->config.n_mels;
    const float mel_min = hz_to_mel(extractor->config.f_min_hz);
    const float mel_max = hz_to_mel(extractor->effective_f_max_hz);
    const float mel_step = (mel_max - mel_min) / (float)(n_mels + 1);
    float mel_points[KEYWORD_MEL_BINS + 2] = {0};
    float hz_points[KEYWORD_MEL_BINS + 2] = {0};

    memset(extractor->mel_filterbank, 0, sizeof(extractor->mel_filterbank));

    for (int index = 0; index < n_mels + 2; ++index) {
        mel_points[index] = mel_min + mel_step * (float)index;
        hz_points[index] = mel_to_hz(mel_points[index]);
    }

    for (int mel = 0; mel < n_mels; ++mel) {
        const float left_hz = hz_points[mel];
        const float center_hz = hz_points[mel + 1];
        const float right_hz = hz_points[mel + 2];

        for (int bin = 0; bin < fft_bins; ++bin) {
            const float bin_hz = ((float)bin * (float)extractor->config.sample_rate_hz) /
                                 (float)extractor->config.n_fft;
            float weight = 0.0f;

            if (bin_hz >= left_hz && bin_hz <= center_hz && center_hz > left_hz) {
                weight = (bin_hz - left_hz) / (center_hz - left_hz);
            } else if (bin_hz > center_hz && bin_hz <= right_hz && right_hz > center_hz) {
                weight = (right_hz - bin_hz) / (right_hz - center_hz);
            }

            extractor->mel_filterbank[mel * AUDIO_DSP_FFT_BINS + bin] = weight;
        }
    }
}

static void build_dct_matrix(mfcc_extractor_t *extractor)
{
    const int n_mfcc = extractor->config.n_mfcc;
    const int n_mels = extractor->config.n_mels;
    const float scale = sqrtf(2.0f / (float)n_mels);

    memset(extractor->dct_matrix, 0, sizeof(extractor->dct_matrix));

    for (int coeff = 0; coeff < n_mfcc; ++coeff) {
        const float row_scale = (coeff == 0) ? sqrtf(1.0f / (float)n_mels) : scale;
        for (int mel = 0; mel < n_mels; ++mel) {
            extractor->dct_matrix[coeff * KEYWORD_MEL_BINS + mel] =
                row_scale * cosf((float)M_PI * ((float)mel + 0.5f) * (float)coeff / (float)n_mels);
        }
    }
}

mfcc_extractor_config_t mfcc_extractor_default_config(void)
{
    mfcc_extractor_config_t config = {
        .sample_rate_hz = KEYWORD_SAMPLE_RATE_HZ,
        .n_fft = KEYWORD_FRAME_FFT_SIZE,
        .hop_length = KEYWORD_FRAME_HOP_SAMPLES,
        .n_mels = KEYWORD_MEL_BINS,
        .n_mfcc = KEYWORD_MFCC_COEFFS,
        .f_min_hz = KEYWORD_MFCC_FMIN_HZ,
        .f_max_hz = KEYWORD_MFCC_FMAX_HZ,
        .log_epsilon = 1e-6f,
    };
    return config;
}

bool mfcc_extractor_init(mfcc_extractor_t *extractor, const mfcc_extractor_config_t *config)
{
    if (extractor == NULL || config == NULL) {
        return false;
    }
    if (config->n_fft != KEYWORD_FRAME_FFT_SIZE ||
        config->hop_length != KEYWORD_FRAME_HOP_SAMPLES ||
        config->n_mels > KEYWORD_MEL_BINS ||
        config->n_mfcc > KEYWORD_MFCC_COEFFS) {
        return false;
    }

    memset(extractor, 0, sizeof(*extractor));
    extractor->config = *config;
    extractor->effective_f_max_hz = fminf(config->f_max_hz, 0.5f * (float)config->sample_rate_hz);
    if (extractor->effective_f_max_hz != config->f_max_hz) {
        ESP_LOGW(TAG, "clamped f_max %.1f -> %.1f Hz", (double)config->f_max_hz, (double)extractor->effective_f_max_hz);
    }

    build_mel_filterbank(extractor);
    build_dct_matrix(extractor);
    extractor->initialized = true;
    return true;
}

void mfcc_extractor_reset(mfcc_extractor_t *extractor)
{
    if (extractor == NULL) {
        return;
    }
    memset(extractor->mel_energies, 0, sizeof(extractor->mel_energies));
    memset(extractor->log_mel_energies, 0, sizeof(extractor->log_mel_energies));
}

bool mfcc_extractor_process_frame(mfcc_extractor_t *extractor,
                                  const audio_dsp_analysis_frame_t *analysis,
                                  float *mfcc_out,
                                  int mfcc_out_len)
{
    if (extractor == NULL || !extractor->initialized || analysis == NULL || mfcc_out == NULL) {
        return false;
    }
    if (mfcc_out_len < extractor->config.n_mfcc) {
        return false;
    }

    esp_err_t mel_err = dspm_mult_f32(extractor->mel_filterbank,
                                      analysis->power_spectrum,
                                      extractor->mel_energies,
                                      extractor->config.n_mels,
                                      AUDIO_DSP_FFT_BINS,
                                      1);
    if (mel_err != ESP_OK) {
        ESP_LOGE(TAG, "mel multiply failed: 0x%x", mel_err);
        return false;
    }

    esp_err_t add_err = dsps_addc_f32(extractor->mel_energies,
                                      extractor->log_mel_energies,
                                      extractor->config.n_mels,
                                      extractor->config.log_epsilon,
                                      1,
                                      1);
    if (add_err != ESP_OK) {
        ESP_LOGE(TAG, "epsilon add failed: 0x%x", add_err);
        return false;
    }

    for (int mel = 0; mel < extractor->config.n_mels; ++mel) {
        extractor->log_mel_energies[mel] = logf(extractor->log_mel_energies[mel]);
    }

    esp_err_t dct_err = dspm_mult_f32(extractor->dct_matrix,
                                      extractor->log_mel_energies,
                                      mfcc_out,
                                      extractor->config.n_mfcc,
                                      extractor->config.n_mels,
                                      1);
    if (dct_err != ESP_OK) {
        ESP_LOGE(TAG, "dct multiply failed: 0x%x", dct_err);
        return false;
    }

    return true;
}