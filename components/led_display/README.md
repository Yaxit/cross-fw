# led_display

Owns the LED strip. **One dedicated high-priority task is the only code that touches FastLED / the peripheral.**
Everything else submits complete frames; WiFi, HTTP and other activity must never be able to disturb refresh timing.

## Responsibilities
- Initialize FastLED for the addressable RGB/RGBW strip (GPIO configurable via Kconfig).
- Receive frames, apply global brightness, refresh.
- Be the only owner of backend-specific concerns (SPI/clockless by default, RMT possible).

## Configuration
All settings are in menuconfig under *Hotword: LED display*:
- `LED_DISPLAY_GPIO`: GPIO pin for data line (default 9; ESP32-S3 has many free pins)
- `LED_DISPLAY_COUNT`: Number of LEDs in strip (default 10; change as needed)
- `LED_INITIAL_BRIGHTNESS`: Brightness before first frame (0-255, default 50)
- `LED_TASK_PRIORITY`: Task priority (default 19; keep high to avoid starving LED refreshes)
- `LED_TASK_STACK_SIZE`: Stack size in bytes (default 4096)
- `LED_DISPLAY_USE_SPI`: Try to use FastLED's SPI/clockless driver (default enabled; falls back gracefully)
- `LED_DISPLAY_LOG_LEVEL`: Compile-time log level (inherits global default)

## Frame format
```cpp
struct led_rgb_t { uint8_t r, g, b; };
struct led_frame_t { 
    led_rgb_t *px;        // pointer to RGB array (size = CONFIG_LED_DISPLAY_COUNT)
    uint8_t brightness;   // global brightness 0..255
};
```

**Note:** `px` is a pointer, not a fixed array. Allocate with `new` or `malloc()`.

## Interface (`led_display.h`)
```cpp
esp_err_t led_display_init();                         // driver + queue; strip starts black
esp_err_t led_display_start();                        // creates the high-priority task
void      led_display_submit(const led_frame_t &f);  // any task; non-blocking; latest wins
uint16_t  led_display_get_count();                   // returns CONFIG_LED_DISPLAY_COUNT
```

## Implementation
- Uses FastLED with **SK6812 timing** (cheap AliExpress neutral-white RGBW strip) and **GRB color order**.
- **SPI/clockless driver** by default (better timing stability); falls back to default if unavailable.
- **RGBW**: the channel is configured with `fl::Rgbw()` (default `kRGBWExactColors` mode), so FastLED derives
  the W byte from `min(r, g, b)` of each submitted pixel and subtracts it from R/G/B on the wire. `led_rgb_t`
  stays RGB-only; callers never need to compute a white value themselves.
- **Dithering disabled** (requires constant refresh; potential flicker at low brightness).
- Frame buffer copied by value; queue is 1-slot with `xQueueOverwrite` → producer never blocks.
- Task blocks on queue, renders immediately on new frame.

## Threading / safety
- Queue: length 1, item = `led_frame_t`, `xQueueOverwrite` ⇒ producer never blocks.
- Task: priority above most system tasks (Kconfig ~19), stack 4 KB. Blocks on
  `xQueueReceive(portMAX_DELAY)` and renders each frame ASAP.
- Task is the only owner of the FastLED `CRGB` buffer ⇒ no additional locking needed.
- FastLED is a `PRIV_REQUIRES` (private dependency) → no other component may include FastLED headers.

## Usage example
```cpp
#include "led_display.h"

// In your initialization:
led_display_init();
led_display_start();

// When you have a frame to display:
uint16_t led_count = led_display_get_count();
auto *pixels = new led_rgb_t[led_count];

// Fill pixels... e.g., set all red:
for (int i = 0; i < led_count; i++) {
    pixels[i] = {255, 0, 0};
}

led_frame_t frame = {pixels, 200};  // brightness 200/255
led_display_submit(frame);

delete[] pixels;  // frame copied, safe to free immediately
```

## Backend notes
- FastLED is built by [fastled_port](../fastled_port/README.md) (no Arduino core needed).
- Timing depends on SPI/peripheral availability. RMT backend possible but not currently enabled.
- Strip is RGBW (SK6812); see the RGBW note under Implementation above.

## Logging
*Hotword: LED display* log level: compile-time, inherited from global default unless overridden.
*Hotword: FastLED* log level: separate configuration for FastLED's internal logs.
At Debug level, rendered frame count is logged every 5 seconds.
