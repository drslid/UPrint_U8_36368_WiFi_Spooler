// Build with the same flags and firmware sources as test_stop.cpp.
#include "Arduino.h"
#include "NimBLEDevice.h"
#include "ble_printer.h"
#include "raster_convert.h"
#include "u8_a4.h"
#include <unistd.h>

namespace {
using namespace blePrinter;
struct Done {};
Inventory snapshot;
std::string logLines() {
    char line[traceCapacity];
    std::string text;
    while (takeTrace(line, sizeof(line))) { text += line; text += '\n'; }
    return text;
}
}

int main(int argc, char** argv) {
    using namespace blePrinter;
    readInventory(snapshot);
    assert(!snapshot.available && !strcmp(snapshot.status, "idle"));
    assert(requestScan() == ScanRequest::unavailable);
    if (argc == 2) {
        // A saved address triggers a direct connection before any advertisement has been collected.
        begin();
        assert(selectPrinter("U8_1234_LE", printerAddress.toString().c_str(), BLE_ADDR_RANDOM));
        refuseConnect = !strcmp(argv[1], "direct-fails");
        unsigned calls = 0;
        duringConnect = [&] {
            ++calls;
            assert(phase() == Phase::connecting && requestScan() == ScanRequest::accepted);
        };
        auto* scan = NimBLEDevice::getScan();
        delayHook = [&](unsigned) { if (scan->active) scan->finish(); };
        idle = [&] {
            readInventory(snapshot);
            assert(calls == 1 && !disconnectCount);
            if (!snapshot.available) {
                assert(!refuseConnect && phase() == Phase::ready && !strcmp(snapshot.status, "requested"));
                return;
            }
            assert(!strcmp(snapshot.status, "complete") && snapshot.count == 1);
            assert(snapshot.devices[0].selected && snapshot.devices[0].probableU8);
            throw Done{};
        };
        try { runWorker(nullptr); assert(false); } catch (const Done&) {}
        puts("Fresh inventory after request during direct connection passed");
        return 0;
    }
    discoveries.front().rssi = -97; // Keep a weak U8 when stronger third-party advertisements fill the list.
    for (unsigned i = 1; i < inventoryCapacity + 7; ++i) {
        NimBLEAdvertisedDevice other;
        other.address.native.val[0] = uint8_t(i);
        other.name = "Private peripheral " + std::to_string(i);
        other.rssi = -20 - int(i);
        discoveries.push_back(other);
    }
    char path[] = "/tmp/u8-inventory-XXXXXX";
    FILE* file = fdopen(mkstemp(path), "wb");
    assert(file && fwrite(u8::header, 1, sizeof(u8::header), file) == sizeof(u8::header));
    assert(!fseek(file, u8Raster::nativePageBytes - sizeof(u8::header) - sizeof(u8::trailer), SEEK_CUR));
    assert(fwrite(u8::trailer, 1, sizeof(u8::trailer), file) == sizeof(u8::trailer) && !fclose(file));
    Work print{15, 0, u8Raster::nativePageBytes, 0, false, {}};
    strlcpy(print.path, path, sizeof(print.path));
    unsigned step = 0;
    auto* scan = NimBLEDevice::getScan();
    idle = [&] {
        assert(phase() == Phase::ready && !disconnectCount);
        readInventory(snapshot);
        assert(snapshot.available);
        const auto log = logLines();
        assert(log.find("Private peripheral") == std::string::npos && log.find("U8_4567_LE") == std::string::npos);
        switch (step++) {
        case 0:
            assert(snapshot.total == discoveries.size() && snapshot.count == inventoryCapacity && snapshot.truncated);
            assert(snapshot.devices[0].probableU8 && snapshot.devices[0].selected);
            assert(snapshot.devices[0].addressType == BLE_ADDR_RANDOM);
            assert(!strcmp(snapshot.devices[0].address, printerAddress.toString().c_str()));
            assert(!strcmp(snapshot.status, "complete"));
            assert(snapshot.devices[1].rssi == -21);
            discoveries.resize(4);
            discoveries[0].address = NimBLEAddress(ble_addr_t{0,{1,2,3,4,5,6}});
            discoveries[0].name = std::string("Café\x01\xff\0hidden", 14);
            discoveries[0].rssi = -40;
            discoveries[0].connectable = false;
            discoveries[1].name = {};
            discoveries[2].name = "U8_4567_LE";
            discoveries[2].rssi = -97;
            discoveries[3].name = std::string(47,'X') + "界";
            assert(requestScan() == ScanRequest::accepted && requestScan() == ScanRequest::alreadyRunning);
            delayHook = [&](unsigned) {
                if (!scan->active) return;
                readInventory(snapshot);
                assert(!strcmp(snapshot.status, "scanning"));
                scan->finish();
            };
            break;
        case 1:
            assert(!strcmp(snapshot.status, "complete") && snapshot.count == 4 && snapshot.total == 4 && !snapshot.truncated);
            assert(snapshot.finishedAt > 0 && snapshot.devices[0].probableU8 && !snapshot.devices[0].selected);
            assert(snapshot.devices[1].name[0] == 0 && snapshot.devices[2].name == std::string(47,'X'));
            assert(snapshot.devices[3].rssi == -40 && snapshot.devices[3].addressType == 0 &&
                   !snapshot.devices[3].selected && !snapshot.devices[3].connectable);
            assert(!strcmp(snapshot.devices[3].name, "Café?"));
            assert(requestScan() == ScanRequest::accepted);
            delayHook = [&](unsigned) {
                if (!scan->active) return;
                assert(start(print) && requestScan() == ScanRequest::busy);
            };
            duringWrite = [&] { assert(!scan->active && requestScan() == ScanRequest::busy); };
            break;
        case 2: {
            Completion result{};
            assert(take(result) && result.id == print.id && result.outcome == Outcome::transmitted);
            assert(!strcmp(snapshot.status, "preempted") && snapshot.count == 4 && scan->stops == 1);
            scan->reject = true;
            assert(requestScan() == ScanRequest::accepted);
            break;
        }
        case 3:
            assert(!strcmp(snapshot.status, "failed") && snapshot.count == 4);
            throw Done{};
        default: assert(false);
        }
    };
    begin();
    try { runWorker(nullptr); assert(false); } catch (const Done&) {}
    unlink(path);
    puts("BLE inventory, privacy, connected scan, job preemption and refusal passed");
}
