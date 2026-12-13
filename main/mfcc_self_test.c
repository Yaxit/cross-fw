#include "mfcc_self_test.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "audio_dsp.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "keyword_config.h"
#include "mfcc_extractor.h"
#include "test/s0_dct_mat.h"
#include "test/s1_raw.h"
#include "test/s2_raw_norm.h"
#include "test/s3_mel_specgram.h"
#include "test/s4_mfcc.h"

static const char *TAG = "mfcc_test";

enum {
    TEST_WAVEFORM_SAMPLES = KEYWORD_SAMPLE_RATE_HZ * 2,
    TEST_FRAME_COUNT = KEYWORD_MODEL_FRAMES,
};

static const float kNormalizedTargetRms = 0.1f;
static const float kNormTolerance = 1e-4f;
static const float kDctTolerance = 1e-5f;
static const float kMelTolerance = 1e-3f;
static const float kMfccTolerance = 1e-3f;

typedef struct {
    const char *label;
    float max_abs;
    double sum_abs;
    size_t count;
    size_t first_index;
    float first_actual;
    float first_expected;
    bool first_recorded;
} compare_stats_t;

static float s_normalized_waveform[TEST_WAVEFORM_SAMPLES];
static mfcc_extractor_t s_extractor;
static audio_dsp_analysis_frame_t s_analysis_frame;
static float s_mfcc_frame[KEYWORD_MFCC_COEFFS];

static float fixture_float_at(const uint8_t *bytes, size_t float_index)
{
    float value = 0.0f;
    memcpy(&value, &bytes[float_index * sizeof(float)], sizeof(value));
    return value;
}

static float expected_dct_value(size_t coeff, size_t mel)
{
    return fixture_float_at(dct_mat, mel * KEYWORD_MFCC_COEFFS + coeff);
}

static float expected_mel_value(size_t mel, size_t frame)
{
    return fixture_float_at(mel_specgram, mel * TEST_FRAME_COUNT + frame);
}

static float expected_mfcc_value(size_t coeff, size_t frame)
{
    return fixture_float_at(mfcc, coeff * TEST_FRAME_COUNT + frame);
}

static void reset_stats(compare_stats_t *stats, const char *label)
{
    memset(stats, 0, sizeof(*stats));
    stats->label = label;
}

static void update_stats(compare_stats_t *stats, float actual, float expected, size_t index)
{
    const float abs_diff = fabsf(actual - expected);
    stats->count += 1U;
    stats->sum_abs += (double)abs_diff;
    if (abs_diff > stats->max_abs) {
        stats->max_abs = abs_diff;
    }
    if (!stats->first_recorded && abs_diff > 0.0f) {
        stats->first_recorded = true;
        stats->first_index = index;
        stats->first_actual = actual;
        stats->first_expected = expected;
    }
}

static void log_stats_1d(const compare_stats_t *stats)
{
    const double mean_abs = stats->count == 0U ? 0.0 : stats->sum_abs / (double)stats->count;
    if (stats->first_recorded) {
        ESP_LOGI(TAG,
                 "%s: max_abs=%.8f mean_abs=%.8f first_index=%u actual=%.8f expected=%.8f",
                 stats->label,
                 (double)stats->max_abs,
                 mean_abs,
                 (unsigned)stats->first_index,
                 (double)stats->first_actual,
                 (double)stats->first_expected);
        return;
    }

    ESP_LOGI(TAG,
             "%s: max_abs=%.8f mean_abs=%.8f all_exact",
             stats->label,
             (double)stats->max_abs,
             mean_abs);
}

static void log_stats_2d(const compare_stats_t *stats,
                         size_t columns,
                         const char *row_label,
                         const char *column_label)
{
    const double mean_abs = stats->count == 0U ? 0.0 : stats->sum_abs / (double)stats->count;
    if (stats->first_recorded) {
        const unsigned row = (unsigned)(stats->first_index / columns);
        const unsigned column = (unsigned)(stats->first_index % columns);
        ESP_LOGI(TAG,
                 "%s: max_abs=%.8f mean_abs=%.8f first_%s=%u first_%s=%u actual=%.8f expected=%.8f",
                 stats->label,
                 (double)stats->max_abs,
                 mean_abs,
                 row_label,
                 row,
                 column_label,
                 column,
                 (double)stats->first_actual,
                 (double)stats->first_expected);
        return;
    }

    ESP_LOGI(TAG,
             "%s: max_abs=%.8f mean_abs=%.8f all_exact",
             stats->label,
             (double)stats->max_abs,
             mean_abs);
}

static bool stats_within_tolerance(const compare_stats_t *stats, float tolerance)
{
    return stats->max_abs <= tolerance;
}

static bool normalize_fixture_waveform(compare_stats_t *norm_stats)
{
    float sum_squares = 0.0f;

    for (size_t index = 0; index < TEST_WAVEFORM_SAMPLES; ++index) {
        const float sample = fixture_float_at(raw, index);
        sum_squares += sample * sample;
        s_normalized_waveform[index] = sample;
    }

    const float rms = sqrtf(sum_squares / (float)TEST_WAVEFORM_SAMPLES);
    if (rms <= 0.0f) {
        ESP_LOGE(TAG, "fixture RMS was zero");
        return false;
    }

    const float scale = kNormalizedTargetRms / rms;
    for (size_t index = 0; index < TEST_WAVEFORM_SAMPLES; ++index) {
        s_normalized_waveform[index] *= scale;
        update_stats(norm_stats,
                     s_normalized_waveform[index],
                     fixture_float_at(normalized_raw, index),
                     index);
    }

    return true;
}

bool mfcc_self_test_run(void)
{
    compare_stats_t dct_stats;
    compare_stats_t norm_stats;
    compare_stats_t mel_stats;
    compare_stats_t mfcc_stats;
    mfcc_extractor_config_t config;

    reset_stats(&dct_stats, "dct");
    reset_stats(&norm_stats, "normalized_raw");
    reset_stats(&mel_stats, "log_mel");
    reset_stats(&mfcc_stats, "mfcc");
    memset(&s_extractor, 0, sizeof(s_extractor));
    memset(&s_analysis_frame, 0, sizeof(s_analysis_frame));
    memset(s_mfcc_frame, 0, sizeof(s_mfcc_frame));

    ESP_LOGI(TAG, "starting MFCC self-test");

    if (!audio_dsp_init()) {
        ESP_LOGE(TAG, "audio_dsp_init failed");
        return false;
    }

    config = mfcc_extractor_default_config();
    if (!mfcc_extractor_init(&s_extractor, &config)) {
        ESP_LOGE(TAG, "mfcc_extractor_init failed");
        return false;
    }

    for (size_t coeff = 0; coeff < KEYWORD_MFCC_COEFFS; ++coeff) {
        for (size_t mel = 0; mel < KEYWORD_MEL_BINS; ++mel) {
            const size_t index = coeff * KEYWORD_MEL_BINS + mel;
            update_stats(&dct_stats,
                         s_extractor.dct_matrix[index],
                         expected_dct_value(coeff, mel),
                         index);
        }
    }

    if (!normalize_fixture_waveform(&norm_stats)) {
        return false;
    }

    for (size_t frame = 0; frame < TEST_FRAME_COUNT; ++frame) {
        const float *frame_ptr = &s_normalized_waveform[frame * KEYWORD_FRAME_HOP_SAMPLES];

        if ((frame % 8U) == 0U) {
            vTaskDelay(pdMS_TO_TICKS(1));
        }

        if (!audio_dsp_analyze_frame_f32(frame_ptr, KEYWORD_FRAME_FFT_SIZE, &s_analysis_frame)) {
            ESP_LOGE(TAG, "audio_dsp_analyze_frame_f32 failed at frame %u", (unsigned)frame);
            return false;
        }

        if (!mfcc_extractor_process_frame(&s_extractor,
                                          &s_analysis_frame,
                                          s_mfcc_frame,
                                          KEYWORD_MFCC_COEFFS)) {
            ESP_LOGE(TAG, "mfcc_extractor_process_frame failed at frame %u", (unsigned)frame);
            return false;
        }

        for (size_t mel = 0; mel < KEYWORD_MEL_BINS; ++mel) {
            const size_t index = mel * TEST_FRAME_COUNT + frame;
            update_stats(&mel_stats,
                         s_extractor.log_mel_energies[mel],
                         expected_mel_value(mel, frame),
                         index);
        }

        for (size_t coeff = 0; coeff < KEYWORD_MFCC_COEFFS; ++coeff) {
            const size_t index = coeff * TEST_FRAME_COUNT + frame;
            update_stats(&mfcc_stats,
                         s_mfcc_frame[coeff],
                         expected_mfcc_value(coeff, frame),
                         index);
        }
    }

    log_stats_2d(&dct_stats, KEYWORD_MEL_BINS, "coeff", "mel");
    log_stats_1d(&norm_stats);
    log_stats_2d(&mel_stats, TEST_FRAME_COUNT, "mel", "frame");
    log_stats_2d(&mfcc_stats, TEST_FRAME_COUNT, "coeff", "frame");

    const bool passed = stats_within_tolerance(&dct_stats, kDctTolerance) &&
                        stats_within_tolerance(&norm_stats, kNormTolerance) &&
                        stats_within_tolerance(&mel_stats, kMelTolerance) &&
                        stats_within_tolerance(&mfcc_stats, kMfccTolerance);

    ESP_LOGI(TAG,
             "self-test result: %s (tol dct=%.1e norm=%.1e mel=%.1e mfcc=%.1e)",
             passed ? "PASS" : "FAIL",
             (double)kDctTolerance,
             (double)kNormTolerance,
             (double)kMelTolerance,
             (double)kMfccTolerance);

    return passed;
}