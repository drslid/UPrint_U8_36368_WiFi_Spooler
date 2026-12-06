// POSIX: c++ -std=c++17 tests/ipp/photo_upload_test.cpp firmware/U8Spooler/{photo_upload,ipp_queue}.cpp -o /tmp/photo-upload
#include "../../firmware/U8Spooler/photo_upload.h"
#include <algorithm>
#include <cassert>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <unistd.h>

namespace fs = std::filesystem;
using ippQueue::Result;
size_t freeSpace = 12 * 1024 * 1024, raws = 0;
namespace ippQueue::backend {
bool ready() { return true; }
size_t rawCount() { return raws; }
uint32_t oldestTransmittedRaw() { return 0; }
bool removeTransmittedRaw(uint32_t) { return false; }
size_t freeBytes() { return 0; } // The old rendering partition has no room for documents.
size_t extraFreeBytes() { return freeSpace; }
uint32_t uptime() { return 1; }
uint32_t reserveId(uint32_t) { static uint32_t next = 9; return ++next; }
}

using Bytes = std::vector<uint8_t>;
Bytes testPage() {
    Bytes doc(1800);
    memcpy(doc.data(), "RaS2PwgRaster", sizeof("RaS2PwgRaster"));
    auto word = [&](unsigned i, unsigned v) { doc[i+6] = v >> 8; doc[i+7] = v; };
    word(276,203); word(280,203); word(372,1678); word(376,2374);
    word(384,1); word(388,1); word(392,210); word(400,3); word(420,1); word(452,1);
    // First row: 128 literal bytes, one repeated pattern, then fill it with white.
    doc.insert(doc.end(), {0, 129});
    for (unsigned i = 0; i < 128; ++i) doc.push_back(i);
    doc.insert(doc.end(), {55, 0x55, 128});
    for (unsigned left = 2373; left;) {
        const unsigned n = std::min(left, 256u);
        doc.insert(doc.end(), {uint8_t(n-1),128});
        left -= n;
    }
    return doc;
}

int main(int argc, char** argv) {
    char tmp[] = "/tmp/uprint-photo-XXXXXX";
    assert(mkdtemp(tmp));
    const fs::path directory(tmp), extra = directory / "extended", partial = extra / "ipp-incoming.tmp";
    fs::create_directory(extra);
    assert(ippQueue::open(tmp,extra.c_str()));
    const Bytes valid = testPage();
    webPhoto::Upload photo;
    uint32_t id = 0;
    auto receive = [&](const Bytes& bytes, size_t step, unsigned quality, size_t reported) {
        assert(photo.begin("Essai_1.pwg",quality) == Result::ok);
        for (size_t i = 0; i < bytes.size(); i += step) {
            const auto result = photo.append(bytes.data()+i,std::min(step,bytes.size()-i));
            if (result != Result::ok) return result;
        }
        return photo.finish(reported,id);
    };
    for (const unsigned quality : {4,5}) {
        assert(receive(valid,quality == 4 ? 1 : 197,quality,valid.size()) == Result::ok);
        const auto job = ippQueue::list().back();
        assert(job.id == id && job.resolutionDpi == 203 && job.printQuality == quality &&
               job.state == ipp::JobState::queued && job.format == "image/pwg-raster");
        ippQueue::Work work;
        assert(ippQueue::describeWork(id,work) == Result::ok && work.size == valid.size());
        assert(fs::path(work.path).parent_path() == extra);
        std::ifstream record(work.path,std::ios::binary);
        record.seekg(work.offset);
        Bytes actual(valid.size());
        record.read(reinterpret_cast<char*>(actual.data()),actual.size());
        assert(record && actual == valid && !fs::exists(partial));
    }
    const auto jobs = ippQueue::list().size();
    auto bad = [&](const Bytes& bytes) {
        assert(receive(bytes,243,5,bytes.size()) == Result::badDocument);
        assert(!photo.active() && !fs::exists(partial) && ippQueue::list().size() == jobs);
    };
    for (unsigned offset : {0,13,276+7,280+7,372+7,376+7,384+7,388+7,392+7,396+7,400+7,420+7,452+7}) {
        auto invalid = valid;
        invalid[offset] ^= 0x80;
        bad(invalid);
    }
    for (size_t n : {size_t(0),size_t(1799),size_t(1801),size_t(1850),valid.size()-1})
        bad(Bytes(valid.begin(),valid.begin()+n));
    auto wrong = valid;
    wrong.push_back(1);
    bad(wrong); // Unexpected second page or trailing data.
    wrong = valid;
    wrong[1930] = 127; // 128 literal bytes + 128 repeated bytes exceed the 210-byte stride.
    bad(wrong);
    wrong = valid;
    wrong[wrong.size()-2] = 255; // Row repetitions overrun the sheet.
    bad(wrong);
    assert(receive(valid,36,5,valid.size()-1) == Result::badDocument);
    assert(photo.begin("../escape.pwg",5) == Result::invalid && photo.begin("test.pwg",3) == Result::invalid);
    assert(photo.begin("test.pwg",5) == Result::ok && photo.append(nullptr,photo.limit+1) == Result::tooLarge);
    assert(!fs::exists(partial));
    assert(ippQueue::begin("Natif","image/pwg-raster") == Result::ok);
    assert(photo.begin("test.pwg",4) == Result::busy);
    photo.abort(); // Must leave the independent native IPP upload intact.
    assert(ippQueue::receiving() && fs::exists(partial));
    assert(ippQueue::append(valid.data(),valid.size()) == Result::ok && ippQueue::commit(id) == Result::ok);
    assert(photo.begin("test.pwg",4) == Result::ok && ippQueue::begin("Natif","image/pwg-raster") == Result::busy);
    assert(photo.append(valid.data(),1500) == Result::ok);
    photo.abort();
    assert(!ippQueue::receiving() && !fs::exists(partial) && ippQueue::list().size() == jobs+1);
    freeSpace = 0;
    assert(photo.begin("test.pwg",5) == Result::full);
    freeSpace = 1024 * 1024;
    raws = ippQueue::maxJobs - ippQueue::list().size();
    assert(photo.begin("test.pwg",5) == Result::full && !fs::exists(partial));
    if (argc == 2) { // Optional PWG emitted by the browser or a CUPS fixture.
        raws = 0;
        std::ifstream input(argv[1],std::ios::binary);
        assert(input);
        const Bytes bytes(std::istreambuf_iterator<char>{input}, {});
        assert(receive(bytes,1436,5,bytes.size()) == Result::ok);
        ippQueue::Work work;
        assert(ippQueue::describeWork(id,work) == Result::ok && work.size == bytes.size());
        std::ifstream record(work.path,std::ios::binary);
        record.seekg(work.offset);
        Bytes actual(work.size);
        record.read(reinterpret_cast<char*>(actual.data()),actual.size());
        assert(record && actual == bytes);
    }
    fs::remove_all(directory);
}
