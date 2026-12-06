#pragma once
#include "raster_convert.h"

namespace u8Preview {
constexpr size_t contentLength = 470269;

// Page numbers start at one. Before the first write, pages contains the document total.
// pageNotFound reports that total. Invalid documents return an error before writing.
u8Raster::Result writePbm(FILE* source, uint32_t offset, uint32_t size, unsigned page,
                         unsigned& pages, void* context, u8Raster::RowSink write,
                         u8Raster::Quality quality = u8Raster::Quality::normal);
}
