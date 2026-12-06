#pragma once
#include <cstddef>
#include <cstdint>

struct U8Endpoints {
    size_t out = 0;
    size_t in = 0;
};

inline bool findU8Endpoints(const uint8_t* data, size_t length, U8Endpoints& found) {
    // Read only within the configuration supplied by TinyUSB. Endpoint offsets
    // must belong to interface 0, alt 0, in configuration value 1.
    if (length < 9 || data[0] != 9 || data[1] != 2 || data[5] != 1 ||
        length != (size_t(data[2]) | (size_t(data[3]) << 8))) return false;
    bool target = false, seen = false;
    U8Endpoints eps;
    for (size_t i = 9; i < length;) {
        if (length-i < 2) return false;
        const uint8_t* d = data + i;
        if (d[0] < 2 || d[0] > length-i) return false;
        if (d[1] == 4) {
            if (d[0] < 9) return false;
            target = d[2] == 0 && d[3] == 0 && d[4] == 2 && d[5] == 7 && d[6] == 1 && d[7] == 2;
            if (target && seen) return false;
            seen |= target;
        } else if (target && d[1] == 5) {
            if (d[0] < 7 || (d[3] & 3) != 2 || d[4] != 64 || d[5] != 0) return false;
            if (d[2] == 0x01 && !eps.out) eps.out = i;
            else if (d[2] == 0x81 && !eps.in) eps.in = i;
            else return false;
        }
        i += d[0];
    }
    if (!eps.out || !eps.in) return false;
    found = eps;
    return true;
}
