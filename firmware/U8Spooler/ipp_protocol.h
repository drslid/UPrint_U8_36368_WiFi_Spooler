#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ipp {
constexpr size_t maxAttributes = 8192;
// Accepted input raster resolutions. The U8 always receives its native monochrome grid.
constexpr uint16_t defaultDpi = 300;
constexpr uint8_t normalQuality = 4, highQuality = 5;
constexpr bool acceptsDpi(std::string_view format, uint16_t dpi) {
    return dpi == 300 || dpi == 600 || (dpi == 203 && format == "image/pwg-raster");
}
enum class Parse { incomplete, complete, malformed };
// Advance only over complete attribute records. A document can follow the end tag.
Parse findEnd(const uint8_t* bytes, size_t size, size_t& cursor);
constexpr uint16_t printJob = 2, validateJob = 4, cancelJob = 8, getJob = 9, getJobs = 10, getPrinter = 11;
constexpr uint16_t badRequest = 0x0400, notPossible = 0x0404, notFound = 0x0406, tooLarge = 0x0408, badFormat = 0x040a,
                   unsupportedAttributes = 0x040b, badDocument = 0x0411, internalError = 0x0500,
                   notAccepting = 0x0506, busy = 0x0507;
struct Unsupported {
    uint8_t tag;
    std::string_view name, value;
};
// Views borrow the attribute buffer until the response is encoded.
struct Request {
    uint8_t major = 2, minor = 0;
    uint16_t op = 0, status = 0;
    uint32_t id = 0, jobId = 0, limit = 0;
    std::string_view name = "Document", owner = "anonymous", format = "image/pwg-raster",
                     whichJobs = "not-completed";
    bool myJobs = false;
    std::vector<std::string_view> requested;
    std::vector<Unsupported> unsupported;
    uint16_t resolutionDpi = defaultDpi;
    uint8_t printQuality = normalQuality;
};
Request parse(const uint8_t* bytes, size_t size, bool malformed, bool photoDefault = false,
              uint32_t maxDocumentBytes = UINT32_MAX);
enum class JobState { held, queued, processing, interrupted, transmitted, error, unconfirmed, reviewed };
struct Job {
    uint32_t id = 0;
    std::string name, owner, format;
    uint32_t size = 0, createdAt = 0;
    JobState state = JobState::held;
    uint16_t resolutionDpi = defaultDpi;
    uint8_t printQuality = normalQuality;
    bool photoOverride = false;
    uint32_t storedBytes = 0;
    bool compactRaster = false;
    uint32_t completedAt = 0, completionOrder = 0;
};
struct Queue {
    bool accepting = false;
    uint32_t maxBytes = 0;
    std::vector<Job> jobs;
    bool transportReady = false;
    bool transportActive = false;
    bool paused = false;
};
// Print-Job requires a committed job ID or a nonzero failure. For Cancel-Job the
// caller passes the actual removal result (notFound on missing target).
std::vector<uint8_t> respond(const Request& request, const Queue& queue, std::string_view uri,
                             std::string_view uuid, uint32_t uptime, uint16_t failure = 0,
                             uint32_t committedId = 0, std::string_view statusMessage = {});
} // namespace ipp
