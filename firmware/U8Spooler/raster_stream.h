#pragma once
#include "raster_convert.h"
#include <memory>
#include <string_view>

namespace u8Raster {
// A stream produces one PWG document. Discard its uncommitted output on any error.
class Stream {
public:
    using Sink = bool (*)(void*, const uint8_t*, size_t);
    Stream();
    ~Stream();
    Stream(const Stream&) = delete;
    Stream& operator=(const Stream&) = delete;
    // keepGray preserves the original mono rows for a known small upload.
    // Optional scratch stays valid until reset. WROOM borrows 4096 bytes for its initial page probe.
    Result init(Quality quality, Sink sink, void* context, std::string_view expectedFormat = {},
                bool keepGray = false, uint8_t* scratch = nullptr, size_t scratchBytes = 0);
    Result chunk(const uint8_t* bytes, size_t count);
    Result finish();
    void reset();
private:
    struct State;
    std::unique_ptr<State> state_;
};
}
