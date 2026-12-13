#include "audio_capture.h"

#include <string.h>

#include "audio_dsp.h"
#include "driver/gpio.h"
#include "driver/i2s_common.h"
#include "driver/i2s_std.h"
#include "esp_log.h"
#include "freertos/projdefs.h"
#include "keyword_config.h"

static const char *TAG = "audio_capture";

static i2s_chan_handle_t s_rx_handle;
static uint8_t s_stage_buffer[AUDIO_DSP_BLOCK_SAMPLES * sizeof(int32_t)];
static int32_t s_i2s_read_buffer[AUDIO_DSP_BLOCK_SAMPLES];
static size_t s_staged_bytes;
static bool s_initialized;

bool audio_capture_init(void)
{
    if (s_initialized) {
        return true;
    }

    gpio_config_t lr_config = {
        .pin_bit_mask = 1ULL << KEYWORD_MIC_LR_GPIO,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&lr_config));
    ESP_ERROR_CHECK(gpio_set_level(KEYWORD_MIC_LR_GPIO, 0));

    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan_cfg.dma_desc_num = KEYWORD_I2S_DMA_DESC_NUM;
    chan_cfg.dma_frame_num = AUDIO_DSP_BLOCK_SAMPLES;

    ESP_ERROR_CHECK(i2s_new_channel(&chan_cfg, NULL, &s_rx_handle));

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(KEYWORD_SAMPLE_RATE_HZ),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = KEYWORD_I2S_BCLK_GPIO,
            .ws = KEYWORD_I2S_WS_GPIO,
            .dout = I2S_GPIO_UNUSED,
            .din = KEYWORD_I2S_SD_GPIO,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };
    std_cfg.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;

    ESP_ERROR_CHECK(i2s_channel_init_std_mode(s_rx_handle, &std_cfg));
    ESP_ERROR_CHECK(i2s_channel_enable(s_rx_handle));

    s_staged_bytes = 0;
    s_initialized = true;
    ESP_LOGI(TAG, "I2S RX ready at %d Hz", KEYWORD_SAMPLE_RATE_HZ);
    return true;
}

void audio_capture_deinit(void)
{
    if (!s_initialized) {
        return;
    }
    i2s_channel_disable(s_rx_handle);
    i2s_del_channel(s_rx_handle);
    s_rx_handle = NULL;
    s_staged_bytes = 0;
    s_initialized = false;
}

bool audio_capture_read_block(int16_t *pcm_block, size_t samples, TickType_t timeout_ticks)
{
    if (!s_initialized || pcm_block == NULL || samples != AUDIO_DSP_BLOCK_SAMPLES) {
        return false;
    }

    const size_t target_bytes = AUDIO_DSP_BLOCK_SAMPLES * sizeof(int32_t);
    const uint32_t timeout_ms = timeout_ticks == portMAX_DELAY ? UINT32_MAX : (uint32_t)pdTICKS_TO_MS(timeout_ticks);

    while (s_staged_bytes < target_bytes) {
        size_t bytes_read = 0;
        esp_err_t err = i2s_channel_read(s_rx_handle,
                                         s_stage_buffer + s_staged_bytes,
                                         target_bytes - s_staged_bytes,
                                         &bytes_read,
                                         timeout_ms);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "I2S read failed: 0x%x", err);
            s_staged_bytes = 0;
            return false;
        }
        if (bytes_read == 0) {
            return false;
        }
        s_staged_bytes += bytes_read;
    }

    memcpy(s_i2s_read_buffer, s_stage_buffer, target_bytes);
    s_staged_bytes = 0;

    for (size_t index = 0; index < AUDIO_DSP_BLOCK_SAMPLES; ++index) {
        int32_t sample = s_i2s_read_buffer[index] >> 14;
        if (sample > 32767) {
            sample = 32767;
        } else if (sample < -32768) {
            sample = -32768;
        }
        pcm_block[index] = (int16_t)sample;
    }

    return true;
}