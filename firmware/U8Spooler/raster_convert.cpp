#include "raster_convert.h"
#include "raster_model.h"
#include "u8_a4.h"
#include <climits>
#include <cstring>
#include <memory>
#include <new>

namespace u8Raster {
namespace detail {
uint32_t be32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}

struct Input {
    FILE* file;
    uint32_t pos, end;
    Result error = Result::badDocument;
    // On the C6 even a buffered fgetc takes the newlib FILE lock. Decode runs in
    // RAM between block reads. The BLE worker and HTTP loop have small stacks.
    static constexpr uint32_t blockSize = 4096;
    std::unique_ptr<uint8_t[]> buffer{new(std::nothrow) uint8_t[blockSize]};
    uint32_t start = 0, cachedEnd = 0;

    bool seek(uint32_t offset) {
        if (offset > end) return false;
        if (start == cachedEnd || offset < start || offset > cachedEnd) {
            if (fseek(file, long(offset), SEEK_SET)) { error = Result::readError; return false; }
            start = cachedEnd = offset;
        }
        pos = offset;
        return true;
    }
    bool refill() {
        if (!buffer) { error = Result::outOfMemory; return false; }
        if (pos == end) return false;
        const uint32_t size = std::min(blockSize, end - pos);
        const size_t got = fread(buffer.get(), 1, size, file);
        if (got != size) {
            if (ferror(file)) error = Result::readError;
            return false;
        }
        start = pos;
        cachedEnd = pos + size;
        return true;
    }
    bool read(uint8_t* dest, unsigned count) {
        if (count > end - pos) return false;
        while (count) {
            if (pos == cachedEnd && !refill()) return false;
            const unsigned take = std::min<unsigned>(count, cachedEnd - pos);
            if (dest) {
                memcpy(dest, buffer.get() + (pos - start), take);
                dest += take;
            }
            pos += take;
            count -= take;
        }
        return true;
    }
    int byte() {
        if (pos == cachedEnd && !refill()) return EOF;
        return buffer[pos++ - start];
    }
};

constexpr unsigned bandHeight = 16;
struct Bookmark { uint32_t offset; unsigned y; };
struct Workspace {
    uint8_t row[maxRow];  // Also holds the page header before reading the pixels.
    uint8_t band[bandHeight][u8::rowBytes];
    Bookmark marks[(u8::height + bandHeight - 1) / bandHeight];
    uint16_t sourceX[u8::width];
};

Result decodePageHeader(bool apple, Page& p, const uint8_t* h, uint32_t& declaredPages) {
    if (apple) {
        // Apple CUPS raster-stream.c: W8 (sGray), or DeviceGray8.
        if (h[0] != 8 || (h[1] != 0 && h[1] != 4) || h[2] > 1) return Result::unsupported;
        p = {be32(h + 12), be32(h + 16), be32(h + 20), 8, be32(h + 12), false};
    } else {
        // PWG 5102.4, table 1: integers are big-endian and offsets are fixed.
        if (memcmp(h, "PwgRaster", 10)) return Result::badDocument;
        const unsigned color = be32(h + 400), bits = be32(h + 384);
        if ((bits != 1 && bits != 8) || (color != 18 && color != 3) || be32(h + 388) != bits ||
            be32(h + 396) != 0 || be32(h + 420) != 1 || be32(h + 272) != 0 ||
            be32(h + 340) > 1 || be32(h + 276) != be32(h + 280)) return Result::unsupported;
        p = {be32(h + 372), be32(h + 376), be32(h + 276), bits, be32(h + 392), color == 3};
        const uint32_t count = be32(h + 452);
        if (declaredPages && count && count != declaredPages) return Result::badDocument;
        if (count) declaredPages = count;
    }
    if (!p.width || !p.height || !p.dpi) return Result::badDocument;
    if (p.dpi < 72 || p.dpi > 600 || p.width > maxRow || p.height > 7040) return Result::unsupported;
    if (p.stride != (p.width * p.bits + 7) / 8) return Result::badDocument;
    // Both formats carry the full sheet. Allow integer rounding and byte alignment.
    const unsigned a4w = (2100 * p.dpi + 127) / 254;
    const unsigned a4h = (2970 * p.dpi + 127) / 254;
    if (p.width + 8 < a4w || p.width > a4w + 8 || p.height + 8 < a4h || p.height > a4h + 8)
        return Result::unsupported;
    return Result::ok;
}

Result parsePage(Input& in, bool apple, Page& p, uint8_t* h, uint32_t& declaredPages) {
    if (!in.read(h, apple ? 32 : 1796)) return in.error;
    return decodePageHeader(apple, p, h, declaredPages);
}

// One PackBits-like group. For 1 bpp the coding unit is a packed byte, not a single pixel.
unsigned readGroup(Input& in, const Page& p, uint8_t* row, unsigned rowsLeft) {
    const int repeat = in.byte();
    if (repeat == EOF || unsigned(repeat + 1) > rowsLeft) return 0;
    unsigned used = 0;
    while (used < p.stride) {
        const int code = in.byte();
        if (code == EOF) return 0;
        if (code == 128) {
            if (row) memset(row + used, p.ink ? 0 : 255, p.stride - used);
            break;
        }
        const unsigned count = code < 128 ? code + 1 : 257 - code;
        if (count > p.stride - used) return 0;
        if (code < 128) {
            const int value = in.byte();
            if (value == EOF) return 0;
            if (row) memset(row + used, value, count);
        } else if (!in.read(row ? row + used : nullptr, count)) return 0;
        used += count;
    }
    return unsigned(repeat + 1);
}

// Sample pixel centers and fit the entire sheet proportionally in the native canvas.
unsigned sample(unsigned dst, unsigned sourceExtent, unsigned destExtent) {
    return (2 * dst + 1) * sourceExtent / (2 * destExtent);
}

// Thresholds are in [1,255]: zero (black) always marks and 255 (white) never does.
constexpr uint8_t bayer[4][4] = {
    {8,136,40,168}, {200,72,232,104}, {56,184,24,152}, {248,120,216,88}
};
// Periodic 16x16 void-and-cluster screen for photos, using Gaussian density (sigma 1.4).
// Ranking the dots by local density disperses them without carrying state between raster bands.
constexpr uint8_t photoScreen[16][16] = {
    { 61, 133, 200,  57, 240,  80, 193, 102, 171, 129, 239, 116, 195,  35,  99, 254},
    {118, 177,  32, 150,   8, 165,  46, 225,  30, 208,  55,  18,  83, 146, 214,  23},
    { 77, 238,  91, 216, 109, 205, 125,  76, 149,  95, 180, 140, 247, 175,  54, 202},
    {  6, 139,  49, 172,  69, 248,  22, 186, 242,   2, 217,  66, 106,  28, 124, 166},
    {104, 183, 228,  14, 132,  43,  93, 138,  62, 120, 158,  38, 196, 222,  86, 245},
    {209,  33,  97, 157, 197, 213, 164, 229,  34, 178, 233,  79, 137,  11, 160,  58},
    {148,  72, 241,  51, 114,  73,   9, 108, 203,  88,  15, 113, 252, 179,  41, 119},
    {  1, 188, 128, 218,  27, 182, 255, 152,  52, 136, 210, 162,  50, 100, 212, 236},
    {167, 105,  19, 153,  87, 126,  37,  82, 173, 243,  29,  71, 190,  26, 135,  84},
    { 47, 251, 198,  63, 235, 191, 142, 221,   4, 101, 127, 223, 145, 231,  65, 206},
    { 98, 131,  31, 163, 103,  13,  59, 115, 199,  44, 181,  89,  10, 111, 170,  21},
    {219, 184,  81, 226,  45, 207, 246, 151,  70, 234, 156,  60, 194,  42, 244, 147},
    { 56,  17, 144, 112, 176, 130,  92,  24, 189, 107,  16, 250, 121, 211,  75, 122},
    {237, 204,  64, 249,   5,  74, 169, 230,  39, 134,  78, 174, 141,  96,   3, 168},
    { 85, 110, 161,  36, 187, 215,  53, 117, 159, 201, 220,  48,  25, 185, 224,  40},
    {192,  12, 227,  94, 123, 143,  20, 253,  67,   7,  90, 154, 232,  68, 128, 155},
};

const uint8_t* thresholds(Quality quality, unsigned y) {
    return quality == Quality::high ? photoScreen[y % 16] : bayer[y % 4];
}

Fit fit(const Page& p) {
    const unsigned width = std::min(u8::width, u8::height * p.width / p.height);
    const unsigned height = std::min(u8::height, u8::width * p.height / p.width);
    return {width, height, (u8::width - width) / 2, (u8::height - height) / 2};
}

Result render(Input& in, const Page& p, Workspace& w, FILE* dest, Quality quality, bool (*stop)(),
              void* context = nullptr, RowSink sink = nullptr) {
    const auto [width, height, left, top] = fit(p);
    for (unsigned x = 0; x < width; ++x) w.sourceX[x] = sample(x, p.width, width);

    // Compressed input is top-down; the native encoder requests rows bottom-up.
    // Index just the first group of each 16-row output band, validating every encoded row.
    unsigned nextBandY = 0;
    for (unsigned y = 0; y < p.height;) {
        if (stop && stop()) return Result::interrupted;
        const uint32_t start = in.pos;
        const unsigned n = readGroup(in, p, nullptr, p.height - y);
        if (!n) return in.error;
        while (nextBandY < height && sample(nextBandY, p.height, height) < y + n) {
            w.marks[nextBandY / bandHeight] = { start, y };
            nextBandY += bandHeight;
        }
        y += n;
    }
    const uint32_t pageEnd = in.pos;
    unsigned loadedBand = UINT_MAX;
    Result error = Result::writeError;
    auto readRow = [&](unsigned y, uint8_t* out) {
        if (stop && stop()) { error = Result::interrupted; return false; }
        if (y < top || y >= top + height) { memset(out, 0, u8::rowBytes); return true; }
        const unsigned relative = y - top, band = relative / bandHeight;
        if (loadedBand != band) {
            const auto mark = w.marks[band];
            if (!in.seek(mark.offset)) { error = in.error; return false; }
            unsigned endY = mark.y;
            bool blank = false;
            const unsigned first = band * bandHeight;
            for (unsigned dy = first; dy < std::min(first + bandHeight, height); ++dy) {
                const unsigned desired = sample(dy, p.height, height);
                while (endY <= desired) {
                    const unsigned n = readGroup(in, p, w.row, p.height - endY);
                    if (!n) { error = in.error; return false; }
                    endY += n;
                    // Repeated white rows need only their zeroed output, including both margins.
                    const uint8_t white = p.ink ? 0 : 255;
                    blank = w.row[0] == white && memcmp(w.row, w.row + 1, p.stride - 1) == 0;
                }
                auto* destRow = w.band[dy - first];
                memset(destRow, 0, u8::rowBytes);
                if (blank) continue;
                const bool photo = quality == Quality::high;
                const auto* levels = thresholds(quality, top + dy);
                const unsigned mask = photo ? 15 : 3;
                for (unsigned x = 0; x < width; ++x) {
                    const unsigned sx = w.sourceX[x], dx = left + x;
                    unsigned light = p.bits == 8 ? w.row[sx] : (w.row[sx / 8] & (0x80 >> (sx % 8)) ? 255 : 0);
                    if (p.ink) light = 255 - light;
                    if (light < levels[dx & mask])
                        destRow[dx / 8] |= 0x80 >> (dx % 8);
                }
            }
            loadedBand = band;
        }
        memcpy(out, w.band[relative % bandHeight], u8::rowBytes);
        return true;
    };
    if (sink) {
        uint8_t row[u8::rowBytes];
        for (unsigned y = 0; y < u8::height; ++y) {
            if (!readRow(y, row)) return error;
            if (!sink(context, row, sizeof(row))) return Result::writeError;
        }
    } else {
        auto write = [&](const uint8_t* bytes, size_t count) { return fwrite(bytes, 1, count, dest) == count; };
        if (!u8::writeA4Page(readRow, write)) return error;
    }
    return in.seek(pageEnd) ? Result::ok : in.error;
}
Result documentHeader(Input& in, uint32_t offset, bool& apple, uint32_t& declared) {
    uint8_t header[8];
    if (!in.seek(offset) || !in.read(header, 4)) return in.error;
    apple = !memcmp(header, "UNIR", 4);
    if (apple) {
        if (!in.read(header, 8)) return in.error;
        if (memcmp(header, "AST\0", 4)) return Result::badDocument;
        declared = be32(header + 4);
    } else if (memcmp(header, "RaS2", 4)) return Result::unsupported;
    return Result::ok;
}

bool validSource(FILE* source, uint32_t offset, uint32_t length) {
    const uint64_t end = uint64_t(offset) + length;
    return source && end <= LONG_MAX && end <= UINT32_MAX;
}

struct Document {
    bool apple = false;
    uint32_t firstHeader = 0, selectedPixels = 0;
    unsigned count = 0;
    Page selected{};
};

// Only the selected preview page needs geometry. A print cursor only needs the
// first header: next() advances across each page exactly once, in source order.
Result scanDocument(Input& in, uint32_t offset, unsigned requested, unsigned maxPages, Document& doc,
                    uint8_t* header, bool (*stop)()) {
    uint32_t declared = 0;
    auto result = documentHeader(in, offset, doc.apple, declared);
    if (result != Result::ok) return result;
    doc.firstHeader = in.pos;
    while (in.pos < in.end) {
        if (stop && stop()) return Result::interrupted;
        if (declared && doc.count >= declared) return Result::badDocument;
        Page page{};
        result = parsePage(in, doc.apple, page, header, declared);
        if (result != Result::ok) return result;
        if (doc.count >= maxPages || declared > maxPages) return Result::limitExceeded;
        if (++doc.count == requested) {
            doc.selected = page;
            doc.selectedPixels = in.pos;
        }
        for (unsigned y = 0; y < page.height;) {
            if (stop && stop()) return Result::interrupted;
            const auto group = readGroup(in, page, nullptr, page.height - y);
            if (!group) return in.error;
            y += group;
        }
    }
    if (!doc.count || (declared && doc.count != declared)) return Result::badDocument;
    return Result::ok;
}
}

using namespace detail;

Result PageCursor::prepare(FILE* source, uint32_t offset, uint32_t length, bool (*stopRequested)()) {
    *this = PageCursor{};
    if (!validSource(source, offset, length)) return Result::badDocument;
    Input in{source, 0, offset + length};
    std::unique_ptr<uint8_t[]> header(new(std::nothrow) uint8_t[1796]);
    if (!header) return Result::outOfMemory;
    Document doc;
    const auto result = scanDocument(in, offset, 0, UINT32_MAX / nativePageBytes, doc, header.get(), stopRequested);
    if (result != Result::ok) return result;
    source_ = source;
    end_ = in.end;
    nextOffset_ = doc.firstHeader;
    count_ = doc.count;
    apple_ = doc.apple;
    return Result::ok;
}

Result PageCursor::next(FILE* destination, bool (*stopRequested)(), Quality quality) {
    if (!source_ || !destination || destination == source_) return Result::badDocument;
    if (rendered_ == count_) return Result::pageNotFound;
    if (stopRequested && stopRequested()) return Result::interrupted;
    Input in{source_, 0, end_};
    if (!in.seek(nextOffset_)) return in.error;
    std::unique_ptr<Workspace> work(new(std::nothrow) Workspace);
    if (!work) return Result::outOfMemory;
    uint32_t declared = count_;
    Page page{};
    auto result = parsePage(in, apple_, page, work->row, declared);
    if (result != Result::ok) return result;
    result = render(in, page, *work, destination, quality, stopRequested);
    if (result != Result::ok) return result;
    if ((rendered_ + 1 == count_) != (in.pos == end_)) return Result::badDocument;
    if (fflush(destination)) return Result::writeError;
    nextOffset_ = in.pos;
    ++rendered_;
    return Result::ok;
}

Result convert(FILE* source, uint32_t offset, uint32_t length, FILE* destination,
               uint32_t maxOutputBytes, unsigned& pages, bool (*stopRequested)(), Quality quality) {
    pages = 0;
    if (!validSource(source, offset, length) || !destination || source == destination) return Result::badDocument;
    Input in{source, 0, offset + length};
    bool apple;
    uint32_t declared = 0;
    const Result header = documentHeader(in, offset, apple, declared);
    if (header != Result::ok) return header;
    std::unique_ptr<Workspace> work(new(std::nothrow) Workspace);
    if (!work) return Result::outOfMemory;
    while (in.pos < in.end) {
        if (declared && pages >= declared) return Result::badDocument;
        Page page{};
        Result result = parsePage(in, apple, page, work->row, declared);
        if (result != Result::ok) return result;
        if (pages >= maxOutputBytes / nativePageBytes || declared > maxOutputBytes / nativePageBytes)
            return Result::limitExceeded;
        result = render(in, page, *work, destination, quality, stopRequested);
        if (result != Result::ok) return result;
        ++pages;
    }
    if (!pages || (declared && pages != declared)) return Result::badDocument;
    return fflush(destination) == 0 ? Result::ok : Result::writeError;
}

Result pageRows(FILE* source, uint32_t offset, uint32_t length, unsigned page, unsigned& pages,
                void* context, RowSink sink, Quality quality) {
    pages = 0;
    if (!validSource(source, offset, length) || !sink || !page) return Result::badDocument;
    Input in{source, 0, offset + length};
    std::unique_ptr<Workspace> work(new(std::nothrow) Workspace);
    if (!work) return Result::outOfMemory;
    Document doc;
    const auto result = scanDocument(in, offset, page, UINT_MAX, doc, work->row, nullptr);
    if (result != Result::ok) return result;
    pages = doc.count;
    if (page > pages) return Result::pageNotFound;
    if (!in.seek(doc.selectedPixels)) return in.error;
    return render(in, doc.selected, *work, nullptr, quality, nullptr, context, sink);
}
}  // namespace u8Raster
