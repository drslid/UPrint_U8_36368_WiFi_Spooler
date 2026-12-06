// Build with ipp_queue.cpp on a POSIX host. Each case uses a private temporary directory.
#include "../../firmware/U8Spooler/spooler.h"
#include "../../firmware/U8Spooler/raster_convert.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <csignal>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

namespace fs = std::filesystem;
using ippQueue::Result;
size_t space = 2 * 1024 * 1024, raws = 0;
size_t extraSpace = 12 * 1024 * 1024;
fs::path measuredExtra;
uint32_t high = 17;
bool available = true;
std::vector<std::pair<uint32_t,size_t>> transmittedRaws;
namespace ippQueue::backend {
bool ready() { return available; }
size_t rawCount() { return raws + transmittedRaws.size(); }
uint32_t oldestTransmittedRaw() { return transmittedRaws.empty() ? 0 : transmittedRaws.front().first; }
bool removeTransmittedRaw(uint32_t id) {
    if (transmittedRaws.empty() || transmittedRaws.front().first != id) return false;
    space += transmittedRaws.front().second;
    transmittedRaws.erase(transmittedRaws.begin());
    return true;
}
size_t freeBytes() { return space; }
size_t extraFreeBytes() {
    size_t used = 0;
    if (!measuredExtra.empty())
        for (const auto& entry : fs::directory_iterator(measuredExtra)) used += entry.file_size();
    return extraSpace > used ? extraSpace - used : 0;
}
uint32_t uptime() { return 73; }
uint32_t reserveId(uint32_t maximum) { return high < maximum ? ++high : 0; }
}

void add(std::string_view bytes) {
    assert(ippQueue::append(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size()) == Result::ok);
}
std::string content(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

int main() {
    char tmp[] = "/tmp/uprint-queue-XXXXXX";
    assert(mkdtemp(tmp));
    const fs::path dir(tmp);
    const fs::path partial = dir / "ipp-incoming.tmp";
    std::ofstream(dir / "13.queued") << "existing-raw-job";
    assert(ippQueue::open(tmp) && ippQueue::accepting());
    assert(ippQueue::begin("dpi non valide","image/urf","atelier",203,4) == Result::invalid);
    assert(ippQueue::begin("qualité non valide","image/urf","atelier",300,3) == Result::invalid);
    uint32_t first = 999;
    for (const auto& pair : {std::make_pair("image/pwg-raster", std::string("RaS2\0test", 9)),
                             std::make_pair("image/pwg-raster", std::string("RaS2\0x", 6)),
                             std::make_pair("image/urf", std::string("UNIRAST\0xyz", 11))}) {
        unsigned dpi = pair.first == std::string_view("image/urf") ? 600 : first == 999 ? 300 : 203;
        unsigned quality = dpi == 600 ? 5 : 4;
        assert(ippQueue::begin("Fiche / 8", pair.first, "atelier", dpi, quality) == Result::ok);
        assert(!ippQueue::accepting() && ippQueue::receiving());
        assert(ippQueue::begin("Concurrent", pair.first) == Result::busy);
        add(std::string_view(pair.second).substr(0, 2));
        add(std::string_view(pair.second).substr(2));
        uint32_t id;
        assert(ippQueue::commit(id) == Result::ok && id == high && !fs::exists(partial));
        if (first == 999) first = id;
        const auto& job = ippQueue::list().back();
        assert(job.resolutionDpi == dpi && job.printQuality == quality);
        assert(job.id == id && job.format == pair.first && job.name == "Fiche / 8" && job.owner == "atelier" &&
               job.size == pair.second.size() && job.createdAt == 73);
        const auto disk = content(dir / (std::to_string(id) + ".ippq"));
        assert(disk.substr(disk.size() - 4 - job.size, job.size) == pair.second);
    }
    const std::string original = content(dir / "18.ippq");
    // Abrupt process termination in the middle of a large transfer, without close or abort.
    const pid_t child = fork();
    assert(child >= 0);
    if (!child) {
        assert(ippQueue::begin("Incomplet", "image/pwg-raster") == Result::ok);
        add("RaS2"); add(std::string(32000, 'x'));
        _exit(0);
    }
    int status;
    assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    assert(fs::exists(partial));
    assert(ippQueue::open(tmp) && !fs::exists(partial) && ippQueue::list().empty());
    for (uint32_t id : {20,18,19}) assert(ippQueue::restore(id, "ippq"));
    assert(ippQueue::list()[0].resolutionDpi == 300 && ippQueue::list()[0].printQuality == 4);
    assert(ippQueue::list()[1].resolutionDpi == 203 && ippQueue::list()[1].printQuality == 4);
    assert(ippQueue::list()[2].resolutionDpi == 600 && ippQueue::list()[2].printQuality == 5);
    assert(ippQueue::list()[0].id == 18 && ippQueue::list()[2].id == 20 && !ippQueue::list()[0].createdAt);
    assert(!ippQueue::restore(18) && !ippQueue::restore(13));
    assert(ippQueue::cancel(13) == Result::notFound && content(dir / "13.queued") == "existing-raw-job");
    // stdio can report success until fflush. Exercise a real short write without filling the machine's disk.
    const pid_t limited = fork();
    assert(limited >= 0);
    if (!limited) {
        signal(SIGXFSZ, SIG_IGN);
        const rlimit limit{256,256};
        assert(setrlimit(RLIMIT_FSIZE, &limit) == 0);
        assert(ippQueue::begin("Ecriture incomplète", "image/pwg-raster") == Result::ok);
        add("RaS2"); std::string payload(4096, 'z');
        auto result = ippQueue::append(reinterpret_cast<const uint8_t*>(payload.data()), payload.size());
        uint32_t limitedId = 0;
        if (result == Result::ok) result = ippQueue::commit(limitedId);
        assert(result == Result::full && !limitedId && !fs::exists(partial));
        _exit(0);
    }
    assert(waitpid(limited, &status, 0) == limited && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    assert(ippQueue::cancel(19) == Result::ok && !fs::exists(dir / "19.ippq") && !ippQueue::restore(19));
    uint32_t id;
    assert(ippQueue::begin("Vide", "image/urf") == Result::ok);
    assert(ippQueue::commit(id) == Result::badDocument && !id && !fs::exists(partial));
    assert(ippQueue::begin("Faux PWG", "image/pwg-raster") == Result::ok);
    add("%PDF-wrong"); assert(ippQueue::commit(id) == Result::badDocument && !id);
    assert(ippQueue::begin("Faux URF", "image/urf") == Result::ok);
    add("UNIRAST!"); assert(ippQueue::commit(id) == Result::badDocument);
    assert(ippQueue::begin("Trop long", "image/pwg-raster") == Result::ok);
    add("RaS2"); std::string large(ippQueue::maxBytes - 4, 'x'); add(large);
    assert(ippQueue::append(reinterpret_cast<const uint8_t*>("x"), 1) == Result::tooLarge);
    assert(!fs::exists(partial) && ippQueue::commit(id) == Result::invalid && !id);
    assert(ippQueue::begin("Limite exacte", "image/pwg-raster") == Result::ok);
    add("RaS2"); add(large);
    assert(ippQueue::commit(id) == Result::ok && ippQueue::list().back().size == ippQueue::maxBytes);
    assert(ippQueue::cancel(id) == Result::ok);
    space = 17000;
    assert(ippQueue::begin("Disque plein", "image/pwg-raster") == Result::ok);
    add("RaS2"); assert(ippQueue::append(reinterpret_cast<const uint8_t*>(large.data()), 2048) == Result::full);
    assert(!fs::exists(partial));
    raws = ippQueue::maxJobs - ippQueue::list().size();
    assert(!ippQueue::accepting() && ippQueue::begin("File pleine", "image/urf") == Result::full);
    raws = 0; space = 20;
    assert(!ippQueue::accepting() && ippQueue::begin("Disque plein", "image/urf") == Result::full);
    available = false;
    assert(ippQueue::cancel(first) == Result::unavailable);
    assert(ippQueue::begin("Indisponible", "image/urf") == Result::unavailable);
    available = true; space = 2000000; high = INT32_MAX;
    assert(ippQueue::begin("ID épuisé", "image/pwg-raster") == Result::ok);
    add("RaS2mock"); assert(ippQueue::commit(id) == Result::unavailable && !id);
    assert(ippQueue::list().size() == 2 && content(dir / "18.ippq") == original && !fs::exists(partial));
    high = first - 1; // Even if an ID backend were to repeat, the existing record must survive untouched.
    assert(ippQueue::begin("Collision", "image/pwg-raster") == Result::ok);
    add("RaS2mock"); assert(ippQueue::commit(id) == Result::unavailable && !id);
    assert(content(dir / "18.ippq") == original);
    assert(ippQueue::begin("Abandon", "image/urf") == Result::ok);
    add("UNIR"); ippQueue::abort(); assert(!fs::exists(partial));
    std::ofstream(dir / "99.ipp", std::ios::binary) << original.substr(0, original.size() - 2);
    assert(!ippQueue::restore(99) && fs::exists(dir / "99.ipp"));
    // Install two records in the previous firmware's format. Only an explicit retry can release one.
    using State = ipp::JobState;
    fs::rename(dir / "18.ippq", dir / "18.ipp");
    const std::string pdfRecord("U8I\1\0\1\1na%PDF-\0\0\0\5", 18);
    std::ofstream(dir / "21.ipp", std::ios::binary).write(pdfRecord.data(), pdfRecord.size());
    assert(ippQueue::open(tmp) && ippQueue::restore(20, "ippq") && ippQueue::restore(18) && ippQueue::restore(21));
    assert(ippQueue::list().front().state == State::held && ippQueue::list().back().format == "application/pdf");
    assert(ippQueue::retry(21) == Result::notPossible && ippQueue::begin("PDF", "application/pdf") == Result::invalid);
    ippQueue::Work work;
    assert(ippQueue::claimNext(work) == Result::unavailable && !work.id && ippQueue::accepting());
    ippQueue::setTransportReady(true, true);
    assert(ippQueue::transportActive() && ippQueue::claimNext(work) == Result::busy);
    ippQueue::setTransportReady(true);
    assert(ippQueue::claimNext(work) == Result::ok && work.id == 20 && work.path == dir / "20.ippt");
    assert(work.printQuality == 5);
    assert(work.format == "image/urf" && content(work.path).substr(work.offset, work.size) == std::string("UNIRAST\0xyz", 11));
    assert(ippQueue::cancel(20) == Result::notPossible && ippQueue::remove(20) == Result::notPossible);
    assert(ippQueue::retry(20) == Result::notPossible && ippQueue::finish(20, State::queued) == Result::notPossible);
    assert(ippQueue::claimNext(work) == Result::busy && !work.id);
    // Simulate power loss after claiming the job and before the last write was confirmed.
    assert(ippQueue::open(tmp) && ippQueue::restore(18) && ippQueue::restore(20, "ippt") && ippQueue::restore(21));
    assert(!ippQueue::transportReady() && ippQueue::list()[1].state == State::interrupted);
    ippQueue::setTransportReady(true);
    assert(ippQueue::claimNext(work) == Result::notFound);
    assert(ippQueue::retry(20) == Result::ok && ippQueue::claimNext(work) == Result::ok && work.id == 20);
    assert(ippQueue::finish(20, State::transmitted) == Result::ok && fs::exists(dir / "20.ipps"));
    assert(ippQueue::retry(20) == Result::notPossible && ippQueue::cancel(20) == Result::notPossible);
    assert(ippQueue::open(tmp) && ippQueue::restore(20, "ipps") && ippQueue::restore(18) && ippQueue::restore(21));
    assert(ippQueue::list()[1].state == State::transmitted && ippQueue::remove(20) == Result::ok);
    assert(ippQueue::remove(21) == Result::ok && ippQueue::retry(18) == Result::ok);
    ippQueue::setTransportReady(true);
    assert(ippQueue::claimNext(work) == Result::ok && work.id == 18);
    assert(work.format == "image/pwg-raster" && content(work.path).substr(work.offset, work.size) == std::string("RaS2\0test", 9));
    // A failed terminal rename must never create a second automatic attempt.
    fs::create_directory(dir / "18.ipps");
    assert(ippQueue::finish(18, State::transmitted) == Result::unavailable);
    assert(std::string(ippQueue::stateName(ippQueue::list()[0].state)) == "interrupted" && fs::exists(dir / "18.ippt"));
    assert(ippQueue::claimNext(work) == Result::notFound);
    fs::remove(dir / "18.ipps");
    assert(ippQueue::retry(18) == Result::ok && ippQueue::claimNext(work) == Result::ok);
    assert(ippQueue::finish(18, State::interrupted) == Result::ok && ippQueue::claimNext(work) == Result::notFound);
    assert(ippQueue::retry(18) == Result::ok && ippQueue::claimNext(work) == Result::ok);
    assert(ippQueue::finish(18, State::error) == Result::ok && ippQueue::cancel(18) == Result::notPossible);
    assert(ippQueue::open(tmp) && ippQueue::restore(18, "ippe") && ippQueue::list()[0].state == State::error);
    assert(ippQueue::remove(18) == Result::ok && ippQueue::list().empty());
    // At twelve slots, a new submission retires the oldest successful output across both entry points.
    // An interrupted record survives, even if it is older than every success.
    high = 100;
    ippQueue::setTransportReady(true);
    auto submit = [&](State outcome) {
        assert(ippQueue::begin("New", "image/pwg-raster") == Result::ok);
        add("RaS2new");
        uint32_t next;
        assert(ippQueue::commit(next) == Result::ok && ippQueue::claimNext(work) == Result::ok && work.id == next);
        assert(ippQueue::finish(next, outcome) == Result::ok);
        return next;
    };
    const uint32_t stopped = submit(State::interrupted), bad = submit(State::error);
    transmittedRaws = {{37, 32768}};
    for (unsigned i = 0; i < 9; ++i) submit(State::transmitted);
    assert(ippQueue::list().size() == 11 && ippQueue::accepting() && transmittedRaws.size() == 1);
    assert(ippQueue::begin("Wrong magic", "image/pwg-raster") == Result::ok);
    add("not a raster");
    assert(ippQueue::commit(id) == Result::badDocument && transmittedRaws.size() == 1);
    submit(State::transmitted);
    assert(ippQueue::list().size() == 12 && transmittedRaws.empty());
    for (int i = 0; i < 8; ++i) submit(State::transmitted);
    assert(ippQueue::list().size() == 12 && !fs::exists(dir / "103.ipps"));
    assert(ippQueue::list()[0].id == stopped && ippQueue::list()[1].id == bad);
    // The raw web uploader uses the same slot reservation, which may evict an IPP success.
    assert(ippQueue::makeRoomForJob() == Result::ok && ippQueue::list().size() == 11);
    while (ippQueue::list().size() > 2) assert(ippQueue::remove(ippQueue::list().back().id) == Result::ok);
    raws = 10;
    assert(!ippQueue::accepting() && ippQueue::makeRoomForJob() == Result::full);
    raws = 0;
    // Flash pressure can occur well before the count limit, including while receiving chunked HTTP.
    space = 17000;
    transmittedRaws = {{200, 4096}, {201, 4096}, {202, 1024*1024}};
    assert(ippQueue::begin("Flash", "image/pwg-raster") == Result::ok && transmittedRaws.size() == 3);
    add("RaS2"); add(std::string(5000, 'r'));
    assert(transmittedRaws.size() == 1 && ippQueue::commit(id) == Result::ok);
    assert(ippQueue::ensureFree(u8Raster::nativePageBytes) == Result::ok && transmittedRaws.empty());
    assert(ippQueue::ensureFree(4*1024*1024) == Result::full && ippQueue::list().size() == 3);
    // Reserving a staging file has the same cost for a one-page or a multipage document.
    const auto multipageStore = dir / "multipage";
    fs::create_directory(multipageStore);
    assert(ippQueue::open(multipageStore.c_str()));
    assert(ippQueue::begin("Seize pages", "image/urf") == Result::ok);
    add(std::string_view("UNIRAST\0\0\0\0\x10", 12));
    assert(ippQueue::commit(id) == Result::ok);
    ippQueue::setTransportReady(true);
    ippQueue::Work printing;
    assert(ippQueue::claimNext(printing) == Result::ok);
    const auto inFlight = content(printing.path);
    const size_t onePage = u8Raster::nativePageBytes, needed = onePage + ippQueue::renderReserve;
    uint32_t renderBudget = 0;
    space = needed;
    transmittedRaws = {{210, 4096}, {211, 2 * onePage}};
    assert(ippQueue::reserveRenderPage(renderBudget) == Result::ok && renderBudget == onePage);
    assert(transmittedRaws.size() == 2);
    space = needed - 1;
    assert(ippQueue::reserveRenderPage(renderBudget) == Result::ok && renderBudget == onePage);
    assert(transmittedRaws.size() == 1 && transmittedRaws.front().first == 211);
    // No intake can consume the balance of the active staging page, even while the next page is empty.
    for (size_t staged : {size_t(0), onePage / 2, onePage}) {
        assert(ippQueue::freeForUploadDuringRender(needed - staged, staged) == ippQueue::storageReserve);
        assert(ippQueue::freeForUploadDuringRender(needed - staged + 4096, staged) == ippQueue::storageReserve + 4096);
    }
    assert(!ippQueue::freeForUploadDuringRender(0, onePage));
    transmittedRaws.clear();
    space = needed - 1;
    assert(ippQueue::reserveRenderPage(renderBudget) == Result::full && renderBudget == 0);
    assert(ippQueue::list().size() == 1 && ippQueue::list().front().state == State::processing);
    assert(content(printing.path) == inFlight && ippQueue::remove(printing.id) == Result::notPossible);
    space = needed;
    assert(ippQueue::begin("En cours", "image/pwg-raster") == Result::ok);
    assert(ippQueue::reserveRenderPage(renderBudget) == Result::busy && renderBudget == 0);
    ippQueue::abort();
    // Keep an unconfirmed document over reset, acknowledge without resending, and gate claims while paused.
    const auto controls = dir / "controls";
    fs::create_directory(controls);
    std::ofstream(controls / "81.ippq", std::ios::binary) << original;
    assert(ippQueue::open(controls.c_str()) && ippQueue::restore(81, "ippq"));
    ippQueue::Work controlled;
    ippQueue::setTransportReady(true, false, true);
    assert(ippQueue::isPaused() && ippQueue::claimNext(controlled) != Result::ok);
    assert(ippQueue::describeWork(81, controlled) == Result::ok);
    assert(content(controlled.path).substr(controlled.offset, controlled.size) == std::string("RaS2\0test", 9));
    ippQueue::setTransportReady(true);
    assert(ippQueue::claimNext(controlled) == Result::ok && controlled.id == 81);
    ippQueue::onStopActive([](uint32_t id) { return id == 81 ? Result::ok : Result::notPossible; });
    assert(ippQueue::cancel(81) == Result::ok && ippQueue::list()[0].state == ipp::JobState::processing);
    assert(ippQueue::finish(81, ipp::JobState::unconfirmed) == Result::ok);
    assert(ippQueue::open(controls.c_str()) && ippQueue::restore(81, "ippu"));
    assert(ippQueue::list()[0].state == ipp::JobState::unconfirmed);
    assert(ippQueue::acknowledge(81) == Result::ok);
    assert(ippQueue::open(controls.c_str()) && ippQueue::restore(81, "ippr"));
    assert(ippQueue::list()[0].state == ipp::JobState::reviewed);
    ippQueue::setTransportReady(true);
    assert(ippQueue::claimNext(controlled) == Result::notFound && ippQueue::retry(81) == Result::notPossible);
    // Both roots share the ID namespace. Only the volume that needs space can evict a file.
    const auto legacyVolume = dir / "legacy", extraVolume = dir / "ippstore";
    fs::create_directory(legacyVolume); fs::create_directory(extraVolume);
    std::ofstream(legacyVolume / "72.ippq", std::ios::binary) << original;
    std::ofstream(legacyVolume / "71.ipps", std::ios::binary) << original;
    std::ofstream(legacyVolume / "ipp-incoming.tmp") << "abandoned legacy upload";
    std::ofstream(extraVolume / "ipp-incoming.tmp") << "abandoned extended upload";
    assert(ippQueue::documentLimit() == 1024 * 1024);
    assert(ippQueue::open(legacyVolume.c_str(), extraVolume.c_str()));
    assert(ippQueue::documentLimit() == 11 * 1024 * 1024);
    assert(!fs::exists(legacyVolume / "ipp-incoming.tmp") && !fs::exists(extraVolume / "ipp-incoming.tmp"));
    assert(ippQueue::restore(72, "ippq") && ippQueue::restore(71, "ipps"));
    raws = 0; transmittedRaws.clear(); high = 72;
    extraSpace = 0;
    assert(ippQueue::begin("Sans place", "image/pwg-raster") == Result::full);
    assert(fs::exists(legacyVolume / "71.ipps"));
    extraSpace = 12 * 1024 * 1024;
    assert(ippQueue::begin("Grande photo", "image/pwg-raster", "atelier", 600, ipp::normalQuality, true) == Result::ok);
    std::string picture(65536,'p'); add("RaS2");
    for (unsigned i=0; i<128; ++i) add(picture);
    assert(ippQueue::commit(id) == Result::ok && id==73);
    assert(fs::file_size(extraVolume/"73.ippq") > 8 * 1024 * 1024 && !fs::exists(legacyVolume/"73.ippq"));
    assert(ippQueue::open(legacyVolume.c_str(), extraVolume.c_str()));
    assert(ippQueue::restore(73, "ippq", true) && ippQueue::restore(72, "ippq"));
    assert(ippQueue::list().back().printQuality == ipp::normalQuality && ippQueue::list().back().photoOverride);
    assert(!ippQueue::restore(72, "ippq", true));
    ippQueue::setTransportReady(true);
    assert(ippQueue::claimNext(controlled)==Result::ok && controlled.path==(legacyVolume/"72.ippt").string());
    assert(ippQueue::finish(72, State::interrupted)==Result::ok && ippQueue::retry(72)==Result::ok);
    assert(ippQueue::remove(72)==Result::ok);
    assert(ippQueue::claimNext(controlled)==Result::ok && controlled.path==(extraVolume/"73.ippt").string());
    assert(controlled.printQuality == ipp::highQuality);
    assert(controlled.size == 8*1024*1024+4 && ippQueue::finish(73, State::transmitted)==Result::ok);
    space = 0;
    assert(ippQueue::reserveRenderPage(renderBudget)==Result::full && fs::exists(extraVolume/"73.ipps"));
    assert(ippQueue::remove(73)==Result::ok && !fs::exists(extraVolume/"73.ipps"));
    assert(ippQueue::begin("Trop grande", "image/pwg-raster")==Result::ok);
    uint8_t one=0;
    assert(ippQueue::append(&one,ippQueue::documentLimit()+1)==Result::tooLarge);
    assert(!fs::exists(extraVolume/"ipp-incoming.tmp") && fs::exists(legacyVolume/"71.ipps"));
    measuredExtra = extraVolume;
    assert(ippQueue::begin("Limite exacte", "image/pwg-raster") == Result::ok);
    add("RaS2");
    for (unsigned i=1; i<176; ++i) add(picture);
    add(std::string_view(picture).substr(4));
    assert(ippQueue::commit(id) == Result::ok && ippQueue::list().back().size == ippQueue::documentLimit());
    assert(ippQueue::claimNext(controlled) == Result::ok && ippQueue::finish(id,State::transmitted) == Result::ok);
    extraSpace = fs::file_size(extraVolume / (std::to_string(id)+".ipps")) + 16 * 1024;
    assert(ippQueue::begin("Place pour photo suivante", "image/pwg-raster") == Result::ok);
    assert(ippQueue::list().empty() && fs::exists(legacyVolume / "71.ipps"));
    ippQueue::abort();
    extraSpace = 12 * 1024 * 1024;
    assert(ippQueue::sourceLimit() == 128 * 1024 * 1024);
    auto compact = [&] {
        assert(ippQueue::begin("AirPrint", "image/urf", "iOS", 600, 4, true, true) == Result::ok);
        add("RaS2mono");
    };
    compact();
    const uint32_t sourceSize = 35 * 1024 * 1024 + 19;
    assert(ippQueue::commit(id, sourceSize) == Result::ok);
    assert(ippQueue::open(legacyVolume.c_str(), extraVolume.c_str()) && ippQueue::restore(id, "ippq", true));
    const auto& restored = ippQueue::list().front();
    assert(restored.size == sourceSize && restored.storedBytes == 8 && restored.format == "image/urf");
    assert(restored.printQuality == 4 && restored.photoOverride && restored.resolutionDpi == 600);
    ippQueue::setTransportReady(true);
    assert(ippQueue::claimNext(controlled) == Result::ok && controlled.format == "image/pwg-raster");
    assert(controlled.size == 8 && content(controlled.path).substr(controlled.offset, controlled.size) == "RaS2mono");
    assert(ippQueue::finish(id, State::interrupted) == Result::ok);
    compact();
    assert(ippQueue::commit(id, ippQueue::sourceLimit()+1) == Result::tooLarge);
    assert(!fs::exists(extraVolume/"ipp-incoming.tmp") && ippQueue::list().size() == 1);
    compact();
    assert(ippQueue::commit(id) == Result::badDocument);
    assert(!fs::exists(extraVolume/"ipp-incoming.tmp"));
    // Keep an interrupted document while releasing confirmed payloads and active slots.
    const uint32_t incident = ippQueue::list().front().id;
    transmittedRaws = {{1120, 100}};
    ipp::Request poll;
    poll.op = ipp::getJob;
    for (size_t i = 0; i <= ippQueue::maxJobs; ++i) {
        compact();
        assert(ippQueue::commit(id, sourceSize) == Result::ok);
        assert(ippQueue::claimNext(controlled) == Result::ok && controlled.id == id);
        assert(ippQueue::finish(id, State::transmitted) == Result::ok);
        assert(ippQueue::purgeCompleted() && transmittedRaws.empty());
        assert(!fs::exists(extraVolume / (std::to_string(id) + ".ipps")));
        assert(ippQueue::list().size() == 1 && ippQueue::list().front().id == incident);
        poll.jobId = id;
        const auto result = ippQueue::reportedJobs(poll);
        assert(result.size() == 1 && result.front().state == State::transmitted);
        assert(ippQueue::cancel(id) == Result::notPossible);
        assert(ippQueue::describeWork(id, controlled) == Result::notFound);
    }
    poll.jobId -= ippQueue::maxJobs;
    assert(ippQueue::reportedJobs(poll).empty());
    assert(ippQueue::cancel(poll.jobId) == Result::notFound);
    poll.op = ipp::getJobs;
    assert(ippQueue::reportedJobs(poll).size() == 1);
    poll.whichJobs = "all";
    assert(ippQueue::reportedJobs(poll).size() == 1 + ippQueue::maxJobs);
    poll.whichJobs = "completed";
    assert(ippQueue::reportedJobs(poll).front().id == id);
    assert(ippQueue::acknowledge(incident) == Result::ok && ippQueue::purgeCompleted());
    assert(ippQueue::list().empty());
    fs::remove_all(dir);
    puts("PASS: raster storage, legacy migration, capacity, durable claims, interrupted and completed jobs, explicit retry and purge");
}
