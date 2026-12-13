# cross_fx

Owns the cross's LED *animation*: maps keyword detections onto the physical LED layout and submits
complete frames to `led_display` (which stays the dumb, single owner of the FastLED peripheral/task).

## Responsibilities
- Decode the cross's single serpentine strip into a logical `(arm, distance-from-center)` geometry
  (see below), independent of FastLED/ESP-IDF.
- Run the animation state machine: calm/base state (blended between "calm blue breathing" and
  "flames of hell" depending on the recent detection rate) interrupted by a short, violent red
  pulse on every detection.
- Own one FreeRTOS task that renders at a fixed frame rate and calls `led_display_submit()`.

`cross_fx` is a sibling of `led_display`, not a layer inside it. It is the only other component
allowed to use FastLED (for `CRGB`/palette/noise *math* only -- it never touches `FastLED.show()`/
`.add()`/the strip directly, it only builds `led_rgb_t` frames and hands them to `led_display`).

## LED geometry
The cross is wired as a **single continuous serpentine strip**, not in strip-index order along any
one arm. Each arm is doubled back (an "out" row and a "back" row), which is also why the physical
LEDs are visibly staggered. Counting LEDs along the signal path (from the wiring photo + a manual
count, 2026-12-06):

```
LED  1- 6: Bottom arm, tip (data connector) -> center   (6 LEDs)
LED  7- 8: Left arm,   center -> tip                    (2 LEDs)
LED  9-11: Left arm,   tip -> center                    (3 LEDs)
LED 12-13: Top arm,    center -> tip                     (2 LEDs)
LED 14-15: Top arm,    tip -> center                     (2 LEDs)
LED 16-18: Right arm,  center -> tip                     (3 LEDs)
LED 19-21: Right arm,  tip -> center                     (3 LEDs)  <- LED 21 = closest to center
LED 22-27: Bottom arm, center -> tip (data connector)    (6 LEDs)
```

27 LEDs total. This is encoded as an 8-entry run table in
[cross_fx_geometry.cpp](cross_fx_geometry.cpp) (`arm`, `direction`, `start index`, `count`), expanded
once into a 27-entry `(Arm, dist)` lookup table. `dist` is 1-based radial distance from the center of
the cross (1 = adjacent to the center, `arm_length(arm)` = at the tip); both rows of an arm share the
same `dist`, which is fine since they're already physically offset.

**This table is a best-effort reconstruction from a verbal description, not a direct wiring trace.**
`cross_fx_init()` calls `geometry_is_valid()` as a startup sanity check (every `dist` in range,
appearing exactly twice per arm) and refuses to start if it's inconsistent -- but that only catches
bugs in the table itself, not a mismatch with the real wiring. **Re-verify against hardware once
fully soldered** (e.g. light one LED at a time and confirm its `(arm, dist)` against reality).
[cross_fx_geometry.h](include/cross_fx_geometry.h)/`.cpp` have no FastLED/ESP-IDF dependency, so the
table can be tweaked and reasoned about on its own.

`CONFIG_LED_DISPLAY_COUNT` (led_display's Kconfig) must equal `cross_fx::kLedCount` (27); `cross_fx_init()`
checks this and fails loudly if it doesn't match.

## Animation states
- **Base state**: continuously blended by `t = clamp((rate - low) / (high - low), 0, 1)`, where `rate`
  is a decayed detection-rate estimate (see below):
  - Calm layer (`t` low): a slow global brightness "breathing" (`beatsin8`) plus Perlin noise sampled
    at each LED's approximate physical position, through a dark-navy -> blue -> icy-cyan palette.
  - Flame layer (`t` high): one independent Fire2012-style cooling/diffusion/sparking simulation per
    arm (sparks originate at the center and drift out to the tip), rendered through FastLED's
    `HeatColors_p`. Cooling/sparking are scaled by `t` so the fire gets taller and more roaring as the
    rate climbs.
  - Between the two, pixels mostly cross-fade linearly, but a slowly-shifting noise field
    occasionally pushes individual LEDs to near-full flame ahead of the rest ("embers creeping in"
    rather than a flat wash).
- **Detection pulse**: on every new detection, a traveling center-to-tip "shockwave" ring plus a fast
  strobe and per-pixel flicker, rendered through the same `HeatColor()` ramp, fading out over
  `CROSS_FX_PULSE_DURATION_MS`. A detection that arrives while already pulsing extends the pulse
  instead of restarting or stacking it.

### Detection-rate model
Not a literal rolling 24h window -- a continuous exponential-decay "leaky bucket": each detection
adds 1.0 to `rate`, and every tick `rate *= exp(-dt / tau)` with `tau = CROSS_FX_RATE_TAU_HOURS` hours.
This favors recent detections while still responding instantly to a burst. The low/high thresholds
and `tau` (`Kconfig.projbuild`) are starting guesses and will need empirical tuning once the cross
sees real usage.

## Interface (`cross_fx.h`)
```cpp
esp_err_t cross_fx_init();           // builds/validates geometry; call after led_display_init()
esp_err_t cross_fx_start();          // creates the animation task; call after led_display_start()
void      cross_fx_report_detection(); // call once per detected keyword; never blocks
```

## Threading / safety
- `cross_fx_report_detection()` only increments an atomic counter; the animation task consumes it
  (and resets it to 0) once per tick, so bursts of detections are never lost, but repeated calls
  while a single "bestemmia" is still being detected should be deduplicated by the caller (`app_main`
  reports on the rising edge of its detection flag, not on every inference tick).
- Everything else (`s_rate`, `s_heat`, pulse state, pixel buffer) is only touched by the single
  `cross_fx` task -- no locking needed, mirroring `led_display`'s own single-task-owns-its-state
  design.
- `CROSS_FX_TASK_PRIORITY` must stay below `LED_TASK_PRIORITY`: this task only computes colors and
  submits frames, it must never be able to starve `led_display`'s own refresh task.

## Status
Implemented against the vendored FastLED fork's API (RGBW `fl::Rgbw`, `fl::Fire2012`-equivalent math,
`beatsin8`/`inoise16`/`ColorFromPalette`/`blend`/`HeatColor`) and compiles for ESP32-S3, but **not run on
real hardware yet** (the cross isn't fully soldered). Treat the geometry table and the rate thresholds
as the first things to revisit once it is.
