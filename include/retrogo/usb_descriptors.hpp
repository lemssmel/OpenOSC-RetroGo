#pragma once
#include <cstddef>
#include <cstdint>

// Pure USB descriptor parsing without hardware dependencies, so it can be tested on a PC.
// Used by the USB host (usb_gamepad.cpp) during enumeration.

namespace retrogo::usb {

// The only device accepted: the Retrolink NES gamepad (DragonRise).
inline constexpr uint16_t GamepadVid = 0x0079;
inline constexpr uint16_t GamepadPid = 0x0011;

inline constexpr uint8_t DescDevice = 1, DescConfiguration = 2, DescInterface = 4, DescEndpoint = 5;
inline constexpr uint8_t ClassHid = 3;
inline constexpr uint8_t EpTypeInterrupt = 3;

constexpr uint16_t le16(const uint8_t *p) { return uint16_t(p[0] | (p[1] << 8)); }

struct DeviceInfo {
    uint8_t maxPacket0 = 0;
    uint16_t vid = 0, pid = 0;
};

// The device descriptor. With only 8 bytes (the first read at address 0) just maxPacket0 is filled in.
constexpr bool parseDevice(const uint8_t *d, std::size_t length, DeviceInfo &out) {
    if (!d || length < 8 || d[1] != DescDevice) return false;
    out.maxPacket0 = d[7];
    if (out.maxPacket0 != 8 && out.maxPacket0 != 16 && out.maxPacket0 != 32 && out.maxPacket0 != 64) return false;
    if (length >= 12) {
        out.vid = le16(d + 8);
        out.pid = le16(d + 10);
    }
    return true;
}

constexpr bool isGamepad(const DeviceInfo &info) {
    return info.vid == GamepadVid && info.pid == GamepadPid;
}

struct ConfigInfo {
    uint16_t totalLength = 0;
    uint8_t configurationValue = 0;
    uint8_t interfaceNumber = 0;
    uint8_t endpoint = 0;    // Address including the direction bit (0x81 etc.)
    uint16_t maxPacket = 0;
    uint8_t interval = 0;    // ms at low/full speed
};

// Reads only the header (9 bytes) to get wTotalLength.
constexpr bool parseConfigHeader(const uint8_t *d, std::size_t length, ConfigInfo &out) {
    if (!d || length < 9 || d[1] != DescConfiguration || d[0] < 9) return false;
    out.totalLength = le16(d + 2);
    out.configurationValue = d[5];
    return out.totalLength >= 9;
}

// Walks the whole configuration and finds the first HID interface with an interrupt IN
// endpoint. Invalid length fields stop the parsing instead of reading past the buffer.
constexpr bool parseConfig(const uint8_t *d, std::size_t length, ConfigInfo &out) {
    if (!parseConfigHeader(d, length, out)) return false;
    const std::size_t end = out.totalLength < length ? out.totalLength : length;
    bool inHid = false;
    std::size_t pos = 0;
    while (pos + 2 <= end) {
        const uint8_t size = d[pos], type = d[pos + 1];
        if (size < 2 || pos + size > end) return false;
        if (type == DescInterface && size >= 9) {
            inHid = d[pos + 5] == ClassHid;
            if (inHid) out.interfaceNumber = d[pos + 2];
        } else if (type == DescEndpoint && size >= 7 && inHid) {
            const uint8_t address = d[pos + 2], attributes = d[pos + 3];
            if ((address & 0x80) && (attributes & 0x03) == EpTypeInterrupt) {
                out.endpoint = address;
                out.maxPacket = le16(d + pos + 4) & 0x07FF;
                out.interval = d[pos + 6];
                return out.maxPacket > 0;
            }
        }
        pos += size;
    }
    return false;
}

// Standard requests (8-byte SETUP packets).
struct Setup {
    uint8_t bytes[8];
};

constexpr Setup getDescriptor(uint8_t type, uint16_t length) {
    return {{0x80, 0x06, 0x00, type, 0x00, 0x00, uint8_t(length), uint8_t(length >> 8)}};
}
constexpr Setup setAddress(uint8_t address) {
    return {{0x00, 0x05, address, 0x00, 0x00, 0x00, 0x00, 0x00}};
}
constexpr Setup setConfiguration(uint8_t value) {
    return {{0x00, 0x09, value, 0x00, 0x00, 0x00, 0x00, 0x00}};
}

} // namespace retrogo::usb
