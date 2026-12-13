#include "cross_fx_geometry.h"

namespace cross_fx {

namespace {

struct ArmRun {
    Arm arm;
    bool outward;   // true: strip index 0 of this run is nearest the center,
                    // moving towards the tip as the index increases.
                    // false: strip index 0 of this run is at the tip, moving
                    // towards the center as the index increases.
    uint16_t start; // first strip index (0-based) covered by this run
    uint16_t count;
};

// Decoded from the wiring photo plus a manual LED count along the signal
// path (2026-12-06): a single serpentine strip visits
//   Bottom (entry, tip->center) -> Left (out+back) -> Top (out+back) ->
//   Right (out+back) -> Bottom (exit, center->tip).
// Each arm is wired as two parallel rows (out, then back), which is also why
// the LEDs are visibly offset on the physical strip. Direction strictly
// alternates run to run, starting with "inward", because every run boundary
// either turns around at a tip or crosses through the shared center.
//
// Anchor point used to validate this table: LED #21 (1-based, i.e. strip
// index 20) was identified by hand as the LED physically closest to the
// center of the cross. It falls on dist=1 of the Right arm's "back" run
// below, which is the only (arm, dist) combination consistent with that
// observation given the rest of the counted run lengths.
constexpr ArmRun kRuns[] = {
    {Arm::kBottom, false, 0, 6},  // LEDs 1-6:   tip (connector) -> center
    {Arm::kLeft, true, 6, 2},     // LEDs 7-8:   center -> tip
    {Arm::kLeft, false, 8, 3},    // LEDs 9-11:  tip -> center
    {Arm::kTop, true, 11, 2},     // LEDs 12-13: center -> tip
    {Arm::kTop, false, 13, 2},    // LEDs 14-15: tip -> center
    {Arm::kRight, true, 15, 3},   // LEDs 16-18: center -> tip
    {Arm::kRight, false, 18, 3},  // LEDs 19-21: tip -> center (LED 21 anchor)
    {Arm::kBottom, true, 21, 6},  // LEDs 22-27: center -> tip (connector)
};

constexpr uint8_t kRunCount = sizeof(kRuns) / sizeof(kRuns[0]);

constexpr uint8_t kArmLength[static_cast<uint8_t>(Arm::kCount)] = {
    6, // Bottom
    3, // Left
    2, // Top
    3, // Right
};

struct Table {
    LedPos pos[kLedCount];

    Table()
    {
        for (uint8_t r = 0; r < kRunCount; ++r) {
            const ArmRun &run = kRuns[r];
            for (uint16_t i = 0; i < run.count; ++i) {
                const uint8_t dist = run.outward ? static_cast<uint8_t>(i + 1)
                                                  : static_cast<uint8_t>(run.count - i);
                pos[run.start + i] = LedPos{run.arm, dist};
            }
        }
    }
};

const Table &table()
{
    static const Table t;
    return t;
}

} // namespace

uint8_t arm_length(Arm arm)
{
    return kArmLength[static_cast<uint8_t>(arm)];
}

uint8_t max_arm_length()
{
    uint8_t m = 0;
    for (uint8_t a = 0; a < static_cast<uint8_t>(Arm::kCount); ++a) {
        if (kArmLength[a] > m) {
            m = kArmLength[a];
        }
    }
    return m;
}

LedPos led_position(uint16_t i)
{
    return table().pos[i];
}

bool geometry_is_valid()
{
    uint8_t seen[static_cast<uint8_t>(Arm::kCount)][kLedCount] = {};

    for (uint16_t i = 0; i < kLedCount; ++i) {
        const LedPos p = led_position(i);
        const uint8_t arm_idx = static_cast<uint8_t>(p.arm);
        if (arm_idx >= static_cast<uint8_t>(Arm::kCount)) {
            return false;
        }
        if (p.dist == 0 || p.dist > kArmLength[arm_idx]) {
            return false;
        }
        ++seen[arm_idx][p.dist - 1];
    }

    for (uint8_t a = 0; a < static_cast<uint8_t>(Arm::kCount); ++a) {
        for (uint8_t d = 0; d < kArmLength[a]; ++d) {
            if (seen[a][d] != 2) {
                return false;
            }
        }
    }
    return true;
}

} // namespace cross_fx
