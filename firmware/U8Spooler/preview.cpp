#include "preview.h"
#include "u8_a4.h"
#include <cstring>

namespace u8Preview {
namespace {
constexpr char header[] = "P4\n1616 2328\n";
static_assert(u8::width == 1616 && u8::height == 2328, "Update the PBM dimensions");
static_assert(sizeof(header) - 1 + u8::rowBytes * u8::height == contentLength, "Invalid PBM length");

struct Output {
    void* context;
    u8Raster::RowSink write;
    uint8_t buffer[6 * u8::rowBytes];
    size_t used;
    bool started;

    bool flush() {
        if (used && !write(context, buffer, used)) return false;
        used = 0;
        return true;
    }
};

bool row(void* context, const uint8_t* bytes, size_t count) {
    auto& out = *static_cast<Output*>(context);
    if (!out.started) {
        if (!out.write(out.context, reinterpret_cast<const uint8_t*>(header), sizeof(header) - 1)) return false;
        out.started = true;
    }
    if (out.used + count > sizeof(out.buffer) && !out.flush()) return false;
    memcpy(out.buffer + out.used, bytes, count);
    out.used += count;
    return true;
}
}

u8Raster::Result writePbm(FILE* source, uint32_t offset, uint32_t size, unsigned page,
                         unsigned& pages, void* context, u8Raster::RowSink write, u8Raster::Quality quality) {
    pages = 0;
    if (!write) return u8Raster::Result::badDocument;
    Output out{context, write, {}, 0, false};
    const auto result = u8Raster::pageRows(source, offset, size, page, pages, &out, row, quality);
    if (result != u8Raster::Result::ok) return result;
    return out.flush() ? u8Raster::Result::ok : u8Raster::Result::writeError;
}
}
