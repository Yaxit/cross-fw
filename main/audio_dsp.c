#include "audio_dsp.h"

#include <math.h>
#include <string.h>

#include "esp_dsp.h"
#include "esp_log.h"

static const char *TAG = "audio_dsp";
static const float kPi = 3.14159265358979323846f;
static const float kInputScale = 1.0f / 32768.0f;
static const float kAgcTargetRms = 0.12f;
static const float kAgcNoiseFloorRms = 0.015f;
static const float kAgcMinGain = 0.25f;
static const float kAgcMaxGain = 8.0f;
static const float kAgcAttack = 0.35f;
static const float kAgcRelease = 0.08f;

static bool s_initialized = false;
static float s_agc_gain = 1.0f;

static float s_window[AUDIO_DSP_BLOCK_SAMPLES];
static float s_input_history[AUDIO_DSP_HOP_SAMPLES];

static float s_frame0[AUDIO_DSP_BLOCK_SAMPLES];
static float s_frame1[AUDIO_DSP_BLOCK_SAMPLES];

static float __attribute__((aligned(16))) s_fft_table[AUDIO_DSP_BLOCK_SAMPLES];
static float __attribute__((aligned(16))) s_fft_buf[2 * AUDIO_DSP_BLOCK_SAMPLES];

static void run_fft(float *complex_buffer)
{
    dsps_fft2r_fc32(complex_buffer, AUDIO_DSP_BLOCK_SAMPLES);
    dsps_bit_rev_fc32(complex_buffer, AUDIO_DSP_BLOCK_SAMPLES);
}

static float clamp_float(float value, float lo, float hi)
{
    if (value < lo) {
        return lo;
    }
    if (value > hi) {
        return hi;
    }
    return value;
}

static void apply_agc(float *frame)
{
    float sum_squares = 0.0f;
    float peak = 0.0f;

    for (int i = 0; i < AUDIO_DSP_BLOCK_SAMPLES; ++i) {
        const float sample = frame[i];
        const float magnitude = fabsf(sample);
        sum_squares += sample * sample;
        if (magnitude > peak) {
            peak = magnitude;
        }
    }

    const float rms = sqrtf(sum_squares / (float)AUDIO_DSP_BLOCK_SAMPLES);
    float desired_gain = 1.0f;
    if (rms >= kAgcNoiseFloorRms && peak > 1e-6f) {
        desired_gain = kAgcTargetRms / rms;
        desired_gain = fminf(desired_gain, 0.98f / peak);
    }

    desired_gain = clamp_float(desired_gain, kAgcMinGain, kAgcMaxGain);
    const float smoothing = desired_gain < s_agc_gain ? kAgcAttack : kAgcRelease;
    s_agc_gain += smoothing * (desired_gain - s_agc_gain);

    for (int i = 0; i < AUDIO_DSP_BLOCK_SAMPLES; ++i) {
        frame[i] *= s_agc_gain;
    }
}

static void analyze_frame(const float *input, audio_dsp_analysis_frame_t *analysis)
{
    for (int i = 0; i < AUDIO_DSP_BLOCK_SAMPLES; ++i) {
        s_fft_buf[2 * i] = input[i] * s_window[i];
        s_fft_buf[2 * i + 1] = 0.0f;
    }

    run_fft(s_fft_buf);

    for (int bin = 0; bin < AUDIO_DSP_FFT_BINS; ++bin) {
        const int idx = 2 * bin;
        const float real = s_fft_buf[idx];
        const float imag = s_fft_buf[idx + 1];
        analysis->power_spectrum[bin] = real * real + imag * imag;
    }
}

bool audio_dsp_init(void)
{
    if (s_initialized) {
        return true;
    }

    esp_err_t fft_err = dsps_fft2r_init_fc32(s_fft_table, AUDIO_DSP_BLOCK_SAMPLES);
    if (fft_err != ESP_OK && fft_err != ESP_ERR_DSP_REINITIALIZED) {
        ESP_LOGE(TAG, "fft init failed: 0x%x", fft_err);
        return false;
    }

    for (int i = 0; i < AUDIO_DSP_BLOCK_SAMPLES; ++i) {
        s_window[i] = 0.5f * (1.0f - cosf((2.0f * kPi * (float)i) /
                                          (float)AUDIO_DSP_BLOCK_SAMPLES));
    }

    audio_dsp_reset();
    s_initialized = true;
    ESP_LOGI(TAG, "initialized");
    return true;
}

void audio_dsp_reset(void)
{
    memset(s_input_history, 0, sizeof(s_input_history));
    s_agc_gain = 1.0f;
}

bool audio_dsp_analyze_frame_f32(const float *input,
                                 size_t samples,
                                 audio_dsp_analysis_frame_t *analysis)
{
    if (!s_initialized || input == NULL || analysis == NULL || samples != AUDIO_DSP_BLOCK_SAMPLES) {
        return false;
    }

    analyze_frame(input, analysis);
    return true;
}

bool audio_dsp_analyze_block(const int16_t *input,
                             size_t samples,
                             audio_dsp_analysis_block_t *analysis)
{
    if (!s_initialized || input == NULL || analysis == NULL || samples != AUDIO_DSP_BLOCK_SAMPLES) {
        return false;
    }

    for (int i = 0; i < AUDIO_DSP_HOP_SAMPLES; ++i) {
        const float in0 = (float)input[i] * kInputScale;
        const float in1 = (float)input[i + AUDIO_DSP_HOP_SAMPLES] * kInputScale;

        s_frame0[i] = s_input_history[i];
        s_frame0[i + AUDIO_DSP_HOP_SAMPLES] = in0;
        s_frame1[i] = in0;
        s_frame1[i + AUDIO_DSP_HOP_SAMPLES] = in1;
    }

    apply_agc(s_frame0);
    apply_agc(s_frame1);

    analyze_frame(s_frame0, &analysis->frames[0]);
    analyze_frame(s_frame1, &analysis->frames[1]);

    for (int i = 0; i < AUDIO_DSP_HOP_SAMPLES; ++i) {
        s_input_history[i] = (float)input[i + AUDIO_DSP_HOP_SAMPLES] * kInputScale;
    }

    return true;
}