#pragma once
#include <cassert>
#include "ble_errors.h"
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>
inline std::vector<uint8_t> attBytes;
inline std::function<void()> duringWrite;
inline bool sendAA = true;
inline bool commandProperty = false;
inline std::function<void(size_t, bool)> observeWrite;
inline unsigned disconnectCount = 0;
inline uint32_t mtuTest = 247, writes = 0, failAt = 0;
struct ble_addr_t {
    uint8_t type{}, val[6]{};
};
constexpr uint8_t BLE_ADDR_PUBLIC = 0, BLE_ADDR_RANDOM = 1;
struct NimBLEAddress {
    ble_addr_t native{};
    NimBLEAddress() = default;
    explicit NimBLEAddress(ble_addr_t value) : native(value) {}
    std::string toString() const {
        char c[18];
        snprintf(c, sizeof(c), "%02x:%02x:%02x:%02x:%02x:%02x", native.val[5], native.val[4], native.val[3],
                 native.val[2], native.val[1], native.val[0]);
        return c;
    }
    uint8_t getType() const { return native.type; }
    bool isPublic() const { return native.type == BLE_ADDR_PUBLIC; }
    bool isStatic() const { return native.type == BLE_ADDR_RANDOM && (native.val[5] & 0xc0) == 0xc0; }
    const ble_addr_t* getBase() const { return &native; }
    bool operator==(const NimBLEAddress& other) const {
        return native.type == other.native.type && !memcmp(native.val, other.native.val, 6);
    }
    bool operator!=(const NimBLEAddress& other) const { return !(*this == other); }
};
inline const NimBLEAddress printerAddress(ble_addr_t{BLE_ADDR_RANDOM, {0x55, 0x44, 0x33, 0x22, 0x11, 0xce}});
struct NimBLEUUID {
    uint16_t value;
    explicit NimBLEUUID(uint16_t v) : value(v) {}
    bool operator==(const NimBLEUUID& b) const { return value == b.value; }
};
struct NimBLEAdvertisedDevice {
    std::string name = "U8_1234_LE";
    NimBLEAddress address = printerAddress;
    int rssi = -57;
    bool connectable = true;
    bool isConnectable() const { return connectable; }
    bool isAdvertisingService(const NimBLEUUID&) const { return false; }
    std::string getName() const { return name; }
    const NimBLEAddress& getAddress() const { return address; }
    int getRSSI() const { return rssi; }
};
inline std::vector<NimBLEAdvertisedDevice> discoveries(1);
struct Results {
    int getCount() const { return int(discoveries.size()); }
    const NimBLEAdvertisedDevice* getDevice(int i) const { return &discoveries.at(i); }
};
using NimBLEScanResults = Results;
struct NimBLEScanCallbacks {
    virtual ~NimBLEScanCallbacks() = default;
    virtual void onScanEnd(const NimBLEScanResults&, int) {}
};
inline NimBLEScanCallbacks* scanStatusCallback = nullptr;
struct FakeScan {
    bool active = false, reject = false;
    unsigned stops = 0;
    bool isScanning() const { return active; }
    bool start(uint32_t, bool = false, bool = true) { return active = !reject; }
    bool stop() { active = false; ++stops; return true; }
    void finish() { active = false; scanStatusCallback->onScanEnd(Results{}, 0); }
    Results getResults() const { return {}; }
    void setScanCallbacks(NimBLEScanCallbacks* cb, bool duplicates) {
        assert(!duplicates);
        scanStatusCallback = cb;
    }
    void clearResults() {}
    Results getResults(int) {
        Results out;
        if (scanStatusCallback)
            scanStatusCallback->onScanEnd(out, 0);
        return out;
    }
    void setActiveScan(bool) {}
    void setInterval(int) {}
    void setWindow(int) {}
};
struct NimBLERemoteDescriptor {
    uint16_t handle = 0;
    uint16_t getHandle() const { return handle; }
};
struct NimBLERemoteCharacteristic {
    using Callback = std::function<void(NimBLERemoteCharacteristic*, uint8_t*, size_t, bool)>;
    uint16_t id;
    NimBLEUUID getUUID() const { return NimBLEUUID(id); }
    uint16_t getHandle() const { return uint16_t(0x11 + 3 * (id - 0xff01)); }
    Callback callback;
    bool canWrite() { return id == 0xff02; }
    bool canWriteNoResponse() { return id == 0xff02 && commandProperty; }
    bool canNotify() { return id == 0xff01 || id == 0xff03; }
    NimBLERemoteDescriptor* getDescriptor(NimBLEUUID uuid) {
        static NimBLERemoteDescriptor d;
        d.handle = getHandle() + 1;
        return uuid.value == 0x2902 && canNotify() ? &d : nullptr;
    }
    bool subscribe(bool notify, Callback cb, bool withResponse) {
        assert(notify && withResponse && canNotify());
        callback = cb;
        return true;
    }
    bool writeValue(const uint8_t* data, size_t n, bool withResponse);
};
inline NimBLERemoteCharacteristic ff01{0xff01, {}}, ff02{0xff02, {}}, ff03{0xff03, {}};
inline bool NimBLERemoteCharacteristic::writeValue(const uint8_t* data, size_t n, bool withResponse) {
    assert(id == 0xff02 && (withResponse || commandProperty) && n && n <= mtuTest - 3);
    if (observeWrite) observeWrite(n, withResponse);
    ++writes;
    if (duringWrite)
        duringWrite();
    if (failAt && writes == failAt)
        return false;
    attBytes.insert(attBytes.end(), data, data + n);
    if (sendAA && attBytes.size() % 470291 == 0) {
        uint8_t aa = 0xaa;
        assert(ff01.callback);
        ff01.callback(&ff01, &aa, 1, true);
    }
    return true;
}
struct NimBLERemoteService {
    uint16_t getStartHandle() const { return 15; }
    uint16_t getEndHandle() const { return 25; }

    NimBLEUUID getUUID() const { return NimBLEUUID(0xff00); }
    std::vector<NimBLERemoteCharacteristic*> getCharacteristics(bool refresh) {
        assert(refresh);
        return {&ff01, &ff02, &ff03};
    }
    NimBLERemoteCharacteristic* getCharacteristic(NimBLEUUID u) {
        return u.value == 0xff01 ? &ff01 : u.value == 0xff02 ? &ff02 : u.value == 0xff03 ? &ff03 : nullptr;
    }
};
struct NimBLEClient;
struct NimBLEClientCallbacks {
    virtual ~NimBLEClientCallbacks() = default;
    virtual void onDisconnect(NimBLEClient*, int) {}
    virtual void onMTUChange(NimBLEClient*, uint16_t) {}
};
inline NimBLEClientCallbacks* statusCallback = nullptr;
inline std::function<void()> duringConnect;
inline bool refuseConnect = false;
struct NimBLEClient {
    struct Info {
        uint16_t getConnInterval() const { return 12; }
        uint16_t getConnTimeout() const { return 800; }
    };
    Info getConnInfo() const { return {}; }
    bool setDataLen(uint16_t n) { assert(n == 251); return true; }
    void setClientCallbacks(NimBLEClientCallbacks* cb, bool remove) {
        assert(!remove);
        statusCallback = cb;
    }
    int getLastError() const { return isConnected() ? 0 : 13; }

    bool connected = false;
    bool connect(const NimBLEAddress& address) {
        assert(!connected);
        if (duringConnect) duringConnect();
        return connected = !refuseConnect && (address == printerAddress);
    }
    void disconnect() {
        ++disconnectCount;
        connected = false;
    }
    bool isConnected() const { return connected; }
    uint16_t getMTU() const { return mtuTest; }
    int getRssi() const { return connected ? -57 : 0; }
    void setConnectionParams(int, int, int, int) {}
    void setConnectTimeout(int) {}
    std::vector<NimBLERemoteService*> getServices(bool refresh) {
        assert(refresh);
        static NimBLERemoteService svc;
        return {&svc};
    }
};
struct NimBLEDevice {
    static FakeScan* getScan() {
        static FakeScan scan;
        return &scan;
    }
    static bool init(const char*) { return true; }
    static NimBLEClient* createClient() {
        static NimBLEClient client;
        return &client;
    }
    static void setMTU(int) {}
};
