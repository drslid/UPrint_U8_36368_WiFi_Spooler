#include "preview.h"
#include <cstdlib>

struct Capture {
    FILE* file;
    unsigned pages;
    unsigned firstPages;
    unsigned calls;
    unsigned failAt;
};

static bool write(void* ctx, const uint8_t* bytes, size_t count) {
    auto& out = *static_cast<Capture*>(ctx);
    if (!out.calls) out.firstPages = out.pages;
    if (++out.calls == out.failAt) return false;
    return fwrite(bytes, 1, count, out.file) == count;
}

int main(int argc, char** argv) {
    if (argc != 7 && argc != 8) return 2;
    FILE* input = fopen(argv[1], "rb");
    FILE* output = fopen(argv[2], "wb");
    if (!input || !output) return 2;
    Capture capture{output, 0, 0, 0, unsigned(std::strtoul(argv[6], nullptr, 10))};
    const auto quality = argc == 8 ? u8Raster::Quality(std::atoi(argv[7])) : u8Raster::Quality::normal;
    auto result = u8Preview::writePbm(input, std::strtoul(argv[3], nullptr, 10),
        std::strtoul(argv[4], nullptr, 10), std::strtoul(argv[5], nullptr, 10),
        capture.pages, &capture, write, quality);
    fclose(input);
    if (fclose(output)) return 2;
    printf("%u %u %u %u\n", unsigned(result), capture.pages, capture.firstPages, capture.calls);
    return 0;
}
