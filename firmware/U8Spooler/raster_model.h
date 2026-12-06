#pragma once
#include "raster_convert.h"

namespace u8Raster::detail {
constexpr unsigned maxRow = 4976; // Full 600 dpi A4 row including rounding allowance.
struct Page {
    unsigned width, height, dpi, bits, stride;
    bool ink; // Black_N increases with ink, sGray_N increases with light.
};
struct Fit { unsigned width, height, left, top; };
Fit fit(const Page& page);
unsigned sample(unsigned dst, unsigned sourceExtent, unsigned destExtent);
const uint8_t* thresholds(Quality quality, unsigned nativeY);
Result decodePageHeader(bool apple, Page& page, const uint8_t* header, uint32_t& declaredPages);
}
