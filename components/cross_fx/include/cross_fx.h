#pragma once

#include "esp_err.h"

// cross_fx turns keyword-detection events into the cross's LED animation:
// a calm blue "breathing" base state that gradually shifts towards "flames
// of hell" as the recent detection rate climbs, interrupted by a short,
// violent red pulse every time a keyword ("bestemmia") is detected.
//
// This is a sibling of led_display, not a layer inside it: led_display stays
// a dumb frame-sink/driver (the only component that touches the physical
// strip), while cross_fx owns the animation state machine and is the only
// other component allowed to use FastLED (for color/palette/noise math only
// -- it never calls FastLED.show()/add(), it only submits led_rgb_t frames
// through led_display's public API).

// Builds the LED geometry table. Call after led_display_init() (it reads
// led_display_get_count() to sanity-check against the hardcoded geometry).
esp_err_t cross_fx_init();

// Creates the animation task. Call after led_display_start().
esp_err_t cross_fx_start();

// Call once per detected keyword ("bestemmia"). Safe from any task, never
// blocks: it just bumps an atomic counter consumed by the animation task.
void cross_fx_report_detection();
