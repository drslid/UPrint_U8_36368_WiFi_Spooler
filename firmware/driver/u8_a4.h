#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace u8 {
// Portrait, monochrome, profile "A4[210*297mm]-203DPI" of the U8.
constexpr unsigned width = 1616;
constexpr unsigned height = 2328;
constexpr unsigned rowBytes = width / 8;
constexpr uint8_t header[] = {
    0x10, 0xff, 0xf1, 0x03, 0x1f, 0x90, 0x01, 0xd2, 0x10, 0xff,
    0x10, 0x00, 0x02, 0x1f, 0x80, 0x01, 0x10, 0x1f, 0x11, 0x51,
    0x1d, 0x76, 0x30, 0x00, rowBytes & 0xff, rowBytes >> 8, height & 0xff, height >> 8
};
constexpr uint8_t trailer[] = {0x1b, 0x4a, 0x80, 0x10, 0xff, 0xf1, 0x45};

inline uint8_t reverseBits(uint8_t value) {
    value = (value >> 4) | (value << 4);
    value = ((value & 0xcc) >> 2) | ((value & 0x33) << 2);
    return ((value & 0xaa) >> 1) | ((value & 0x55) << 1);
}

// readRow(y, buffer) fills a complete source row, left to right, black = 1, MSB first.
// write(bytes, length) accepts the entire block or returns false. Never retry a partial job here.
template <class ReadRow, class Write>
bool writeA4Page(ReadRow readRow, Write write) {
    if (!write(header, sizeof(header))) return false;
    uint8_t row[rowBytes];
    for (unsigned y = height; y != 0; --y) {
        if (!readRow(y - 1, row)) return false;
        std::reverse(row, row + rowBytes);
        for (auto& byte : row) byte = reverseBits(byte);
        if (!write(row, rowBytes)) return false;
    }
    return write(trailer, sizeof(trailer));
}
}  // namespace u8
