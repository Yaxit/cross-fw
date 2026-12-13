# fastled_port

Builds the FastLED git submodule (`components/FastLED`, tag 3.10.8) as a **plain ESP-IDF component, without the
Arduino core**. `led_display` and `cross_fx` are its only users.

## Why this exists
FastLED ships a `CMakeLists.txt` for IDF, but it lists `arduino-esp32` in `REQUIRES` and its all-platforms unity file
assumes Arduino APIs. The top-level `CMakeLists.txt` therefore sets `EXCLUDE_COMPONENTS FastLED` (so IDF ignores the
submodule's own registration) and this component compiles the sources itself.

## What it does
- Compiles FastLED's unity files from `src/fl/build/*.cpp`, except modules not needed
  (`audio`, `codec`, `video`, `test`, `net.ota`, `remote`).
- Replaces upstream `platforms+.cpp` with [fastled_platforms.cpp](fastled_platforms.cpp): generic + ESP32 + shared
  platform code only (the upstream file also compiles AVR/Teensy/... code that needs `yield()`, `digitalPinToPort()`).
- Replaces the FastLED log unity file with [fastled_log.cpp](fastled_log.cpp), routing `FL_ERROR`,
  `FL_WARN`, `FL_INFO` and `FL_DBG` through ESP logging under the `FastLED` tag. The log level is selected
  at compile time under *Hotword: FastLED* and defaults to the ESP-IDF global default. FastLED log calls
  above the selected level can be compiled out, so raising it requires a rebuild. ESP-IDF's runtime global
  default still filters output under the default ESP-IDF runtime filtering configuration.
- Provides what the Arduino core normally would (public definitions, so consumers see them too):
  `ESP32`, `F_CPU` (from `CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ`), `FASTLED_NO_PINMAP`, and
  `-include soc/gpio_reg.h` for C++ (`fastpin_esp32.h` uses `GPIO_OUT_REG` without including it).
- Private: `SOC_RMT_{TX,RX}_CANDIDATES_PER_GROUP=2` for the C3 (IDF 6 moved these capability macros into the HAL),
  and `-Wno-error` (third-party code is not warning-clean under IDF's `-Werror=all`).
- Requires the IDF 6 `esp_driver_*` components that FastLED's headers include (the old `driver` component no
  longer carries them), plus `esp_http_server`/`esp_wifi`/`esp_netif`/`esp_lcd`/`esp_mm`/`app_update`
  because FastLED's core unity files include those headers (unused code is removed by the linker).

## Maintenance notes
- Updating FastLED or ESP-IDF may need new `esp_driver_*` components or shims here; build errors point at them.
- The log adapter depends on FastLED's internal `log_emit` interfaces and debug macro; check them when updating
  the submodule. Direct `fl::print`/`fl::println`, asynchronous category logging and any ESP-IDF logs FastLED
  emits directly do not use the `FastLED` tag.
- Consumers that include `FastLED.h` (`led_display` and `cross_fx`) also compile with `-Wno-error` for the same
  reason.
- Not verified on hardware yet.
