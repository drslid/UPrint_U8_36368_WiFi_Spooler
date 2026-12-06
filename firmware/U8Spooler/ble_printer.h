#pragma once
#include <cstddef>
#include <cstdint>

namespace blePrinter {
enum class Phase { starting, scanning, missing, ambiguous, connecting, connectFailed, incompatible, ready, rendering, sending, offline };
enum class Outcome { transmitted, error, interrupted, unconfirmed };
struct Work {
    uint32_t id, offset, length, renderBudget;
    bool raster;
    char path[80];
    bool photoQuality = false;
};
struct Completion {
    uint32_t id;
    Outcome outcome;
    const char* message;
};
void begin();
bool ready();
Phase phase();
const char* description();
bool start(const Work& work);
// Stops future writes. Once the final ATT write is in flight, its result and FF01 determine completion.
bool requestStop(uint32_t id);
bool take(Completion& result);
constexpr size_t traceCapacity = 160;
bool takeTrace(char* dst, size_t capacity);
uint32_t bytesSent();
uint32_t bytesSubmitted();  // Accepted locally by the BLE stack. Commands without ATT response are included.
bool creditMode();
uint32_t renderGeneration(); // Odd while the temporary page is being unlinked; even between unlinks.
uint32_t bytesTotal();
uint16_t mtu();
bool validName(const char* name);
bool validAddress(const char* address, uint8_t addressType);
bool selectPrinter(const char* name, const char* address = nullptr, uint8_t addressType = 0);
struct Discovery {
    char selected[16]{};
    char names[8][16]{};
    unsigned count = 0;
    unsigned matchedNameBytes = 0;
    const char* source = "none";
    const char* lastResult = "not-run";
    const char* addressResult = "not-run";
    unsigned scanDevices{}, scanU8{}, u8NameBytes{};
    char u8SuffixHex[17]{};
    int rssi = 127;
};
Discovery discovery();
constexpr size_t inventoryCapacity = 48;
struct SeenDevice {
    char name[49]{}, address[18]{};
    uint8_t addressType{};
    int rssi{};
    bool connectable{}, probableU8{}, selected{};
};
struct Inventory {
    SeenDevice devices[inventoryCapacity]{};
    unsigned count{}, total{};
    uint32_t finishedAt{};
    bool available{}, truncated{};
    const char* status = "idle";
};
void readInventory(Inventory& out);
enum class ScanRequest { accepted, alreadyRunning, busy, unavailable };
ScanRequest requestScan();
struct GattReport {
    const char* detail = nullptr;
    unsigned services = 0, characteristics = 0;
    uint16_t rx = 0, tx = 0, flow = 0;
};
GattReport lastGatt();
}
