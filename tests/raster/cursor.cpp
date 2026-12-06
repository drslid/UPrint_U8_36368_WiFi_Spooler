#include "raster_convert.h"
#include <array>
#include <cstdlib>

namespace {
unsigned polls;
bool stop() { return --polls == 0; }
unsigned number(const char* arg) { return std::strtoul(arg, nullptr, 10); }
}

int main(int argc, char** argv) {
    if (argc != 10) return 2;
    FILE* source = fopen(argv[1], "rb");
    FILE* captured = fopen(argv[2], "wb");  // Simulated transport; only completed pages reach it.
    if (!source || !captured) return 2;
    const auto quality = u8Raster::Quality(number(argv[5]));
    const auto stopPage = number(argv[6]), stopAt = number(argv[7]), maxPages = number(argv[9]);
    polls = number(argv[8]);
    u8Raster::PageCursor cursor;
    auto result = cursor.prepare(source, number(argv[3]), number(argv[4]), polls ? stop : nullptr);
    unsigned complete = 0;
    while (result == u8Raster::Result::ok && complete < cursor.pages() && complete < maxPages) {
        FILE* temporary = tmpfile();
        if (!temporary) return 2;
        polls = complete + 1 == stopPage ? stopAt : 0;
        result = cursor.next(temporary, polls ? stop : nullptr, quality);
        if (result == u8Raster::Result::ok) {
            if (ftell(temporary) != u8Raster::nativePageBytes) return 2;
            rewind(temporary);
            std::array<uint8_t, 4096> block;
            size_t n;
            while ((n = fread(block.data(), 1, block.size(), temporary))) {
                if (fwrite(block.data(), 1, n, captured) != n) return 2;
            }
            if (ferror(temporary)) return 2;
            ++complete;
        }
        fclose(temporary);
    }
    if (result == u8Raster::Result::ok && complete == cursor.pages() &&
        cursor.next(captured) != u8Raster::Result::pageNotFound) return 2;
    fclose(source);
    if (fclose(captured)) return 2;
    printf("%u %u %u\n", unsigned(result), cursor.pages(), complete);
}
