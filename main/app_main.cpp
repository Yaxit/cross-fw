#include <inttypes.h>

#include "audio_capture.h"
#include "audio_dsp.h"
#include "cross_fx.h"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "feature_fifo.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "keyword_config.h"
#include "led_display.h"
#include "mfcc_self_test.h"
#include "mfcc_extractor.h"
#include "model_inference.h"

static const char *TAG = "hotword";

static constexpr uint32_t kKeywordHistoryLengths[KEYWORD_MODEL_OUTPUTS] = {
    KEYWORD_DETECTION_HISTORY_SAMPLES_0,
    KEYWORD_DETECTION_HISTORY_SAMPLES_1,
    KEYWORD_DETECTION_HISTORY_SAMPLES_2,
    KEYWORD_DETECTION_HISTORY_SAMPLES_3,
};

static constexpr uint32_t keyword_score_history_capacity(void)
{
    uint32_t max_samples = kKeywordHistoryLengths[0];

    for (size_t index = 1; index < KEYWORD_MODEL_OUTPUTS; ++index) {
        if (kKeywordHistoryLengths[index] > max_samples) {
            max_samples = kKeywordHistoryLengths[index];
        }
    }

    return max_samples;
}

typedef struct {
    float scores[KEYWORD_MODEL_OUTPUTS][keyword_score_history_capacity()];
    uint32_t write_index;
    uint32_t sample_count[keyword_score_history_capacity() > 0 ? KEYWORD_MODEL_OUTPUTS : 1];
} keyword_score_history_t;

static audio_dsp_analysis_block_t s_analysis_block;
static mfcc_extractor_t s_mfcc_extractor;
static feature_fifo_t s_feature_fifo;
static keyword_score_history_t s_score_history;
static float s_mfcc_frame[KEYWORD_MFCC_COEFFS];
static int16_t s_pcm_block[AUDIO_DSP_BLOCK_SAMPLES];

static void keyword_score_history_reset(keyword_score_history_t *history)
{
    history->write_index = 0;

    for (size_t output = 0; output < KEYWORD_MODEL_OUTPUTS; ++output) {
        history->sample_count[output] = 0;

        for (size_t sample = 0; sample < keyword_score_history_capacity(); ++sample) {
            history->scores[output][sample] = 0.0f;
        }
    }
}

static void keyword_score_history_push(keyword_score_history_t *history,
                                       const float *scores,
                                       size_t score_count)
{
    for (size_t output = 0; output < score_count; ++output) {
        const uint32_t history_length = kKeywordHistoryLengths[output];

        if (history_length == 0U) {
            continue;
        }

        const uint32_t slot = history->write_index % history_length;
        history->scores[output][slot] = scores[output];
        if (history->sample_count[output] < history_length) {
            ++history->sample_count[output];
        }
    }

    history->write_index = (history->write_index + 1U) % keyword_score_history_capacity();
}

static uint32_t keyword_score_history_sample_count(const keyword_score_history_t *history)
{
    uint32_t max_samples = 0;

    for (size_t output = 0; output < KEYWORD_MODEL_OUTPUTS; ++output) {
        if (history->sample_count[output] > max_samples) {
            max_samples = history->sample_count[output];
        }
    }

    return max_samples;
}

static bool keyword_score_history_is_hit(const keyword_score_history_t *history,
                                         size_t output_index,
                                         float threshold)
{
    const uint32_t history_length = kKeywordHistoryLengths[output_index];

    if (history_length == 0U || history->sample_count[output_index] < history_length) {
        return false;
    }

    for (size_t sample = 0; sample < history_length; ++sample) {
        if (history->scores[output_index][sample] <= threshold) {
            return false;
        }
    }

    return true;
}

static void keyword_score_history_get_hits(const keyword_score_history_t *history,
                                           float threshold,
                                           bool *hits,
                                           size_t hit_count)
{
    for (size_t output = 0; output < hit_count; ++output) {
        hits[output] = keyword_score_history_is_hit(history, output, threshold);
    }
}

static bool keyword_hits_detected(const bool *hits)
{
    return (hits[0] && hits[1]) ||
           (hits[1] && hits[2]) ||
           (hits[0] && hits[3]);
}

extern "C" void app_main(void)
{
    const gpio_num_t status_led_gpio = static_cast<gpio_num_t>(KEYWORD_STATUS_LED_GPIO);
    const float detection_threshold = (float)KEYWORD_DETECTION_THRESHOLD_MILLI / 1000.0f;
    uint32_t block_counter = 0;
    bool fifo_ready_logged = false;
    bool hits[KEYWORD_MODEL_OUTPUTS] = {false};
    float scores[KEYWORD_MODEL_OUTPUTS] = {0.0f};
    bool was_detected = false; // tracks the rising edge, so one bestemmia reports once

    gpio_config_t led_config = {
        .pin_bit_mask = 1ULL << status_led_gpio,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&led_config));
    ESP_ERROR_CHECK(gpio_set_level(status_led_gpio, 0));

    if (led_display_init() != ESP_OK || led_display_start() != ESP_OK) {
        ESP_LOGE(TAG, "led_display init failed");
        return;
    }
    if (cross_fx_init() != ESP_OK || cross_fx_start() != ESP_OK) {
        ESP_LOGE(TAG, "cross_fx init failed");
        return;
    }

    ESP_LOGI(TAG, "hotword pipeline starting");
    ESP_LOGI(TAG,
             "heap free=%" PRIu32 " psram free=%" PRIu32,
             (uint32_t)esp_get_free_heap_size(),
             (uint32_t)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

#if KEYWORD_MFCC_SELF_TEST
    if (!mfcc_self_test_run()) {
        ESP_LOGE(TAG, "MFCC self-test failed");
    }

    while (true) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
#endif

    if (!audio_capture_init()) {
        ESP_LOGE(TAG, "audio_capture_init failed");
        return;
    }
    if (!audio_dsp_init()) {
        ESP_LOGE(TAG, "audio_dsp_init failed");
        return;
    }

    const mfcc_extractor_config_t mfcc_config = mfcc_extractor_default_config();
    if (!mfcc_extractor_init(&s_mfcc_extractor, &mfcc_config)) {
        ESP_LOGE(TAG, "mfcc_extractor_init failed");
        return;
    }
    feature_fifo_reset(&s_feature_fifo);

    if (!model_inference_init()) {
        ESP_LOGE(TAG, "model_inference_init failed");
        return;
    }

    keyword_score_history_reset(&s_score_history);

    while (true) {
        if (!audio_capture_read_block(s_pcm_block,
                                      AUDIO_DSP_BLOCK_SAMPLES,
                                      pdMS_TO_TICKS(KEYWORD_READ_TIMEOUT_MS))) {
            ESP_LOGW(TAG, "audio_capture_read_block timeout");
            continue;
        }

        ++block_counter;

        if (!audio_dsp_analyze_block(s_pcm_block, AUDIO_DSP_BLOCK_SAMPLES, &s_analysis_block)) {
            ESP_LOGW(TAG, "audio analysis failed");
            continue;
        }

        for (int frame = 0; frame < AUDIO_DSP_ANALYSIS_FRAMES_PER_BLOCK; ++frame) {
            if (!mfcc_extractor_process_frame(&s_mfcc_extractor,
                                              &s_analysis_block.frames[frame],
                                              s_mfcc_frame,
                                              KEYWORD_MFCC_COEFFS)) {
                ESP_LOGW(TAG, "mfcc extraction failed");
                continue;
            }
            feature_fifo_push(&s_feature_fifo, s_mfcc_frame, KEYWORD_MFCC_COEFFS);
        }

        if (!fifo_ready_logged && feature_fifo_is_full(&s_feature_fifo)) {
            fifo_ready_logged = true;
            ESP_LOGI(TAG,
                     "feature window ready: %u frames x %u coeffs",
                     (unsigned)KEYWORD_MODEL_FRAMES,
                     (unsigned)KEYWORD_MFCC_COEFFS);
        }

        if (feature_fifo_is_full(&s_feature_fifo) && (block_counter % 4U) == 0U) {
            if (!model_inference_run(&s_feature_fifo, scores, KEYWORD_MODEL_OUTPUTS)) {
                ESP_LOGW(TAG, "inference failed");
                continue;
            }

            keyword_score_history_push(&s_score_history, scores, KEYWORD_MODEL_OUTPUTS);
            keyword_score_history_get_hits(&s_score_history,
                                           detection_threshold,
                                           hits,
                                           KEYWORD_MODEL_OUTPUTS);

            float max_score = scores[0];
            const bool detected = keyword_hits_detected(hits);

            for (size_t index = 1; index < KEYWORD_MODEL_OUTPUTS; ++index) {
                if (scores[index] > max_score) {
                    max_score = scores[index];
                }
            }

            ESP_ERROR_CHECK(gpio_set_level(status_led_gpio, detected ? 1 : 0));

            if (detected && !was_detected) {
                cross_fx_report_detection();
            }
            was_detected = detected;

            ESP_LOGI(TAG,
                     "block=%" PRIu32
                     " probs=[%.4f, %.4f, %.4f, %.4f]"
                     " hits=[%d, %d, %d, %d]"
                     " max=%.4f threshold=%.4f detected=%d frames=%u hist=%u/%u",
                     block_counter,
                     (double)scores[0],
                     (double)scores[1],
                     (double)scores[2],
                     (double)scores[3],
                     hits[0],
                     hits[1],
                     hits[2],
                     hits[3],
                     (double)max_score,
                     (double)detection_threshold,
                     detected,
                     (unsigned)feature_fifo_frame_count(&s_feature_fifo),
                     (unsigned)keyword_score_history_sample_count(&s_score_history),
                     (unsigned)keyword_score_history_capacity());
                        
        } else if ((block_counter % 16U) == 0U) {
            ESP_LOGI(TAG,
                     "warming feature window: block=%" PRIu32 " frames=%u/%u",
                     block_counter,
                     (unsigned)feature_fifo_frame_count(&s_feature_fifo),
                     (unsigned)KEYWORD_MODEL_FRAMES);
        }

        taskYIELD();
    }
}