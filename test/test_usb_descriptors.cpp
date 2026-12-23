// Build and run on a PC:  g++ -std=c++17 -Wall -Wextra -Iinclude test/test_usb_descriptors.cpp -o test_usb && ./test_usb
#include "retrogo/usb_descriptors.hpp"
#include <cstdio>

using namespace retrogo::usb;
static int failed = 0;
static void check(const char *name, bool ok) { std::printf("%-44s %s\n", name, ok ? "OK" : "FAIL"); failed += !ok; }

int main() {
    // A device descriptor as a 0079:0011 gamepad sends it (low speed, mps0 = 8).
    const uint8_t device[18] = {0x12,0x01,0x00,0x01,0x00,0x00,0x00,0x08,
                                0x79,0x00,0x11,0x00,0x06,0x01,0x01,0x02,0x00,0x01};
    DeviceInfo d{};
    check("device: first 8 bytes give mps0", parseDevice(device, 8, d) && d.maxPacket0 == 8 && d.vid == 0);
    d = {};
    check("device: full descriptor gives 0079:0011", parseDevice(device, 18, d) && isGamepad(d));
    uint8_t other[18]; for (int i = 0; i < 18; ++i) other[i] = device[i];
    other[10] = 0x06; d = {};
    check("device: other PID rejected", parseDevice(other, 18, d) && !isGamepad(d));
    other[7] = 7;
    check("device: invalid mps0 rejected", !parseDevice(other, 18, d));
    check("device: too short rejected", !parseDevice(device, 6, d));

    // Configuration: HID interface, HID descriptor, IN 0x81 (8 bytes, 10 ms) and OUT 0x01.
    const uint8_t config[41] = {
        0x09,0x02,0x29,0x00,0x01,0x01,0x00,0x80,0xFA,
        0x09,0x04,0x00,0x00,0x02,0x03,0x00,0x00,0x00,
        0x09,0x21,0x10,0x01,0x21,0x01,0x22,0x65,0x00,
        0x07,0x05,0x81,0x03,0x08,0x00,0x0A,
        0x07,0x05,0x01,0x03,0x08,0x00,0x0A};
    ConfigInfo c{};
    check("config: header gives total length 41", parseConfigHeader(config, 9, c) && c.totalLength == 41 && c.configurationValue == 1);
    c = {};
    check("config: finds IN 0x81, 8 bytes, 10 ms",
          parseConfig(config, sizeof config, c) && c.endpoint == 0x81 && c.maxPacket == 8 && c.interval == 10);
    c = {};
    check("config: truncated (20 bytes) rejected", !parseConfig(config, 20, c));
    uint8_t broken[41]; for (int i = 0; i < 41; ++i) broken[i] = config[i];
    broken[18] = 0x40;   // The HID descriptor length points past the buffer
    c = {};
    check("config: broken length field rejected", !parseConfig(broken, sizeof broken, c));
    for (int i = 0; i < 41; ++i) broken[i] = config[i];
    broken[14] = 0x08;   // Not HID (mass storage)
    c = {};
    check("config: non-HID rejected", !parseConfig(broken, sizeof broken, c));

    // Exactly what lsusb -v showed for the real gamepad (34 bytes, one endpoint).
    const uint8_t real[34] = {
        0x09,0x02,0x22,0x00,0x01,0x01,0x00,0x80,0x32,
        0x09,0x04,0x00,0x00,0x01,0x03,0x00,0x00,0x00,
        0x09,0x21,0x10,0x01,0x21,0x01,0x22,0x65,0x00,
        0x07,0x05,0x81,0x03,0x08,0x00,0x0A};
    c = {};
    check("real gamepad: header 34 bytes, config 1", parseConfigHeader(real, 9, c) && c.totalLength == 34 && c.configurationValue == 1);
    c = {};
    check("real gamepad: IN 0x81, 8 bytes, 10 ms",
          parseConfig(real, sizeof real, c) && c.endpoint == 0x81 && c.maxPacket == 8 && c.interval == 10 && c.interfaceNumber == 0);

    const Setup s = getDescriptor(DescConfiguration, 41);
    check("setup: GET_DESCRIPTOR(config, 41)", s.bytes[0]==0x80 && s.bytes[1]==6 && s.bytes[3]==2 && s.bytes[6]==41 && s.bytes[7]==0);
    const Setup a = setAddress(1);
    check("setup: SET_ADDRESS(1)", a.bytes[0]==0 && a.bytes[1]==5 && a.bytes[2]==1);

    std::printf("\n%s (%d failed)\n", failed ? "FAILED" : "ALL TESTS PASSED", failed);
    return failed != 0;
}
