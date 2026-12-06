#pragma once
#include "ipp_protocol.h"

class String;
// Called from the main loop, shared by the IPP service and the web queue.
void logSpoolerEvent(const String& message);

namespace ippQueue {
constexpr size_t maxBytes = 1024 * 1024;
constexpr size_t extendedMaxBytes = 11 * 1024 * 1024;
size_t documentLimit();
size_t sourceLimit();
constexpr size_t maxJobs = 12;  // Shared with the raw command queue.
constexpr size_t storageReserve = 4 * 4096; // LittleFS metadata and removal space.
constexpr size_t renderReserve = 32 * 1024; // Includes LittleFS metadata during a page render.
enum class Result { ok, unavailable, busy, full, tooLarge, invalid, notFound, badDocument, notPossible };
using Item = ipp::Job;
inline uint8_t renderQuality(const Item& job) { return job.photoOverride ? ipp::highQuality : job.printQuality; }
inline const char* storedFormat(const Item& job) { return job.compactRaster ? "image/pwg-raster" : job.format.c_str(); }

bool accepting();
Result checkJobSlot();
Result makeRoomForJob(); // The oldest transmitted job is evicted only if every slot is occupied.
Result ensureFree(size_t targetBytes);
Result extendBudget(size_t needed, size_t& budget);
Result begin(std::string_view name, std::string_view format, std::string_view user = {},
             uint16_t resolutionDpi = ipp::defaultDpi, uint8_t printQuality = ipp::normalQuality,
             bool photoOverride = false, bool compactRaster = false);
Result append(const uint8_t* bytes, size_t count);
Result commit(uint32_t& id, uint32_t sourceBytes = 0);
void abort();
const std::vector<Item>& list();
// Free terminal documents after the U8 confirms them or the user closes an incident.
bool purgeCompleted();
std::vector<Item> reportedJobs(const ipp::Request& request);
Result cancel(uint32_t id);
void onStopActive(Result (*handler)(uint32_t));
Result acknowledge(uint32_t id);
Result remove(uint32_t id);
Result retry(uint32_t id);
const char* stateName(ipp::JobState state);

struct Work {
    uint32_t id = 0, offset = 0, size = 0;
    std::string path, format;
    uint8_t printQuality = ipp::normalQuality;
};
Result reserveRenderPage(uint32_t& budget);
// A concurrent upload also subtracts storageReserve before it starts writing.
size_t freeForUploadDuringRender(size_t physicalFree, size_t stagedBytes);
void setTransportReady(bool ready, bool active = false, bool paused = false);
bool isPaused();
bool transportReady();
bool transportActive();
// The record and its byte range are stable until finish(). Read exactly size bytes at offset.
Result claimNext(Work& work);
Result describeWork(uint32_t id, Work& work);
Result finish(uint32_t id, ipp::JobState result);

// Called only by the queue owner during startup, after mounting LittleFS.
bool open(const char* mountpoint, const char* extraMount = nullptr);
bool isRecord(std::string_view suffix);
bool restore(uint32_t id, std::string_view suffix = "ipp", bool extra = false);
bool receiving();

namespace backend {
bool ready();
size_t rawCount();
uint32_t oldestTransmittedRaw();
bool removeTransmittedRaw(uint32_t id);
size_t freeBytes();
size_t extraFreeBytes();
uint32_t reserveId(uint32_t maximum);
uint32_t uptime();
}
}
