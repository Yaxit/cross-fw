#include "led_display.h"

#include <FastLED.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static const char *TAG = "led_display";

namespace {

CRGB *s_leds = nullptr;
QueueHandle_t s_queue = nullptr;
led_frame_t s_frame; // scratch copy owned by the LED task

void render(const led_frame_t &frame)
{
    for (uint16_t i = 0; i < CONFIG_LED_DISPLAY_COUNT; i++) {
        const led_rgb_t &p = frame.px[i];
        s_leds[i] = CRGB(p.r, p.g, p.b);
    }
    FastLED.setBrightness(frame.brightness);
    FastLED.show();
}

void led_task(void *)
{
#if CONFIG_LED_DISPLAY_LOG_LEVEL >= 4
    uint32_t rendered = 0;
    TickType_t last_log = xTaskGetTickCount();
#endif
    for (;;) {
        if (xQueueReceive(s_queue, &s_frame, portMAX_DELAY) == pdTRUE) {
            render(s_frame);
#if CONFIG_LED_DISPLAY_LOG_LEVEL >= 4
            ++rendered;
            const TickType_t now = xTaskGetTickCount();
            if (now - last_log >= pdMS_TO_TICKS(5000)) {
                ESP_LOGD(TAG, "frames rendered: %lu", static_cast<unsigned long>(rendered));
                last_log = now;
            }
#endif
        }
    }
}

} // namespace

esp_err_t led_display_init()
{
    s_leds = static_cast<CRGB *>(malloc(CONFIG_LED_DISPLAY_COUNT * sizeof(CRGB)));
    if (!s_leds) {
        ESP_LOGE(TAG, "Failed to allocate LED buffer");
        return ESP_ERR_NO_MEM;
    }

    s_queue = xQueueCreate(1, sizeof(led_frame_t));
    if (!s_queue) {
        ESP_LOGE(TAG, "Failed to create frame queue");
        free(s_leds);
        s_leds = nullptr;
        return ESP_ERR_NO_MEM;
    }

    // Configure the LED strip using FastLED 3.10.8 API
    // Use clockless SPI driver for best timing stability
    // Strip is SK6812 RGBW (cheap AliExpress neutral-white variant)
    fl::ChannelConfigOf<fl::ClocklessChipset> cfg(
        fl::makeClockless<fl::TIMING_SK6812>(CONFIG_LED_DISPLAY_GPIO),
        fl::span<CRGB>(s_leds, CONFIG_LED_DISPLAY_COUNT),
        GRB);

    // RGBW: the white channel is derived from the incoming RGB triple (min(r,g,b)
    // is extracted into W and subtracted from RGB) rather than carried explicitly,
    // so led_rgb_t / render() above don't need a 4th byte.
    cfg.options.mWhiteCfg = fl::Rgbw();

    // Create the SPI channel (better timing than default)
    fl::ChannelPtr channel = fl::TypedChannel<fl::Bus::SPI, fl::ClocklessChipset>::create(cfg);
    FastLED.add(channel);

    FastLED.setBrightness(CONFIG_LED_INITIAL_BRIGHTNESS);
    FastLED.show();

    ESP_LOGI(TAG, "LED display initialized: %d LEDs on GPIO %d", 
             CONFIG_LED_DISPLAY_COUNT, CONFIG_LED_DISPLAY_GPIO);

    return ESP_OK;
}

esp_err_t led_display_start()
{
    if (!s_queue || !s_leds) {
        return ESP_ERR_INVALID_STATE;
    }

    BaseType_t result = xTaskCreate(
        led_task,
        "led_display",
        CONFIG_LED_TASK_STACK_SIZE,
        nullptr,
        CONFIG_LED_TASK_PRIORITY,
        nullptr);

    if (result != pdPASS) {
        ESP_LOGE(TAG, "Failed to create LED task");
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "LED display task started");
    return ESP_OK;
}

void led_display_submit(const led_frame_t &frame)
{
    if (s_queue) {
        xQueueOverwrite(s_queue, &frame);
    }
}

uint16_t led_display_get_count()
{
    return CONFIG_LED_DISPLAY_COUNT;
}
