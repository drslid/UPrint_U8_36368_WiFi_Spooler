#include "photo_upload.h"
#include <algorithm>
#include <cstring>

namespace webPhoto {
using ippQueue::Result;
namespace {
constexpr unsigned width = 1678, height = 2374, stride = (width + 7) / 8;
constexpr size_t headerBytes = 4 + 1796;

bool validHeader(const uint8_t* prefix) {
    if (memcmp(prefix, "RaS2PwgRaster", sizeof("RaS2PwgRaster"))) return false;
    const uint8_t* h = prefix + 4;
    auto field = [h](unsigned i) {
        return uint32_t(h[i]) << 24 | uint32_t(h[i+1]) << 16 | uint32_t(h[i+2]) << 8 | h[i+3];
    };
    return field(272) == 0 && field(276) == 203 && field(280) == 203 && field(340) <= 1 &&
           field(372) == width && field(376) == height && field(384) == 1 && field(388) == 1 &&
           field(392) == stride && field(396) == 0 && field(400) == 3 && field(420) == 1 && field(452) <= 1;
}
}

Result Upload::begin(std::string_view filename, uint8_t quality) {
    if (ownsWriter) return Result::busy;
    if (filename.size() <= 4 || filename.size() > 96 || filename.substr(filename.size()-4) != ".pwg")
        return Result::invalid;
    const auto basename = filename.substr(0, filename.size()-4);
    for (char c : basename)
        if (!(c >= 'A' && c <= 'Z') && !(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') &&
            c != '-' && c != '_') return Result::invalid;
    const auto result = ippQueue::begin(filename, "image/pwg-raster", {}, 203, quality);
    if (result != Result::ok) return result;
    ownsWriter = true;
    phase = Phase::header;
    received = rowBytes = payloadLeft = 0;
    rowsLeft = height;
    return Result::ok;
}

void Upload::endPacket() {
    if (rowBytes < stride) phase = Phase::control;
    else phase = rowsLeft ? Phase::repeat : Phase::done;
}

bool Upload::check(const uint8_t* bytes, size_t count) {
    while (count) {
        if (phase == Phase::header) {
            const size_t n = std::min(count, headerBytes - received);
            if (received < sizeof(header))
                memcpy(header + received, bytes, std::min(n, sizeof(header) - received));
            received += n;
            bytes += n;
            count -= n;
            if (received == headerBytes) {
                if (!validHeader(header)) return false;
                phase = Phase::repeat;
            }
        } else if (phase == Phase::payload) {
            const unsigned n = unsigned(std::min<size_t>(count, payloadLeft));
            payloadLeft -= n;
            count -= n;
            bytes += n;
            received += n;
            if (!payloadLeft) endPacket();
        } else {
            if (phase == Phase::done) return false;
            const unsigned code = *bytes++;
            --count;
            ++received;
            if (phase == Phase::repeat) {
                if (code + 1 > rowsLeft) return false;
                rowsLeft -= code + 1;
                rowBytes = 0;
                phase = Phase::control;
            } else if (code == 128) {
                rowBytes = stride; // White to the end of the line.
                endPacket();
            } else {
                const unsigned units = code < 128 ? code + 1 : 257 - code;
                if (units > stride - rowBytes) return false;
                rowBytes += units;
                payloadLeft = code < 128 ? 1 : units;
                phase = Phase::payload;
            }
        }
    }
    return true;
}

Result Upload::append(const uint8_t* bytes, size_t count) {
    if (!ownsWriter) return Result::invalid;
    Result result = Result::ok;
    if (count > limit - received) result = Result::tooLarge;
    else if ((count && !bytes) || !check(bytes, count)) result = Result::badDocument;
    else result = ippQueue::append(bytes, count);
    if (result != Result::ok) abort();
    return result;
}

Result Upload::finish(size_t multipartSize, uint32_t& id) {
    id = 0;
    if (!ownsWriter) return Result::invalid;
    if (phase != Phase::done || multipartSize != received) {
        abort();
        return Result::badDocument;
    }
    const Result result = ippQueue::commit(id);
    ownsWriter = false;
    return result;
}

void Upload::abort() {
    if (ownsWriter) ippQueue::abort();
    ownsWriter = false;
}
}
