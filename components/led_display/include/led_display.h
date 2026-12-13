#pragma once
#include <stdint.h>

#include "esp_err.h"

// led_display owns the LED strip: one dedicated high-priority task is the only
// code that touches the driver. Other components hand it complete frames.

struct led_rgb_t {
    uint8_t r, g, b;
};

struct led_frame_t {
    led_rgb_t *px;        // pixels (allocated to LED_COUNT)
    uint8_t brightness;   // global brightness, 0..255
};

// Sets up the driver and the frame queue; the strip is left black.
esp_err_t led_display_init();

// Creates the rendering task. Call after led_display_init().
esp_err_t led_display_start();

// Submits a frame. Safe from any task, never blocks. The frame is copied; if
// the LED task has not consumed the previous frame yet, it is replaced.
void led_display_submit(const led_frame_t &frame);

// Get LED count (useful for allocating frames)
uint16_t led_display_get_count();
