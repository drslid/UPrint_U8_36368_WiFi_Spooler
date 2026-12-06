#pragma once
#include <stdint.h>
#include <stdio.h>

namespace u8Raster {
constexpr uint32_t nativePageBytes = 470291;
enum class Result { ok, badDocument, unsupported, limitExceeded, readError, writeError, outOfMemory, interrupted, pageNotFound };
enum class Quality : uint8_t { normal = 4, high = 5 };

// Keep the seekable source open and its record immutable until all pages are sent.
// prepare validates every header and compressed row before exposing a page count.
// next writes one native page to a separate, newly truncated destination. Publish
// it only after success and close; discard any partial output on failure.
class PageCursor {
public:
    Result prepare(FILE* source, uint32_t offset, uint32_t length, bool (*stopRequested)() = nullptr);
    unsigned pages() const { return count_; }
    Result next(FILE* destination, bool (*stopRequested)() = nullptr, Quality quality = Quality::normal);
private:
    FILE* source_ = nullptr;
    uint32_t nextOffset_ = 0, end_ = 0;
    unsigned count_ = 0, rendered_ = 0;
    bool apple_ = false;
};

// Converts the complete bounded PWG/URF payload. Source must be seekable.
// Destination must be a separate temporary file. Publish only after success and close.
// pages counts complete pages already written, including on failure.
Result convert(FILE* source, uint32_t offset, uint32_t length, FILE* destination,
               uint32_t maxOutputBytes, unsigned& pages, bool (*stopRequested)() = nullptr,
               Quality quality = Quality::normal);

// Validate/count the bounded document, then deliver only the requested page (one-based).
// Rows are in paper order, MSB first, with one black bit per marked pixel.
using RowSink = bool (*)(void*, const uint8_t*, size_t);
Result pageRows(FILE* source, uint32_t offset, uint32_t length, unsigned page, unsigned& pages,
                void* context, RowSink sink, Quality quality = Quality::normal);
}
