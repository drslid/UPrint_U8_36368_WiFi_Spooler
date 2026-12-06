// Linux, from the repository root:
// c++ -std=c++17 -Wall -Wextra -Werror -Itests/ble/stubs -Ifirmware/U8Spooler -Ifirmware/driver tests/ble/test_stop.cpp firmware/U8Spooler/{ble_printer,raster_convert}.cpp -o /tmp/u8-stop && /tmp/u8-stop
#include "Arduino.h"
#include "NimBLEDevice.h"
#include "ble_printer.h"
#include "raster_convert.h"
#include "u8_a4.h"
#include <unistd.h>

namespace {
using namespace blePrinter;
constexpr auto page = u8Raster::nativePageBytes;
enum class Step { beforeWorker, inWrite, betweenPages, lateStop, missingAA, finalWait,
                  failedWrite, wrongId, lostBetweenPages };
struct Case { Step step; uint32_t length, acknowledged; Outcome outcome; };
constexpr Case cases[] = {
    {Step::beforeWorker, page, 0, Outcome::interrupted},
    {Step::inWrite, page, 180, Outcome::interrupted},
    {Step::betweenPages, page * 2, page, Outcome::interrupted},
    {Step::lateStop, page, page, Outcome::transmitted},
    {Step::missingAA, page, page, Outcome::unconfirmed},
    {Step::finalWait, page, page, Outcome::transmitted},
    {Step::failedWrite, page, 0, Outcome::interrupted},
    {Step::wrongId, page, page, Outcome::transmitted},
    {Step::lostBetweenPages, page * 2, page, Outcome::interrupted},
};
struct Done {};
std::string readTrace() {
    char line[traceCapacity];
    std::string joined;
    while (takeTrace(line, sizeof(line))) { joined += line; joined += '\n'; }
    return joined;
}
}

int main() {
    using namespace blePrinter;
    char path[] = "/tmp/u8-stop-XXXXXX";
    FILE* file = fdopen(mkstemp(path), "wb");
    assert(file);
    for (unsigned i = 0; i < 2; ++i) {
        assert(fwrite(u8::header, 1, sizeof(u8::header), file) == sizeof(u8::header));
        assert(!fseek(file, page - sizeof(u8::header) - sizeof(u8::trailer), SEEK_CUR));
        assert(fwrite(u8::trailer, 1, sizeof(u8::trailer), file) == sizeof(u8::trailer));
    }
    assert(!fclose(file));
    begin();
    size_t index = 0;
    uint32_t id = 0;
    bool hookCalled = false;
    idle = [&] {
        if (index != std::size(cases)) assert(phase() == Phase::ready);
        const std::string log = readTrace();
        if (index) {
            const auto& prior = cases[index - 1];
            Completion result{};
            assert(!requestStop(id));
            assert(take(result) && result.id == id && result.outcome == prior.outcome);
            assert(bytesSent() == prior.acknowledged && attBytes.size() == prior.acknowledged);
            assert(disconnectCount == unsigned(prior.step == Step::lostBetweenPages));
            assert(!requestStop(id));
            if (prior.step != Step::failedWrite) assert(hookCalled);
            if (prior.outcome == Outcome::transmitted) assert(log.find("FF01 fin AA=1") != std::string::npos);
            if (prior.outcome == Outcome::unconfirmed) assert(log.find("FF01 fin AA=0") != std::string::npos);
        } else {
            uint8_t ok[] = {'O','K'}, flow[] = {2,100,0};
            assert(ff01.callback && ff03.callback);
            for (int i = 0; i < 1000; ++i) {
                ff01.callback(&ff01, ok, sizeof(ok), true);
                ff03.callback(&ff03, flow, sizeof(flow), true);
            }
            const auto notifications = readTrace();
            assert(notifications.find(" ms FF01 notification taille=2 debut=4F 4B") != std::string::npos);
            assert(notifications.find(" ms FF03 notification taille=3 debut=02 64 00") != std::string::npos);
            assert(notifications.find("sature") == std::string::npos);
        }
        if (index == std::size(cases)) throw Done{};
        const auto test = cases[index++];
        id += 1;
        attBytes.clear(); writes = 0; failAt = test.step == Step::failedWrite ? 1 : 0;
        sendAA = test.step != Step::missingAA && test.step != Step::finalWait &&
                 test.step != Step::betweenPages && test.step != Step::lostBetweenPages;
        hookCalled = false;
        Work job{id, 0, test.length, 0, false, {}};
        strlcpy(job.path, path, sizeof(job.path));
        assert(start(job) && !start(job));
        if (test.step == Step::beforeWorker) { assert(requestStop(id)); hookCalled = true; }
        duringWrite = [&, test] {
            if (test.step == Step::missingAA && writes == 1) {
                uint8_t priorEnd = 0xaa;  // A stale AA before the final write cannot confirm that page.
                ff01.callback(&ff01, &priorEnd, 1, true);
            }
            if (test.step == Step::inWrite && writes == 1) { assert(requestStop(id)); hookCalled = true; }
            if (test.step == Step::lateStop && attBytes.size() + 180 >= page) {
                assert(!requestStop(id)); hookCalled = true;
            }
            if (test.step == Step::wrongId && writes == 1) {
                assert(!requestStop(id - 1) && !requestStop(id + 1)); hookCalled = true;
            }
        };
        delayHook = [&, test](unsigned ticks) {
            if (ticks != 20 || hookCalled) return;
            if (test.step == Step::betweenPages) { assert(requestStop(id)); hookCalled = true; }
            if (test.step == Step::lostBetweenPages) {
                NimBLEDevice::createClient()->disconnect(); hookCalled = true;
            }
            if (test.step == Step::finalWait || test.step == Step::missingAA) {
                assert(!requestStop(id));
                if (test.step == Step::finalWait) { uint8_t aa = 0xaa; ff01.callback(&ff01, &aa, 1, true); }
                hookCalled = true;
            }
        };
    };
    try { runWorker(nullptr); assert(false); } catch (const Done&) {}
    unlink(path);
    puts("9 BLE stop, notification and completion scenarios passed");
}
