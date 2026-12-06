// Build with the flags/sources in test_stop.cpp and run each scenario below in a fresh process.
#include "Arduino.h"
#include "NimBLEDevice.h"
#include "ble_printer.h"
#include "raster_convert.h"
#include "u8_a4.h"
#include <unistd.h>

namespace {
using namespace blePrinter;
struct Done {};
void notify(NimBLERemoteCharacteristic& channel, std::initializer_list<uint8_t> values) {
    std::vector<uint8_t> bytes(values);
    channel.callback(&channel, bytes.data(), bytes.size(), true);
}
}

int main(int argc, char** argv) {
    using namespace blePrinter;
    assert(argc == 2);
    const std::string scenario = argv[1];
    const bool fallback = scenario == "no-size" || scenario == "no-grant" || scenario == "no-command";
    const bool starved = scenario == "starved" || scenario == "stop" || scenario == "lost";
    const bool partial = starved || scenario == "rejected" || scenario == "two-pages";
    const bool missing = scenario == "missing" || scenario == "early";
    assert(fallback || partial || missing || scenario == "fast" || scenario == "late" || scenario == "mtu23");
    const uint32_t page = u8Raster::nativePageBytes;
    const uint32_t length = scenario == "two-pages" ? 2 * page : page;
    char path[] = "/tmp/u8-flow-XXXXXX";
    FILE* file = fdopen(mkstemp(path), "wb");
    assert(file);
    std::vector<uint8_t> original(length);
    for (uint32_t p = 0; p < length; p += page) {
        for (uint32_t i = 0; i < page; ++i) original[p+i] = uint8_t(i / 257 + i);
        memcpy(original.data() + p, u8::header, sizeof(u8::header));
        memcpy(original.data() + p + page - sizeof(u8::trailer), u8::trailer, sizeof(u8::trailer));
    }
    assert(fwrite(original.data(), 1, length, file) == length && !fclose(file));
    commandProperty = scenario != "no-command";
    mtuTest = scenario == "mtu23" ? 23 : 247;
    sendAA = !(missing || scenario == "late" || scenario == "two-pages");
    failAt = scenario == "rejected" ? 2 : 0;
    unsigned granted = 0, withoutResponse = 0, finalWait = 0;
    bool started = false, stopSent = false;
    auto grant = [&] { granted += 8; notify(ff03, {1,8}); };
    observeWrite = [&](size_t n, bool response) {
        assert(response == fallback);
        if (!response) {
            assert(n <= 100 && withoutResponse < granted);
            ++withoutResponse;
        }
        if (scenario == "early" && writes == 0) notify(ff01, {0xaa});
    };
    idle = [&] {
        if (!started) {
            notify(ff03, {2,0}); notify(ff03, {1,0}); // malformed messages never enable the fast path
            if (scenario != "no-size") notify(ff03, {2,100,0});
            if (scenario != "no-grant") grant();
            Work work{7,0,length,0,false,{}};
            strlcpy(work.path, path, sizeof(work.path));
            assert(start(work)); started = true;
            return;
        }
        Completion done{};
        assert(take(done));
        const uint32_t expected = starved ? 800 : scenario == "rejected" ? 100 : page;
        assert(attBytes.size() == expected && std::equal(attBytes.begin(), attBytes.end(), original.begin()));
        assert(bytesSubmitted() == expected && bytesSent() == (fallback ? expected : 0));
        assert(creditMode() == !fallback);
        assert(done.outcome == (partial ? Outcome::interrupted : missing ? Outcome::unconfirmed : Outcome::transmitted));
        if (scenario == "stop") assert(stopSent);
        if (scenario == "fast") assert(mockTime < 15000); // Fake radio, only time spent waiting for grants counts.
        throw Done{};
    };
    delayHook = [&](unsigned t) {
        if (!started || fallback) return;
        if (withoutResponse == granted && granted && attBytes.size() < page) {
            if (!starved) grant();
            else if (scenario == "stop" && !stopSent) { stopSent = requestStop(7); }
            else if (scenario == "lost") NimBLEDevice::createClient()->disconnect();
        }
        if (scenario == "late" && attBytes.size() == page && (finalWait += t) >= 5000) notify(ff01, {0xaa});
    };
    begin();
    try { runWorker(nullptr); assert(false); } catch (const Done&) {}
    unlink(path);
    printf("%s passed\n", argv[1]);
}
