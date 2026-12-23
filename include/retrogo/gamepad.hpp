#pragma once
#include "retrogo/core.h"
#include <cstddef>
#include <cstdint>

// Decodes the HID report of the Retrolink USB NES gamepad (DragonRise clone, VID 0x0079).
//
// The report is 8 bytes without a Report ID. Measured with usbhid-dump:
//   Idle:    01 7F 7F 7F 7F 0F 00 00
//   Byte 3:  X axis  00 = left, 7F = centre, FF = right
//   Byte 4:  Y axis  00 = up,   7F = centre, FF = down
//   Byte 5:  0x20 = A, 0x40 = B     (low nibble is always 0x0F and ignored)
//   Byte 6:  0x10 = Select, 0x20 = Start
//
// The result uses the same physical key bits as Keypad::read() (1u << RG_*_KEY), so the
// gamepad acts exactly like the scopemeter's own keys: the Controls menu, the bindings
// and menu navigation work unchanged.
//
//   D-pad    -> Up/Down/Left/Right
//   Start    -> F1,  Select -> F2,  A -> F3,  B -> F4   (README: F1-F4 = Start/Select/A/B)
//   Select + Start together -> MENU (hold 0.5 s in a game for the pause menu)

namespace retrogo::gamepad {

inline constexpr std::size_t ReportSize = 8;

inline constexpr uint8_t AxisLow = 0x40;   // Below this: left/up
inline constexpr uint8_t AxisHigh = 0xC0;  // Above this: right/down

inline constexpr uint8_t ButtonA = 0x20, ButtonB = 0x40;           // Byte 5
inline constexpr uint8_t ButtonSelect = 0x10, ButtonStart = 0x20;  // Byte 6

constexpr uint32_t key(unsigned index) { return 1u << index; }

// Returns 0 (no keys) for a report of the wrong length, so a broken transfer can
// never produce a phantom key press.
constexpr uint32_t translate(const uint8_t *report, std::size_t length) {
    if (!report || length < ReportSize) return 0;

    const uint8_t x = report[3], y = report[4];
    const uint8_t face = report[5], meta = report[6];

    uint32_t keys = 0;
    if (x < AxisLow) keys |= key(RG_LEFT_KEY);
    if (x > AxisHigh) keys |= key(RG_RIGHT_KEY);
    if (y < AxisLow) keys |= key(RG_UP_KEY);
    if (y > AxisHigh) keys |= key(RG_DOWN_KEY);

    if (face & ButtonA) keys |= key(RG_F3_KEY);
    if (face & ButtonB) keys |= key(RG_F4_KEY);

    const bool select = meta & ButtonSelect, start = meta & ButtonStart;
    if (select && start) keys |= key(RG_MENU_KEY);  // The combination replaces both keys
    else {
        if (start) keys |= key(RG_F1_KEY);
        if (select) keys |= key(RG_F2_KEY);
    }
    return keys;
}

} // namespace retrogo::gamepad
