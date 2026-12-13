#pragma once

#include <stdint.h>

// Physical geometry of the cross's single serpentine LED strip. Pure data and
// logic, no FastLED/ESP-IDF dependency, so it can be reasoned about (and
// unit-tested on a host) independently of the display driver and animation
// code.
//
// See ../README.md for how this table was derived from the wiring photo.

namespace cross_fx {

enum class Arm : uint8_t {
    kBottom = 0, // long arm; carries the strip's data-in connector
    kLeft,
    kTop,
    kRight,
    kCount,
};

constexpr uint16_t kLedCount = 27;

// Physical position of one LED: which arm it's on, and how far from the
// center of the cross it sits (1 = adjacent to the center, arm_length(arm) =
// at the tip). Both rows of an arm's doubled-back strip share the same
// (arm, dist) value -- the two rows are already physically offset from each
// other on the hardware, which is enough to avoid a perfectly mirrored look.
struct LedPos {
    Arm arm;
    uint8_t dist; // 1-based
};

// Number of distinct radial steps on the given arm (i.e. its length in LEDs).
uint8_t arm_length(Arm arm);

// Longest arm_length() across the cross; useful to normalize radial effects
// (e.g. a shockwave traveling center -> tip) across arms of different length.
uint8_t max_arm_length();

// Physical position of strip index `i` (0-based, 0..kLedCount-1).
LedPos led_position(uint16_t i);

// Sanity-checks the hardcoded run table: exactly kLedCount LEDs, and for
// every arm, each dist in [1, arm_length(arm)] appears exactly twice (once
// per row). This can't verify the table matches the *real* wiring, only that
// it is internally consistent -- intended as a startup check while the
// physical build is still being finished.
bool geometry_is_valid();

} // namespace cross_fx
