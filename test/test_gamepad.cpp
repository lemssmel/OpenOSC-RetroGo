// Build and run on a PC:  g++ -std=c++17 -Wall -Wextra -Iinclude test/test_gamepad.cpp -o test_gamepad && ./test_gamepad
#include "retrogo/gamepad.hpp"
#include <cstdio>

using namespace retrogo::gamepad;

struct Case { const char *name; uint8_t report[8]; uint32_t expected; };

static const Case cases[] = {
    // The rows below come straight from the usbhid-dump capture.
    {"idle",   {0x01,0x7F,0x7F,0x7F,0x7F,0x0F,0x00,0x00}, 0},
    {"up",    {0x01,0x7F,0x7F,0x7F,0x00,0x0F,0x00,0x00}, key(RG_UP_KEY)},
    {"down",    {0x01,0x7F,0x7F,0x7F,0xFF,0x0F,0x00,0x00}, key(RG_DOWN_KEY)},
    {"left",{0x01,0x7F,0x7F,0x00,0x7F,0x0F,0x00,0x00}, key(RG_LEFT_KEY)},
    {"right",  {0x01,0x7F,0x7F,0xFF,0x7F,0x0F,0x00,0x00}, key(RG_RIGHT_KEY)},
    {"A",      {0x01,0x7F,0x7F,0x7F,0x7F,0x2F,0x00,0x00}, key(RG_F3_KEY)},
    {"B",      {0x01,0x7F,0x7F,0x7F,0x7F,0x4F,0x00,0x00}, key(RG_F4_KEY)},
    {"Select", {0x01,0x7F,0x7F,0x7F,0x7F,0x0F,0x10,0x00}, key(RG_F2_KEY)},
    {"Start",  {0x01,0x7F,0x7F,0x7F,0x7F,0x0F,0x20,0x00}, key(RG_F1_KEY)},
    // Constructed cases (combinations that were not captured separately).
    {"Select+Start -> MENU", {0x01,0x7F,0x7F,0x7F,0x7F,0x0F,0x30,0x00}, key(RG_MENU_KEY)},
    {"up+right+A+B", {0x01,0x7F,0x7F,0xFF,0x00,0x6F,0x00,0x00},
        key(RG_UP_KEY)|key(RG_RIGHT_KEY)|key(RG_F3_KEY)|key(RG_F4_KEY)},
};

int main() {
    int failed = 0;
    for (const auto &c : cases) {
        const uint32_t got = translate(c.report, sizeof c.report);
        const bool ok = got == c.expected;
        std::printf("%-22s got 0x%04X  expected 0x%04X  %s\n", c.name, unsigned(got), unsigned(c.expected), ok ? "OK" : "FAIL");
        failed += !ok;
    }
    const uint8_t shortReport[4] = {0x01,0x7F,0x7F,0x00};
    const bool shortOk = translate(shortReport, sizeof shortReport) == 0 && translate(nullptr, 8) == 0;
    std::printf("%-22s %s\n", "short/null report", shortOk ? "OK" : "FAIL");
    failed += !shortOk;
    std::printf("\n%s (%d failed)\n", failed ? "FAILED" : "ALL TESTS PASSED", failed);
    return failed != 0;
}
