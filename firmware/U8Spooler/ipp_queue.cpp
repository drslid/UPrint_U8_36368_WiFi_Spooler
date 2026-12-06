#include "spooler.h"
#include "board_profile.h"
#include "raster_convert.h"
#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <sys/stat.h>
#include <unistd.h>

namespace ippQueue {
namespace {
// Records contain [magic/version, format, name length, owner length][name][owner]
// [document bytes][length footer]. Only complete records
// receive a job ID and become visible. Raw U8 command records have a different extension.
constexpr size_t headerSize = 7, footerSize = 4;
// V1 stores only the format ID. V2 uses the same fixed-size header and payload offset;
// the format byte also records the nondefault resolution and/or photo rendering request.
// V3 retains the client's Normal IPP ticket when the gateway applies photographic rendering.
// V4 stores a monochrome PWG, with source length followed by stored length (both BE32).
constexpr uint32_t extendedSourceLimit = 128 * 1024 * 1024;
constexpr uint8_t formatMask = 3, at203 = 4, at600 = 8, photo = 16, forcePhoto = 32;
constexpr std::string_view formats[] = {"application/pdf", "image/pwg-raster", "image/urf"};
constexpr std::string_view signatures[] = {"%PDF-", "RaS2", {"UNIRAST\0", 8}};
std::string directory, extraDirectory, temporary;
std::vector<Item> retained;
std::vector<Item> recentResults;  // IPP clients may poll the ID after the document is gone.
std::vector<uint32_t> extraIds;
FILE* writer = nullptr;
bool compactWriter = false;
uint32_t written = 0;
uint32_t completionOrder = 0;
size_t budget = 0;
bool connected = false, active = false, paused = false;
Result (*stopActive)(uint32_t) = nullptr;
using State = ipp::JobState;

struct RecordType { const char* suffix; State state; };
constexpr RecordType records[] = {
    {"ipp", State::held}, {"ippq", State::queued}, {"ippt", State::interrupted},
    {"ipps", State::transmitted}, {"ippe", State::error}, {"ippu", State::unconfirmed}, {"ippr", State::reviewed}
};

bool validText(std::string_view value) {
    return !value.empty() && value.size() <= 255 &&
        std::none_of(value.begin(), value.end(), [](unsigned char ch) { return ch < 32 || ch == 127; });
}

enum class Volume { original, extended, either };
Volume intakeVolume() { return extraDirectory.empty() ? Volume::original : Volume::extended; }
Volume home(uint32_t id) {
    return std::find(extraIds.begin(),extraIds.end(),id) != extraIds.end() ? Volume::extended : Volume::original;
}
size_t freeSpace(Volume volume) {
    return volume == Volume::extended ? backend::extraFreeBytes() : backend::freeBytes();
}
std::string recordPath(uint32_t id, State state, Volume volume) {
    // Both an in-flight claim and an interrupted transfer have the same durable marker.
    // After a reset there is no way to know which bytes reached the printer.
    if (state == State::processing) state = State::interrupted;
    const auto& base = volume == Volume::extended ? extraDirectory : directory;
    for (const auto& record : records)
        if (record.state == state) return base + "/" + std::to_string(id) + "." + record.suffix;
    return {};
}
std::string pathFor(uint32_t id, State state) { return recordPath(id, state, home(id)); }

auto findItem(uint32_t id) {
    return std::find_if(retained.begin(), retained.end(), [id](const Item& job) { return job.id == id; });
}

Result transition(Item& job, State next) {
    const auto from = pathFor(job.id, job.state), to = pathFor(job.id, next);
    if (from != to && rename(from.c_str(), to.c_str()) != 0) return Result::unavailable;
    job.state = next;
    if (next == State::error || next == State::transmitted || next == State::reviewed) {
        job.completedAt = backend::uptime();
        job.completionOrder = ++completionOrder;
    }
    return Result::ok;
}

uint32_t decodeSize(const uint8_t* end) {
    return uint32_t(end[0]) << 24 | uint32_t(end[1]) << 16 | uint32_t(end[2]) << 8 | end[3];
}

Result readRecord(FILE* file, Item& job, size_t limit) {
    uint8_t h[headerSize], end[2 * footerSize];
    if (fread(h, 1, sizeof(h), file) != sizeof(h) || memcmp(h, "U8I", 3) ||
        (h[3] < 1 || h[3] > 4) || !h[5] || !h[6]) return Result::invalid;
    job.compactRaster = h[3] == 4;
    const uint8_t formatId = h[4] & formatMask, options = h[4] & ~formatMask;
    if (formatId >= 3 || (h[3] == 1 && options) || (options & ~(at203 | at600 | photo | forcePhoto)) ||
        (!job.compactRaster && (h[3] == 3) != bool(options & forcePhoto)) || ((options & forcePhoto) && (options & photo)) ||
        ((options & at203) && (options & at600))) return Result::invalid;
    job.format = formats[formatId];
    job.resolutionDpi = options & at203 ? 203 : options & at600 ? 600 : ipp::defaultDpi;
    job.printQuality = options & photo ? ipp::highQuality : ipp::normalQuality;
    job.photoOverride = (options & forcePhoto) != 0;
    if ((formatId == 0 && (options || job.compactRaster)) || !ipp::acceptsDpi(job.format, job.resolutionDpi)) return Result::invalid;
    job.name.resize(h[5]);
    job.owner.resize(h[6]);
    if (fread(job.name.data(), 1, h[5], file) != h[5] ||
        fread(job.owner.data(), 1, h[6], file) != h[6] || !validText(job.name) || !validText(job.owner))
        return Result::invalid;
    const auto magic = signatures[job.compactRaster ? 1 : formatId];
    char start[8];
    if (fread(start, 1, magic.size(), file) != magic.size() || memcmp(start, magic.data(), magic.size()))
        return Result::badDocument;
    const size_t tail = job.compactRaster ? 2 * footerSize : footerSize;
    if (fseek(file, -long(tail), SEEK_END) || fread(end, 1, tail, file) != tail)
        return Result::invalid;
    job.size = decodeSize(end);
    job.storedBytes = decodeSize(end + tail - footerSize);
    if (job.storedBytes < magic.size() || job.storedBytes > limit || job.size < signatures[formatId].size() ||
        job.size > extendedSourceLimit) return Result::badDocument;
    const long length = ftell(file);
    return length == long(headerSize + h[5] + h[6] + job.storedBytes + tail) ? Result::ok : Result::invalid;
}

Result readPath(const std::string& path, Item& job, Volume volume) {
    FILE* file = fopen(path.c_str(), "rb");
    if (!file) return Result::unavailable;
    const Result result = readRecord(file, job, volume == Volume::extended ? extendedMaxBytes : maxBytes);
    fclose(file);
    return result;
}

Result reject(Result error) {
    abort();
    return error;
}

uint32_t oldestTransmitted(Volume volume = Volume::either) {
    uint32_t oldest = volume == Volume::extended ? 0 : backend::oldestTransmittedRaw();
    for (const auto& job : retained)
        if ((job.state == State::transmitted || job.state == State::reviewed) &&
            (volume == Volume::either || home(job.id) == volume) && (!oldest || job.id < oldest)) oldest = job.id;
    return oldest;
}

Result evictTransmitted(Volume volume = Volume::either) {
    const uint32_t id = oldestTransmitted(volume);
    if (!id) return Result::full;
    return findItem(id) != retained.end() ? remove(id) :
           backend::removeTransmittedRaw(id) ? Result::ok : Result::unavailable;
}

Result ensureSpace(size_t target, Volume volume) {
    if (!backend::ready()) return Result::unavailable;
    while (freeSpace(volume) < target) {
        const auto result = evictTransmitted(volume);
        if (result != Result::ok) return result;
    }
    return Result::ok;
}

Result extendSpace(size_t needed, size_t& available, Volume volume) {
    if (needed <= available) return Result::ok;
    const size_t before = freeSpace(volume);
    const auto result = ensureSpace(before + (needed - available), volume);
    if (result != Result::ok) return result;
    const size_t after = freeSpace(volume);
    if (after > before) available += after - before;
    return needed <= available ? Result::ok : Result::full;
}
}  // namespace

size_t documentLimit() { return extraDirectory.empty() ? maxBytes : extendedMaxBytes; }
size_t sourceLimit() { return !U8_WROOM4 && extraDirectory.empty() ? maxBytes : extendedSourceLimit; }

Result checkJobSlot() {
    if (!backend::ready()) return Result::unavailable;
    if (writer) return Result::busy;
    return backend::rawCount() + retained.size() < maxJobs || oldestTransmitted() ? Result::ok : Result::full;
}

bool open(const char* mountpoint, const char* extraMount) {
    abort();
    directory = mountpoint;
    extraDirectory = extraMount ? extraMount : "";
    temporary = (extraMount ? extraDirectory : directory) + "/ipp-incoming.tmp";
    extraIds.clear();
    retained.clear();
    recentResults.clear();
    completionOrder = 0;
    connected = false;
    active = false;
    paused = false;
    if (extraMount && unlink((directory + "/ipp-incoming.tmp").c_str()) && errno != ENOENT) return false;
    return unlink(temporary.c_str()) == 0 || errno == ENOENT;
}

bool isRecord(std::string_view suffix) {
    return std::any_of(std::begin(records), std::end(records),
        [suffix](const RecordType& r) { return suffix == r.suffix; });
}

bool restore(uint32_t id, std::string_view suffix, bool extra) {
    if (!id || id > INT32_MAX || retained.size() >= maxJobs) return false;
    auto place = std::lower_bound(retained.begin(), retained.end(), id,
        [](const Item& job, uint32_t key) { return job.id < key; });
    if (place != retained.end() && place->id == id) return false;
    const auto type = std::find_if(std::begin(records), std::end(records),
        [suffix](const RecordType& r) { return suffix == r.suffix; });
    if (type == std::end(records)) return false;
    Item job;
    job.state = type->state;
    if (extra && extraDirectory.empty()) return false;
    const auto volume = extra ? Volume::extended : Volume::original;
    if (readPath(recordPath(id, job.state, volume), job, volume) != Result::ok) return false;
    if (job.state != State::held && job.format == formats[0]) return false;
    job.id = id;
    retained.insert(place, std::move(job));
    if (extra) extraIds.push_back(id);
    return true;
}

bool receiving() { return writer != nullptr; }
const std::vector<Item>& list() { return retained; }

bool purgeCompleted() {
    bool ok = true;
    for (auto job = retained.begin(); job != retained.end();) {
        if (job->state != State::transmitted && job->state != State::reviewed) {
            ++job;
            continue;
        }
        const uint32_t id = job->id;
        if (unlink(pathFor(id, job->state).c_str())) {
            ok = false;
            ++job;
            continue;
        }
        if (recentResults.size() == maxJobs) recentResults.erase(recentResults.begin());
        recentResults.push_back(std::move(*job));
        job = retained.erase(job);
        extraIds.erase(std::remove(extraIds.begin(), extraIds.end(), id), extraIds.end());
    }
    while (const uint32_t id = backend::oldestTransmittedRaw()) {
        if (!backend::removeTransmittedRaw(id)) return false;
    }
    return ok;
}

std::vector<Item> reportedJobs(const ipp::Request& request) {
    if (request.op == ipp::getJob) {
        for (const auto* jobs : {&retained, &recentResults})
            for (const auto& job : *jobs)
                if (job.id == request.jobId) return {job};
        return {};
    }
    auto result = retained;
    if (request.op == ipp::getJobs && (request.whichJobs == "all" || request.whichJobs == "completed")) {
        result.insert(result.end(), recentResults.begin(), recentResults.end());
        if (request.whichJobs == "completed") {
            std::sort(result.begin(), result.end(), [](const Item& a, const Item& b) {
                if (a.completionOrder != b.completionOrder) return a.completionOrder > b.completionOrder;
                return a.id > b.id;
            });
        }
    }
    return result;
}

bool accepting() {
    constexpr size_t smallestRecord = headerSize + 2 + 4 + footerSize;
    const auto volume = intakeVolume();
    return checkJobSlot() == Result::ok &&
        (freeSpace(volume) >= storageReserve + smallestRecord || oldestTransmitted(volume));
}

Result makeRoomForJob() {
    const auto available = checkJobSlot();
    if (available != Result::ok || backend::rawCount() + retained.size() < maxJobs) return available;
    return evictTransmitted();
}

Result ensureFree(size_t targetBytes) {
    return ensureSpace(targetBytes, Volume::original);
}

Result extendBudget(size_t needed, size_t& available) {
    return extendSpace(needed, available, Volume::original);
}

Result reserveRenderPage(uint32_t& budget) {
    budget = 0;
    if (receiving()) return Result::busy;
    // The WROOM shares intake and staging. Its backend always discounts the
    // whole pending stage, even before a job becomes active.
    const Result result = ensureFree(U8_WROOM4 ? storageReserve : u8Raster::nativePageBytes + renderReserve);
    if (result == Result::ok) budget = u8Raster::nativePageBytes;
    return result;
}

size_t freeForUploadDuringRender(size_t physicalFree, size_t stagedBytes) {
    static_assert(renderReserve >= storageReserve);
    const size_t pageStillNeeded = u8Raster::nativePageBytes - std::min<size_t>(stagedBytes, u8Raster::nativePageBytes);
    const size_t keepFree = pageStillNeeded + (renderReserve - storageReserve);
    return physicalFree > keepFree ? physicalFree - keepFree : 0;
}

Result begin(std::string_view name, std::string_view format, std::string_view user,
             uint16_t resolutionDpi, uint8_t printQuality, bool photoOverride, bool compactRaster) {
    if (user.empty()) user = "anonymous";
    // ID 0 remains readable for old PDF deposits. New jobs must have a renderer.
    const auto mime = std::find(std::begin(formats) + 1, std::end(formats), format);
    if (mime == std::end(formats) || !validText(name) || !validText(user) ||
        !ipp::acceptsDpi(format, resolutionDpi) || (printQuality != ipp::normalQuality && printQuality != ipp::highQuality))
        return Result::invalid;
    const auto available = checkJobSlot();
    if (available != Result::ok) return available;
    const size_t overhead = headerSize + name.size() + user.size() + (compactRaster ? 2 : 1) * footerSize + storageReserve;
    const uint8_t formatId = uint8_t(mime - std::begin(formats));
    const auto volume = intakeVolume();
    const auto space = ensureSpace(overhead + signatures[formatId].size(), volume);
    if (space != Result::ok) return space;
    const size_t free = freeSpace(volume);
    if (free < overhead + signatures[formatId].size()) return Result::full;
    budget = free - overhead;
    written = 0;
    writer = fopen(temporary.c_str(), "wb");
    if (!writer) return Result::unavailable;
    compactWriter = compactRaster;
    const uint8_t options = (resolutionDpi == 203 ? at203 : resolutionDpi == 600 ? at600 : 0) |
                            (printQuality == ipp::highQuality ? photo : photoOverride ? forcePhoto : 0);
    const uint8_t version = compactRaster ? 4 : (options & forcePhoto) ? 3 : options ? 2 : 1;
    const uint8_t h[] = {'U','8','I',version,uint8_t(formatId | options),uint8_t(name.size()),uint8_t(user.size())};
    if (fwrite(h, 1, sizeof(h), writer) != sizeof(h) ||
        fwrite(name.data(), 1, name.size(), writer) != name.size() ||
        fwrite(user.data(), 1, user.size(), writer) != user.size()) return reject(Result::full);
    return Result::ok;
}

Result append(const uint8_t* bytes, size_t count) {
    if (!writer) return Result::invalid;
    if (count > documentLimit() - written) return reject(Result::tooLarge);
    const auto space = extendSpace(written + count, budget, intakeVolume());
    if (space != Result::ok) return reject(space);
    if (count && (!bytes || fwrite(bytes, 1, count, writer) != count)) return reject(Result::full);
    written += count;
    return Result::ok;
}

void abort() {
    if (writer) fclose(writer);
    writer = nullptr;
    if (!temporary.empty()) unlink(temporary.c_str());
}

Result commit(uint32_t& id, uint32_t sourceBytes) {
    id = 0;
    if (!writer) return Result::invalid;
    if (sourceBytes > sourceLimit()) return reject(Result::tooLarge);
    if (!written || compactWriter != bool(sourceBytes)) return reject(Result::badDocument);
    const uint8_t original[] = {uint8_t(sourceBytes >> 24), uint8_t(sourceBytes >> 16), uint8_t(sourceBytes >> 8), uint8_t(sourceBytes)};
    const uint8_t end[] = {uint8_t(written >> 24), uint8_t(written >> 16), uint8_t(written >> 8), uint8_t(written)};
    const bool flushed = (!compactWriter || fwrite(original, 1, sizeof(original), writer) == sizeof(original)) &&
                         fwrite(end, 1, sizeof(end), writer) == sizeof(end) &&
                         fflush(writer) == 0 && fsync(fileno(writer)) == 0;
    const bool closed = fclose(writer) == 0;
    writer = nullptr;
    if (!flushed || !closed) return reject(Result::full);
    Item job;
    const auto volume = intakeVolume();
    const Result checked = readPath(temporary, job, volume);
    if (checked != Result::ok) return reject(checked == Result::badDocument ? checked : Result::unavailable);
    if (job.storedBytes != written) return reject(Result::unavailable);
    job.id = backend::reserveId(INT32_MAX);
    if (!job.id) return reject(Result::unavailable);
    if (findItem(job.id) != retained.end()) return reject(Result::unavailable);
    job.state = State::queued;
    const auto path = recordPath(job.id, job.state, volume);
    struct stat existing{};
    if (stat(path.c_str(), &existing) == 0 || errno != ENOENT) return reject(Result::unavailable);
    const auto slot = makeRoomForJob();
    if (slot != Result::ok) return reject(slot);
    if (rename(temporary.c_str(), path.c_str()) != 0) return reject(Result::unavailable);
    job.createdAt = backend::uptime();
    id = job.id;
    if (volume == Volume::extended) extraIds.push_back(id);
    retained.push_back(std::move(job));
    return Result::ok;
}

const char* stateName(State state) {
    switch (state) {
    case State::held: return "held";
    case State::queued: return "queued";
    case State::processing: return "processing";
    case State::interrupted: return "interrupted";
    case State::transmitted: return "transmitted";
    case State::unconfirmed: return "unconfirmed";
    case State::reviewed: return "reviewed";
    case State::error: return "error";
    }
    return "error";
}

void setTransportReady(bool ready, bool inUse, bool onHold) {
    connected = ready;
    active = inUse;
    paused = onHold;
}
bool isPaused() { return paused; }
void onStopActive(Result (*handler)(uint32_t)) { stopActive = handler; }
bool transportReady() { return connected; }
bool transportActive() { return active; }

Result claimNext(Work& work) {
    work = {};
    if (!backend::ready() || !connected || paused) return Result::unavailable;
    if (active || std::any_of(retained.begin(), retained.end(), [](const Item& j) { return j.state == State::processing; }))
        return Result::busy;
    const auto job = std::find_if(retained.begin(), retained.end(), [](const Item& j) { return j.state == State::queued; });
    if (job == retained.end()) return Result::notFound;
    const Result result = transition(*job, State::processing);
    if (result != Result::ok) return result;
    return describeWork(job->id, work);
}

Result describeWork(uint32_t id, Work& work) {
    const auto job = findItem(id);
    if (job == retained.end()) return Result::notFound;
    work = {job->id, uint32_t(headerSize + job->name.size() + job->owner.size()), job->storedBytes,
            pathFor(job->id, job->state), storedFormat(*job), renderQuality(*job)};
    return Result::ok;
}

Result finish(uint32_t id, State result) {
    const auto job = findItem(id);
    if (job == retained.end()) return Result::notFound;
    if (job->state != State::processing ||
        (result != State::transmitted && result != State::interrupted && result != State::unconfirmed && result != State::error))
        return Result::notPossible;
    // If updating storage fails, keep the already durable interruption marker.
    job->state = State::interrupted;
    return transition(*job, result);
}

Result retry(uint32_t id) {
    if (!backend::ready()) return Result::unavailable;
    const auto job = findItem(id);
    if (job == retained.end()) return Result::notFound;
    if (job->format == formats[0] || (job->state != State::held && job->state != State::interrupted && job->state != State::unconfirmed && job->state != State::error))
        return Result::notPossible;
    return transition(*job, State::queued);
}

Result remove(uint32_t id) {
    if (!backend::ready()) return Result::unavailable;
    const auto found = findItem(id);
    if (found == retained.end()) return Result::notFound;
    if (found->state == State::processing) return Result::notPossible;
    if (unlink(pathFor(id, found->state).c_str())) return Result::unavailable;
    retained.erase(found);
    extraIds.erase(std::remove(extraIds.begin(),extraIds.end(),id),extraIds.end());
    return Result::ok;
}
Result cancel(uint32_t id) {
    if (!backend::ready()) return Result::unavailable;
    const auto job = findItem(id);
    if (job == retained.end()) {
        const bool finished = std::any_of(recentResults.begin(), recentResults.end(), [id](const Item& j) { return j.id == id; });
        return finished ? Result::notPossible : Result::notFound;
    }
    if (job->state == State::processing) return stopActive ? stopActive(id) : Result::notPossible;
    if (job->state == State::transmitted || job->state == State::reviewed || job->state == State::error) return Result::notPossible;
    return remove(id);
}
Result acknowledge(uint32_t id) {
    const auto job = findItem(id);
    if (job == retained.end()) return Result::notFound;
    if (job->state != State::unconfirmed && job->state != State::interrupted) return Result::notPossible;
    return transition(*job, State::reviewed);
}
}  // namespace ippQueue
