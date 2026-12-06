#pragma once
#include "Arduino.h"

constexpr int WIFI_STA = 1;
enum { ARDUINO_EVENT_WIFI_STA_START, ARDUINO_EVENT_WIFI_STA_CONNECTED,
       ARDUINO_EVENT_WIFI_STA_DISCONNECTED, ARDUINO_EVENT_WIFI_STA_GOT_IP };
enum { WIFI_REASON_ASSOC_LEAVE = 8, WIFI_REASON_NO_AP_FOUND = 201, WIFI_REASON_AUTH_FAIL = 202,
       WIFI_REASON_HANDSHAKE_TIMEOUT = 204 };
struct arduino_event_t {
    int event_id;
    struct { struct { uint8_t reason; } wifi_sta_disconnected; } event_info;
};
struct FakeAddress {
    unsigned value;
    operator uint32_t() const { return value; }
    String toString() const { return value ? "192.0.2.52" : "0.0.0.0"; }
};

struct FakeStation {
    bool running = false, joining = false, linked = false, hasLease = false;
    bool rejectNext = false;
    unsigned cachedIP = 0;
    int stops = 0, rejectedWhileJoining = 0;
    std::string ssid, password;
    void (*callback)(arduino_event_t*) = nullptr;

    void event(int id, uint8_t reason = 0) {
        arduino_event_t notification{id, {{reason}}};
        callback(&notification);
    }
    bool begin(bool autoJoin) {
        if (autoJoin) return false;
        running = true;
        event(ARDUINO_EVENT_WIFI_STA_START);
        return true;
    }
    bool end() {
        ++stops;
        running = joining = linked = hasLease = false;
        // Old cached values and application-queue events can outlive a session.
        return true;
    }
    bool connect(const char* name, const char* key) {
        if (joining) {
            ++rejectedWhileJoining;  // esp_wifi_set_config during ongoing association.
            return false;
        }
        if (rejectNext) {
            rejectNext = false;
            return false;
        }
        ssid = name;
        password = key;
        joining = true;
        return true;
    }
    bool connected() { return linked; }
    bool hasIP() { return hasLease; }
    void associate() {
        linked = true;
        joining = false;
        event(ARDUINO_EVENT_WIFI_STA_CONNECTED);
    }
    void acquireLease() {
        hasLease = true;
        cachedIP = 1;
        event(ARDUINO_EVENT_WIFI_STA_GOT_IP);
    }
    void loseLink(uint8_t reason) {
        linked = hasLease = joining = false;
        event(ARDUINO_EVENT_WIFI_STA_DISCONNECTED, reason);
    }
};
struct FakeWiFi {
    FakeStation STA;
    int getMode() { return STA.running ? WIFI_STA : 0; }
    FakeAddress localIP() { return {STA.cachedIP}; }
    String SSID() { return STA.ssid; }
    int RSSI() { return -57; }
    int channel() { return 6; }
    void onEvent(void (*handler)(arduino_event_t*)) { STA.callback = handler; }
    void persistent(bool) {}
    void setAutoReconnect(bool) {}
};
inline FakeWiFi WiFi;
