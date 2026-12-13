// Replacement for FastLED's src/fl/build/platforms+.cpp.
//
// The upstream unity file pulls in every platform (AVR, Teensy, ...), which only
// compiles when the Arduino core provides its API (yield(), digitalPinToPort(), ...).
// A plain ESP-IDF build needs just the generic and ESP32 parts.
#include "platforms/new.h"

// IWYU pragma: begin_keep
#include "fl/system/arduino.h"
// IWYU pragma: end_keep

#include "platforms/channel_drivers.impl.cpp.hpp"
#include "platforms/coroutine.impl.cpp.hpp"
#include "platforms/debug_setup.cpp.hpp"
#include "platforms/watchdog.impl.cpp.hpp"

#include "platforms/esp/32/_build.cpp.hpp"
#include "platforms/shared/_build.cpp.hpp"
