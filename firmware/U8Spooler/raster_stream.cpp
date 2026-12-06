#include "raster_stream.h"
#include "raster_model.h"
#include "board_profile.h"
#include <algorithm>
#include <cstring>
#include <new>

namespace u8Raster {
namespace {
uint32_t integer(const uint8_t* p) {
    return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}
void put(uint8_t* p, unsigned i, uint32_t v) {
    p[i] = v >> 24; p[i+1] = v >> 16; p[i+2] = v >> 8; p[i+3] = v;
}
}

struct Stream::State {
    enum class Part { magic, applePrefix, header, rows, finished };
    enum class Mode { probe, copy, black };
    enum class Packet { repeat, control, fill, literal };
    enum class Format { detect, pwg, urf };
    static constexpr unsigned probeSize = 4096;
#if U8_WROOM4
    static constexpr unsigned nominalWidth = 1678, nominalHeight = 2374, maxWidth203 = nominalWidth+8;
    static constexpr unsigned maxPacked = (maxWidth203 + 7) / 8;
    std::unique_ptr<uint8_t[]> ownedProbe;
    uint8_t* probe = nullptr;
    uint8_t output[1024];
#else
    static constexpr unsigned maxPacked = (detail::maxRow + 7) / 8;
    uint8_t probe[probeSize], output[4096];
#endif
    Quality quality;
    Sink sink;
    void* context;
    Format expected;
    Result status = Result::ok;
    Part part = Part::magic;
    Mode mode = Mode::probe;
    Packet packet = Packet::repeat;
    bool apple = false, keepGray = false;
    uint32_t declared = 0, pages = 0;
    detail::Page page{};
    detail::Fit fit{};
    unsigned headUsed = 0, probeUsed = 0, outputUsed = 0;
    unsigned y = 0, used = 0, run = 0, repeats = 0, pending = 0;
    uint8_t header[1796];
    uint8_t source[detail::maxRow], mono[maxPacked], previous[maxPacked];
#if U8_WROOM4
    uint8_t phaseX[maxWidth203];
    uint16_t sourceX[maxWidth203];
    unsigned storedW = 0, storedH = 0, nextY = 0;
    // Match the exact previously rendered canvas including rounding of its
    // A4 margins. Native-dot sampling is therefore unchanged after conversion.
    bool geometry203() {
        for (int delta = 0; delta <= 16; ++delta) {
            const unsigned w = int(nominalWidth) + (delta % 2 ? -(delta+1)/2 : delta/2);
            const unsigned h = (fit.height*w + fit.width-1)/fit.width;
            if (h < nominalHeight-8 || h > nominalHeight+8) continue;
            const detail::Page candidate{w,h,203,1,(w+7)/8,true};
            const auto bitmap = detail::fit(candidate);
            if (bitmap.width != fit.width || bitmap.height != fit.height) continue;
            storedW = w; storedH = h; nextY = 0;
            for (unsigned x=0; x<w; ++x) {
                const unsigned dx = detail::sample(x,fit.width,w);
                sourceX[x] = detail::sample(dx,page.width,fit.width);
                phaseX[x] = uint8_t(dx+fit.left);
            }
            return true;
        }
        return false;
    }
#else
    uint8_t phaseX[detail::maxRow];
#endif

    bool flush() {
        if (outputUsed && !sink(context, output, outputUsed)) { status = Result::writeError; return false; }
        outputUsed = 0;
        return true;
    }
    bool emit(const uint8_t* p, unsigned count) {
        while (count) {
            const unsigned take = std::min<unsigned>(sizeof(output) - outputUsed, count);
            memcpy(output + outputUsed, p, take);
            outputUsed += take; p += take; count -= take;
            if (outputUsed == sizeof(output) && !flush()) return false;
        }
        return true;
    }
    unsigned packed() const {
#if U8_WROOM4
        if (mode == Mode::black) return (storedW+7)/8;
#endif
        return (page.width + 7) / 8;
    }
    bool writeHeader(bool black) {
        memset(header, 0, sizeof(header));
        memcpy(header, "PwgRaster", 9);
        memcpy(header + 1732, "iso_a4_210x297mm", 16);
        put(header,276,page.dpi); put(header,280,page.dpi); put(header,340,1);
        put(header,352,595); put(header,356,842);
        put(header,372,page.width); put(header,376,page.height);
#if U8_WROOM4
        if (black) {
            put(header,276,203); put(header,280,203);
            put(header,372,storedW); put(header,376,storedH);
        }
#endif
        put(header,384,black ? 1 : page.bits); put(header,388,black ? 1 : page.bits);
        put(header,392,black ? packed() : page.stride);
        put(header,400,black || page.ink ? 3 : 18); put(header,420,1);
        put(header,452,declared); put(header,456,1); put(header,460,1);
        put(header,484,unsigned(quality));
        static constexpr uint8_t sync[] = {'R','a','S','2'};
        if (pages == 1 && !emit(sync,sizeof(sync))) return false;
        return emit(header,sizeof(header));
    }
    // Encode byte runs, literal clusters, and uniform white tails. Groups of
    // equal rows share one encoded payload, with up to 256 copies per group.
    bool flushLines() {
        if (!pending) return true;
        // The output page header was already emitted. Reuse its heap storage
        // until the next input header, including during probe replay.
        static_assert(2 * maxPacked + 1 <= sizeof(header));
        auto* encoded = header;
        unsigned at = 0, pos = 0, end = packed();
        encoded[at++] = pending - 1;
        while (end && previous[end-1] == 0) --end;
        while (pos < end) {
            const unsigned first = pos++;
            while (pos < end && previous[pos] == previous[first] && pos - first < 128) ++pos;
            if (pos - first > 1) {
                encoded[at++] = pos-first-1;
                encoded[at++] = previous[first];
            } else {
                while (pos < end && pos - first < 128 &&
                       (pos+1 == end || previous[pos] != previous[pos+1])) ++pos;
                const unsigned n = pos-first;
                encoded[at++] = n == 1 ? 0 : 257-n;
                memcpy(encoded+at, previous+first, n);
                at += n;
            }
        }
        if (end < packed()) encoded[at++] = 128;
        // Alternating short literals and two-byte runs can expand. Cap each
        // stored row at its packed bitmap plus one control per 128 bytes.
        if (at > 1 + packed() + (packed()+127)/128) {
            at = 1;
            for (unsigned i = 0; i < packed(); i += 128) {
                const unsigned n = std::min(128u,packed()-i);
                encoded[at++] = n == 1 ? 0 : 257-n;
                memcpy(encoded+at,previous+i,n);
                at += n;
            }
        }
        pending = 0;
        return emit(encoded,at);
    }
    bool addLines(unsigned count) {
        if (pending && memcmp(mono,previous,packed()) && !flushLines()) return false;
        if (!pending) memcpy(previous,mono,packed());
        while (count) {
            const unsigned n = std::min(count,256-pending);
            pending += n; count -= n;
            if (pending == 256 && !flushLines()) return false;
        }
        return true;
    }
    bool renderGroup() {
#if U8_WROOM4
        const unsigned mask=quality==Quality::high ? 15 : 3;
        const bool solid = (source[0]==0 || source[0]==255) && !memcmp(source,source+1,page.stride-1);
        const auto white = page.ink ? 0u : 255u;
        while (nextY < storedH) {
            const unsigned dy = detail::sample(nextY,fit.height,storedH);
            if (detail::sample(dy,page.height,fit.height) >= y+repeats) break;
            memset(mono,solid && source[0] != white ? 255 : 0,packed());
            if (solid && storedW%8) mono[packed()-1] &= uint8_t(255 << (8-storedW%8));
            if (!solid) {
                const auto* levels = detail::thresholds(quality,dy+fit.top);
                for (unsigned x=0; x<storedW; ++x) {
                    const unsigned sx = sourceX[x];
                    unsigned light = page.bits==8 ? source[sx] : (source[sx/8] & (128>>(sx%8)) ? 255 : 0);
                    if (page.ink) light = 255-light;
                    if (light < levels[phaseX[x]&mask]) mono[x/8] |= 128>>(x%8);
                }
            }
            ++nextY;
            if (!addLines(1)) return false;
        }
        return true;
#else
        // Avoid screening thousands of identical white or solid-black pixels.
        if ((source[0] == 0 || source[0] == 255) && !memcmp(source,source+1,page.width-1)) {
            const bool black = page.ink ? source[0] == 255 : source[0] == 0;
            memset(mono,black ? 255 : 0,packed());
            if (black && page.width % 8) mono[packed()-1] &= uint8_t(255 << (8-page.width%8));
            return addLines(repeats);
        }
        const unsigned mask = quality == Quality::high ? 15 : 3;
        const uint8_t* last = nullptr;
        for (unsigned n = 0; n < repeats; ++n) {
            // Inverse center mapping: when source >= destination, a sampled
            // source position maps back to precisely its original native dot.
            const auto dy = detail::sample(y+n,fit.height,page.height) + fit.top;
            const auto* levels = detail::thresholds(quality,dy);
            if (levels != last) {
                memset(mono,0,packed());
                for (unsigned x = 0; x < page.width; ++x) {
                    const unsigned light = page.ink ? 255-source[x] : source[x];
                    if (light < levels[phaseX[x] & mask]) mono[x/8] |= 0x80 >> (x%8);
                }
                last = levels;
            }
            if (!addLines(1)) return false;
        }
        return true;
#endif
    }
    // Consume up to the exact end of this page, including partial PackBits packets.
    unsigned rows(const uint8_t* p, unsigned count) {
        unsigned at = 0;
        while (at < count && y < page.height) {
            if (packet == Packet::repeat) {
                repeats = p[at++] + 1u;
                if (repeats > page.height-y) { status = Result::badDocument; break; }
                packet = Packet::control;
                continue;
            }
            if (packet == Packet::control) {
                const unsigned code = p[at++];
                if (code == 128) {
                    if (mode == Mode::black) memset(source+used,page.ink ? 0 : 255,page.stride-used);
                    used = page.stride;
                } else {
                    run = code < 128 ? code+1 : 257-code;
                    if (run > page.stride-used) { status = Result::badDocument; break; }
                    packet = code < 128 ? Packet::fill : Packet::literal;
                    continue;
                }
            } else if (packet == Packet::fill) {
                if (mode == Mode::black) memset(source+used,p[at],run);
                ++at; used += run;
            } else {
                const unsigned take = std::min(count-at,run);
                if (mode == Mode::black) memcpy(source+used,p+at,take);
                used += take; at += take; run -= take;
                if (run) continue;
            }
            packet = Packet::control;
            if (used == page.stride) {
                if (mode == Mode::black && !renderGroup()) break;
                y += repeats;
                used = 0;
                packet = Packet::repeat;
            }
        }
        return at;
    }
    void startRows() {
        status = detail::decodePageHeader(apple,page,header,declared);
        if (status != Result::ok) return;
        if ((declared && pages >= declared) || pages >= UINT32_MAX/nativePageBytes ||
            declared > UINT32_MAX/nativePageBytes) { status = Result::badDocument; return; }
        ++pages;
        fit = detail::fit(page);
        // A single gray pixel at low resolution may supply several native dots
        // with different thresholds. Retain its gray value for the renderer.
        mode = keepGray || page.bits == 1 || page.width < fit.width || page.height < fit.height ?
            Mode::copy : Mode::probe;
#if U8_WROOM4
        // A 512 KiB fixed-length job is already small. For unrepresentable
        // unusual low-DPI geometry preserve the source, subject to the 1 MiB cap.
        mode = !keepGray && geometry203() ? Mode::probe : Mode::copy;
#endif
        if (mode == Mode::copy && !writeHeader(false)) return;
        part = Part::rows;
        packet = Packet::repeat;
        probeUsed = y = used = pending = 0;
    }
    unsigned pageData(const uint8_t* p, unsigned length) {
        if (mode == Mode::probe && probeUsed == probeSize) {
            mode = Mode::black;
            if (!writeHeader(true)) return 0;
#if !U8_WROOM4
            for (unsigned x = 0; x < page.width; ++x)
                phaseX[x] = uint8_t(detail::sample(x,fit.width,page.width) + fit.left);
#endif
            packet = Packet::repeat;
            y = used = 0;
            rows(probe,probeUsed);
            if (status != Result::ok) return 0;
        }
        const unsigned n = rows(p, mode == Mode::probe ?
            std::min<unsigned>(length,probeSize-probeUsed) : length);
        if (status != Result::ok) return n;
        if (mode == Mode::probe) {
            memcpy(probe+probeUsed,p,n);
            probeUsed += n;
        } else if (mode == Mode::copy && !emit(p,n)) return n;
        if (y == page.height) {
            // Preserve a very small page (e.g. uniform gray); its native screen
            // could otherwise expand a few encoded runs into megabytes.
            if (mode == Mode::probe && (!writeHeader(false) || !emit(probe,probeUsed))) return n;
            if (!flushLines()) return n;
            part = Part::header;
            headUsed = 0;
        }
        return n;
    }
    Result consume(const uint8_t* p, size_t count) {
        while (count && status == Result::ok) {
            if (part == Part::finished) return status = Result::badDocument;
            if (part == Part::rows) {
                const unsigned n = pageData(p,unsigned(std::min<size_t>(count,UINT32_MAX)));
                p += n; count -= n;
                continue;
            }
            const unsigned need = part == Part::magic ? 4 : part == Part::applePrefix ? 8 : apple ? 32 : 1796;
            const unsigned n = unsigned(std::min<size_t>(count,need-headUsed));
            memcpy(header+headUsed,p,n);
            headUsed += n; p += n; count -= n;
            if (headUsed != need) continue;
            headUsed = 0;
            if (part == Part::magic) {
                apple = !memcmp(header,"UNIR",4);
                if (!apple && memcmp(header,"RaS2",4)) return status = Result::unsupported;
                if ((apple && expected == Format::pwg) || (!apple && expected == Format::urf))
                    return status = Result::badDocument;
                part = apple ? Part::applePrefix : Part::header;
            } else if (part == Part::applePrefix) {
                if (memcmp(header,"AST\0",4)) return status = Result::badDocument;
                declared = integer(header+4);
                part = Part::header;
            } else startRows();
        }
        return status;
    }
};

Stream::Stream() = default;
Stream::~Stream() = default;
void Stream::reset() { state_.reset(); }
Result Stream::init(Quality quality, Sink sink, void* context, std::string_view expected, bool keepGray,
                    uint8_t* scratch, size_t scratchBytes) {
    reset();
    if (!sink || (quality != Quality::normal && quality != Quality::high)) return Result::badDocument;
    if (!expected.empty() && expected != "image/pwg-raster" && expected != "image/urf") return Result::unsupported;
    state_.reset(new(std::nothrow) State);
    if (!state_) return Result::outOfMemory;
#if U8_WROOM4
    if (scratch && scratchBytes >= State::probeSize) state_->probe = scratch;
    else if (!keepGray) {
        state_->ownedProbe.reset(new(std::nothrow) uint8_t[State::probeSize]);
        if (!state_->ownedProbe) { reset(); return Result::outOfMemory; }
        state_->probe = state_->ownedProbe.get();
    }
#else
    (void)scratch;
    (void)scratchBytes;
#endif
    state_->quality = quality;
    state_->sink = sink;
    state_->context = context;
    state_->keepGray = keepGray;
    state_->expected = expected.empty() ? State::Format::detect :
        expected == "image/urf" ? State::Format::urf : State::Format::pwg;
    return Result::ok;
}
Result Stream::chunk(const uint8_t* bytes, size_t count) {
    if (!state_) return Result::badDocument;
    if (!bytes && count) return state_->status = Result::badDocument;
    return state_->consume(bytes,count);
}
Result Stream::finish() {
    if (!state_) return Result::badDocument;
    auto& s = *state_;
    if (s.status != Result::ok) return s.status;
    if (s.part != State::Part::header || s.headUsed || !s.pages || (s.declared && s.pages != s.declared))
        return s.status = Result::badDocument;
    s.part = State::Part::finished;
    s.flush();
    return s.status;
}
}
