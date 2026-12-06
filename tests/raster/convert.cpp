#include "raster_convert.h"
#include <cstdlib>

static unsigned remaining;
static bool stopRequested() { return --remaining == 0; }

int main(int argc, char** argv) {
    if (argc < 6 || argc > 8) return 2;
    FILE* input = fopen(argv[1], "rb");
    FILE* output = fopen(argv[2], "wb");
    if (!input || !output) return 2;
    unsigned pages;
    if (argc >= 7) remaining = std::strtoul(argv[6], nullptr, 10);
    const auto quality = argc == 8 ? u8Raster::Quality(std::atoi(argv[7])) : u8Raster::Quality::normal;
    auto result = u8Raster::convert(input, std::strtoul(argv[3], nullptr, 10),
        std::strtoul(argv[4], nullptr, 10), output, std::strtoul(argv[5], nullptr, 10), pages,
        remaining ? stopRequested : nullptr, quality);
    if (fclose(output) && result == u8Raster::Result::ok) result = u8Raster::Result::writeError;
    fclose(input);
    printf("%u %u\n", unsigned(result), pages);
    return 0;
}
