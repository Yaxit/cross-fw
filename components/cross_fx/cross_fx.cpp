#include "cross_fx.h"
#include "cross_fx_geometry.h"
#include "led_display.h"

#include <atomic>
#include <cmath>
#include <cstring>

#include <FastLED.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static const char *TAG = "cross_fx";

namespace {

using cross_fx::Arm;
using cross_fx::LedPos;

constexpr uint16_t kLedCount = cross_fx::kLedCount;

// ---- Detection-rate model --------------------------------------------
// Exponential-decay "leaky bucket": each detection bumps the rate by one
// unit, and between ticks the rate decays with time constant
// CROSS_FX_RATE_TAU_HOURS. This is *not* a literal rolling 24h window, just
// a cheap continuous proxy for "how often has this been triggering lately"
// that naturally favors recent events over old ones.
std::atomic<uint32_t> s_pending_detections{0};
float s_rate = 0.0f; // same units as the Kconfig thresholds (milli-events)

constexpr float kRateTauSeconds = CONFIG_CROSS_FX_RATE_TAU_HOURS * 3600.0f;
constexpr float kRateLow = CONFIG_CROSS_FX_RATE_LOW_THRESHOLD / 1000.0f;
constexpr float kRateHigh = CONFIG_CROSS_FX_RATE_HIGH_THRESHOLD / 1000.0f;

// ---- Pulse state -------------------------------------------------------
bool s_pulsing = false;
uint32_t s_pulse_start_ms = 0;
uint32_t s_pulse_end_ms = 0;

// Calm/base palette: dark navy -> blue -> icy cyan highlight.
const CRGBPalette16 kCalmPalette(CRGB(0, 2, 10), CRGB(0, 20, 60), CRGB(20, 90, 160),
                                  CRGB(140, 220, 255));

// Per-arm fire simulation heat buffers (classic Fire2012-style cooling /
// diffusion / sparking, run independently per arm so the irregular cross
// topology doesn't need to be flattened into one 1D strip). Oversized to
// kLedCount for simplicity; only the first arm_length(arm) entries are used.
uint8_t s_heat[static_cast<uint8_t>(Arm::kCount)][cross_fx::kLedCount];

led_rgb_t s_pixels[kLedCount];

uint32_t now_ms()
{
    return static_cast<uint32_t>(fl::millis());
}

float clamp01(float v)
{
    if (v < 0.0f) {
        return 0.0f;
    }
    if (v > 1.0f) {
        return 1.0f;
    }
    return v;
}

// Advances the per-arm fire simulations by one tick. `intensity` (0..255)
// scales both cooling and sparking so the whole fire "breathes" together --
// low intensity means short, calm embers; high intensity means a roaring,
// taller fire -- while each arm keeps its own random heat buffer so the look
// stays organic rather than perfectly mirrored across arms.
void update_fire(uint8_t intensity)
{
    const uint8_t cooling = 40 + scale8(180, 255 - intensity);
    const uint8_t sparking = 40 + scale8(180, intensity);

    for (uint8_t a = 0; a < static_cast<uint8_t>(Arm::kCount); ++a) {
        const uint8_t len = cross_fx::arm_length(static_cast<Arm>(a));
        uint8_t *heat = s_heat[a];

        for (uint8_t i = 0; i < len; ++i) {
            heat[i] = qsub8(heat[i], random8(0, ((cooling * 10) / len) + 2));
        }
        for (uint8_t k = len; k-- > 2;) {
            heat[k] = (heat[k - 1] + heat[k - 2] + heat[k - 2]) / 3;
        }
        if (random8() < sparking) {
            const uint8_t spark_range = (len > 3) ? 3 : len;
            const uint8_t y = random8(spark_range);
            heat[y] = qadd8(heat[y], random8(160, 255));
        }
    }
}

CRGB flame_color(const LedPos &p)
{
    const uint8_t heat = s_heat[static_cast<uint8_t>(p.arm)][p.dist - 1];
    return ColorFromPalette(HeatColors_p, scale8(heat, 240));
}

CRGB calm_color(const LedPos &p, uint32_t ms)
{
    // Slow global "breathing" envelope, plus per-LED Perlin noise sampled at
    // an approximate physical position (arm direction * radial distance) for
    // organic shimmer instead of one flat brightness across the whole cross.
    const uint8_t breathe = beatsin8(8, 60, 255);

    static const int8_t kDirX[static_cast<uint8_t>(Arm::kCount)] = {0, -1, 0, 1};
    static const int8_t kDirY[static_cast<uint8_t>(Arm::kCount)] = {-1, 0, 1, 0};
    const uint8_t arm_idx = static_cast<uint8_t>(p.arm);
    const int32_t x = static_cast<int32_t>(kDirX[arm_idx]) * p.dist * 24;
    const int32_t y = static_cast<int32_t>(kDirY[arm_idx]) * p.dist * 24;

    const uint8_t n = inoise16(static_cast<uint32_t>(x + 10000), static_cast<uint32_t>(y + 10000),
                                ms * 2) >> 8;
    const uint8_t val = scale8(breathe, 170 + scale8(n, 85));
    return ColorFromPalette(kCalmPalette, n, val, LINEARBLEND);
}

// Blends the calm and flame layers by `t` (0 = pure calm, 1 = pure flame).
// Rather than one uniform wash, a slowly-shifting noise field occasionally
// pushes individual LEDs towards near-full flame ahead of the smooth
// cross-fade, so mid-range rates look like "embers creeping in" instead of a
// flat color mix.
CRGB blend_base(const LedPos &p, uint16_t strip_index, uint32_t ms, float t)
{
    const CRGB calm = calm_color(p, ms);
    if (t <= 0.0f) {
        return calm;
    }

    const CRGB flame = flame_color(p);
    uint8_t amount = static_cast<uint8_t>(t * 255.0f);

    if (t < 1.0f) {
        const uint8_t gate = inoise8(static_cast<uint16_t>(strip_index * 17 + 1000),
                                      static_cast<uint16_t>(ms >> 5));
        const uint8_t ember_chance = scale8(amount, 200);
        if (gate > static_cast<uint8_t>(255 - ember_chance)) {
            amount = 230;
        }
    }

    return blend(calm, flame, amount);
}

// Violent red pulse: a traveling "shockwave" ring (center -> tips) overlaid
// with a fast strobe and per-pixel flicker, fading out over the pulse
// duration. Rendered through the same black-body HeatColor() ramp as the
// fire effect so a detection reads as "the cross's anger spiking" rather
// than a disconnected flat flash.
CRGB pulse_color(const LedPos &p, uint16_t strip_index, uint32_t elapsed_ms, uint32_t ms)
{
    const float t_norm = clamp01(static_cast<float>(elapsed_ms) / CONFIG_CROSS_FX_PULSE_DURATION_MS);
    const uint8_t decay = 255 - static_cast<uint8_t>(t_norm * 255.0f);

    const float arm_frac = static_cast<float>(p.dist) / cross_fx::max_arm_length();
    const float wave_pos = t_norm * 1.3f; // front exits the tips before the pulse ends
    const float ring_dist = fabsf(arm_frac - wave_pos);
    const uint8_t ring =
        (ring_dist < 0.25f) ? static_cast<uint8_t>(255.0f * (1.0f - ring_dist / 0.25f)) : 0;

    const uint8_t strobe = beatsin8(240, 40, 255);
    const uint8_t flicker = inoise8(static_cast<uint16_t>(strip_index * 37 + 500),
                                     static_cast<uint16_t>(ms * 20));

    uint8_t heat = scale8(scale8(strobe, flicker), decay);
    heat = qadd8(heat, scale8(ring, decay));
    return HeatColor(heat);
}

void render_frame()
{
    const uint32_t ms = now_ms();
    const bool pulsing = s_pulsing && (ms < s_pulse_end_ms);

    if (pulsing) {
        const uint32_t elapsed = ms - s_pulse_start_ms;
        for (uint16_t i = 0; i < kLedCount; ++i) {
            const CRGB c = pulse_color(cross_fx::led_position(i), i, elapsed, ms);
            s_pixels[i] = led_rgb_t{c.r, c.g, c.b};
        }
    } else {
        s_pulsing = false;
        const float t = clamp01((s_rate - kRateLow) / (kRateHigh - kRateLow));
        update_fire(static_cast<uint8_t>(t * 255.0f));
        for (uint16_t i = 0; i < kLedCount; ++i) {
            const LedPos p = cross_fx::led_position(i);
            const CRGB c = blend_base(p, i, ms, t);
            s_pixels[i] = led_rgb_t{c.r, c.g, c.b};
        }
    }

    const led_frame_t frame{s_pixels, pulsing ? static_cast<uint8_t>(CONFIG_CROSS_FX_PULSE_BRIGHTNESS)
                                               : static_cast<uint8_t>(CONFIG_CROSS_FX_BASE_BRIGHTNESS)};
    led_display_submit(frame);
}

void cross_fx_task(void *)
{
    const TickType_t period = pdMS_TO_TICKS(1000 / CONFIG_CROSS_FX_FPS);
    TickType_t last_wake = xTaskGetTickCount();
    uint32_t last_ms = now_ms();

    for (;;) {
        const uint32_t ms = now_ms();
        const float dt_seconds = (ms - last_ms) / 1000.0f;
        last_ms = ms;

        const uint32_t pending = s_pending_detections.exchange(0, std::memory_order_relaxed);
        if (pending > 0) {
            s_rate += static_cast<float>(pending);
            s_pulse_start_ms = ms;
            s_pulse_end_ms = ms + CONFIG_CROSS_FX_PULSE_DURATION_MS;
            s_pulsing = true;
            ESP_LOGI(TAG, "detection: pending=%lu rate=%.3f", (unsigned long)pending, (double)s_rate);
        }

        s_rate *= expf(-dt_seconds / kRateTauSeconds);

        render_frame();
        vTaskDelayUntil(&last_wake, period);
    }
}

} // namespace

esp_err_t cross_fx_init()
{
    if (!cross_fx::geometry_is_valid()) {
        ESP_LOGE(TAG, "LED geometry table is internally inconsistent (bug in cross_fx_geometry.cpp)");
        return ESP_ERR_INVALID_STATE;
    }
    if (led_display_get_count() != kLedCount) {
        ESP_LOGE(TAG, "LED_DISPLAY_COUNT=%u does not match cross_fx geometry (%u); fix Kconfig",
                 led_display_get_count(), (unsigned)kLedCount);
        return ESP_ERR_INVALID_STATE;
    }

    memset(s_heat, 0, sizeof(s_heat));
    s_rate = 0.0f;
    s_pulsing = false;
    s_pending_detections.store(0, std::memory_order_relaxed);

    ESP_LOGI(TAG, "cross_fx initialized: %u LEDs, rate thresholds [%.2f, %.2f]", (unsigned)kLedCount,
             (double)kRateLow, (double)kRateHigh);
    return ESP_OK;
}

esp_err_t cross_fx_start()
{
    const BaseType_t result = xTaskCreate(cross_fx_task, "cross_fx", CONFIG_CROSS_FX_TASK_STACK_SIZE, nullptr,
                                           CONFIG_CROSS_FX_TASK_PRIORITY, nullptr);
    if (result != pdPASS) {
        ESP_LOGE(TAG, "Failed to create cross_fx task");
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "cross_fx task started");
    return ESP_OK;
}

void cross_fx_report_detection()
{
    s_pending_detections.fetch_add(1, std::memory_order_relaxed);
}
