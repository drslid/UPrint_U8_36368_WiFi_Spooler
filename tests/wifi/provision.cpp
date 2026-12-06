// Host regression test. Link with firmware/U8Spooler/wired_wifi.cpp and use the
// tests/wifi/stubs and ArduinoJson 7.4.2 src directories as C++17 include paths.
#include "Preferences.h"
#include "WiFi.h"
#include "../../firmware/U8Spooler/wired_wifi.h"
#include <cassert>
#include <cstdio>

static std::string events;
void logSpoolerEvent(const String& text) { events += text + "\n"; }

namespace {
void feed(const std::string& data) {
    Serial.input += data;
    while (Serial.available()) wiredWifi::poll();
}

void wifi(const char* id, const char* ssid, const char* password) {
    JsonDocument request;
    request["op"] = "wifi";
    request["id"] = id;
    request["ssid"] = ssid;
    request["password"] = password;
    std::string json;
    serializeJson(request, json);
    feed("U8 " + json + "\n");
}

JsonDocument response(const char* id, const char* code = nullptr) {
    assert(Serial.output.compare(0, 3, "U8 ") == 0);
    assert(Serial.output.find('\n') == Serial.output.size() - 1);
    assert(Serial.output.find("\"password\"") == std::string::npos);
    assert(Serial.output.find("fixture-key") == std::string::npos);
    JsonDocument result;
    assert(!deserializeJson(result, Serial.output.substr(3)));
    Serial.output.clear();
    assert(result["id"] == id && result["device"] == "uprint-u8-c6");
    assert(result["ok"] == (code == nullptr));
    if (code) assert(result["code"] == code && result["error"].is<const char*>());
    return result;
}

void expire() {
    clockMs += 20001;
    wiredWifi::poll();
}

JsonDocument network() {
    JsonDocument doc;
    wiredWifi::describe(doc.to<JsonObject>());
    std::string serialized;
    serializeJson(doc, serialized);
    assert(serialized.find("fixture-key") == std::string::npos);
    return doc;
}

void web(const char* ssid, const char* mode, const char* password, int expected, const char* reason = nullptr) {
    JsonDocument doc;
    doc["ssid"] = ssid;
    doc["mode"] = mode;
    if (password) doc["password"] = password;
    const char *code, *message;
    assert(wiredWifi::requestChange(doc.as<JsonObjectConst>(), code, message) == expected);
    assert(reason ? code && strcmp(reason, code) == 0 && message : !code && !message);
    assert(Serial.output.empty());
}

void webTests() {
    auto& sta = WiFi.STA;
    sta.associate();
    sta.acquireLease();
    const auto previous = Preferences::profile;
    int stops = sta.stops, writes = Preferences::writes;
    assert(network()["configured"] == true && network()["savedProtected"] == true);
    web("Réseau", "keep", nullptr, 200);
    web("Réseau", "replace", "fixture-key-rotated", 200);
    assert(sta.stops == stops && Preferences::writes == writes);
    assert(!wiredWifi::changing() && network()["changeState"] == "saved");

    web("Other", "keep", nullptr, 400, "no_saved_profile");
    web("Réseau", "keep", "fixture-key-wrong", 400, "invalid_password");
    web("Other", "open", "fixture-key-wrong", 400, "invalid_password");
    web("Other", "replace", "", 400, "invalid_password");
    web("Other", "replace", "1234567", 400, "invalid_password");
    web("Other", "replace", std::string(64, 'z').c_str(), 400, "invalid_password");
    web("Other", "replace", std::string(65, '1').c_str(), 400, "invalid_password");
    web("Other", "unknown", nullptr, 400, "invalid_mode");
    web("ééééééééééééééééé", "open", nullptr, 400, "invalid_ssid");
    assert(sta.stops == stops && !wiredWifi::changing());

    web("Other", "replace", "fixture-key-new", 202);
    assert(wiredWifi::changing() && network()["changeState"] == "pending");
    assert(network()["targetSsid"] == "Other" && network()["currentSsid"] == "Réseau");
    web("Other", "open", nullptr, 409, "busy");
    wifi("while-web", "Other", "");
    response("while-web", "busy");
    wiredWifi::poll();
    clockMs += 749;
    wiredWifi::poll();
    assert(sta.stops == stops && sta.linked);
    clockMs += 1;
    wiredWifi::poll();
    assert(sta.stops == stops + 1 && sta.password == "fixture-key-new");
    assert(wiredWifi::changing() && network()["changeState"] == "connecting");
    sta.associate();
    wiredWifi::poll();
    assert(network()["ip"] == "" && network()["currentSsid"] == "Other");
    assert(network()["savedSsid"] == "Réseau" && Preferences::profile == previous);
    expire();
    assert(!wiredWifi::changing() && network()["changeState"] == "failed");
    assert(network()["changeError"] == "wifi_dhcp_timeout" && Preferences::writes == writes);
    assert(sta.joining && sta.ssid == "Réseau" && sta.password == "fixture-key-rotated");

    web("Other", "open", nullptr, 202);
    clockMs += 751;
    wiredWifi::poll();
    sta.associate();
    sta.acquireLease();
    Preferences::canWrite = false;
    wiredWifi::poll();
    assert(network()["changeError"] == "save_failed" && Preferences::profile == previous);
    assert(sta.joining && sta.ssid == "Réseau");
    Preferences::canWrite = true;

    web("Public", "open", nullptr, 202);
    clockMs += 751;
    wiredWifi::poll();
    sta.associate();
    sta.acquireLease();
    wiredWifi::poll();
    auto open = network();
    assert(open["changeState"] == "saved" && open["changeError"] == "");
    assert(open["savedSsid"] == "Public" && open["savedProtected"] == false);
    assert(open["currentSsid"] == "Public" && open["ip"] == "192.0.2.52");
    assert(open["channel"] == 6 && open["rssi"] == -57);
    stops = sta.stops;
    writes = Preferences::writes;
    web("Public", "keep", nullptr, 200);
    assert(stops == sta.stops && Preferences::writes == writes);
    sta.loseLink(WIFI_REASON_ASSOC_LEAVE);
    web("Public", "keep", nullptr, 202);
    clockMs += 751;
    wiredWifi::poll();
    assert(sta.joining && sta.password.empty() && sta.ssid == "Public");
    sta.associate();
    sta.acquireLease();
    wiredWifi::poll();
    assert(network()["changeState"] == "saved" && Preferences::writes == writes);

    const char* maxSsid = "éééééééééééééééé";  // 32 UTF-8 bytes.
    const std::string maxKey(64, 'a');
    wifi("changing-from-serial", maxSsid, maxKey.c_str());
    web("Public", "keep", nullptr, 409, "busy");
    assert(sta.ssid == maxSsid && sta.password == maxKey);
    sta.associate();
    sta.acquireLease();
    wiredWifi::poll();
    response("changing-from-serial");
    assert(network()["savedSsid"] == maxSsid && network()["savedProtected"] == true);
    assert(events.find("fixture-key") == std::string::npos && events.find(maxKey) == std::string::npos);
}
}

int main() {
    auto& sta = WiFi.STA;
    wiredWifi::begin();
    feed("U8 {\"op\":\"status\",");
    assert(Serial.output.empty());
    feed("\"id\":\"initial\"}\n");
    auto initial = response("initial");
    assert(initial["connected"] == false && initial["ssid"] == "" && initial["ip"] == "");
    wifi("invalid", "", "");
    response("invalid", "invalid_ssid");
    wifi("short", "Network", "short");
    response("short", "invalid_password");
    wifi("setup", "Réseau", "fixture-key-original");
    wifi("setup", "Réseau", "fixture-key-original");
    assert(Serial.output.empty() && Preferences::profile.empty());
    wifi("other-request", "Other", "");
    response("other-request", "busy");
    sta.associate();
    wiredWifi::poll();
    assert(Serial.output.empty());
    sta.acquireLease();
    wiredWifi::poll();
    auto result = response("setup");
    assert(result["connected"] == true && result["ssid"] == "Réseau" && result["ip"] == "192.0.2.52");
    auto original = Preferences::profile;
    assert(!original.empty() && Preferences::writes == 1);

    int stops = sta.stops;
    wifi("same", "Réseau", "fixture-key-original");
    response("same");
    assert(sta.stops == stops && Preferences::writes == 1);
    wifi("wrong", "Réseau", "fixture-key-wrong");
    assert(sta.stops == stops + 1 && sta.joining && !sta.linked);
    assert(sta.ssid == "Réseau" && sta.cachedIP && !sta.hasLease);
    sta.event(ARDUINO_EVENT_WIFI_STA_GOT_IP);  // Queued event from the previous session.
    wiredWifi::poll();
    assert(Serial.output.empty());
    sta.loseLink(WIFI_REASON_AUTH_FAIL);
    expire();
    response("wrong", "wifi_auth_failed");
    assert(sta.joining && sta.password == "fixture-key-original" && Preferences::profile == original);

    // Replace a saved profile's pending background join before it has associated.
    wifi("dhcp", "Other", "");
    assert(sta.joining && sta.ssid == "Other" && sta.rejectedWhileJoining == 0);
    sta.associate();
    sta.event(ARDUINO_EVENT_WIFI_STA_GOT_IP);
    wiredWifi::poll();
    assert(Serial.output.empty() && !sta.hasLease);
    expire();
    response("dhcp", "wifi_dhcp_timeout");
    assert(sta.joining && sta.ssid == "Réseau" && Preferences::profile == original);
    wifi("missing", "Unknown", "");
    sta.loseLink(WIFI_REASON_NO_AP_FOUND);
    expire();
    response("missing", "wifi_not_found");
    wifi("ambiguous", "Réseau", "fixture-key-other");
    sta.loseLink(WIFI_REASON_HANDSHAKE_TIMEOUT);
    expire();
    response("ambiguous", "wifi_assoc_timeout");

    sta.rejectNext = true;
    wifi("start", "Other", "");
    response("start", "wifi_start_failed");
    assert(sta.joining && sta.ssid == "Réseau");
    wifi("storage", "Other", "");
    sta.associate();
    sta.acquireLease();
    Preferences::canWrite = false;
    wiredWifi::poll();
    response("storage", "save_failed");
    Preferences::canWrite = true;
    assert(sta.joining && sta.password == "fixture-key-original" && Preferences::profile == original);

    // An identical profile while offline still requires a fresh link and lease.
    wifi("offline-same", "Réseau", "fixture-key-original");
    assert(Serial.output.empty());
    sta.associate();
    sta.acquireLease();
    wiredWifi::poll();
    response("offline-same");
    assert(Preferences::writes == 2);  // Only original save and failed new save.
    wifi("rotate", "Réseau", "fixture-key-rotated");
    assert(Serial.output.empty());
    sta.associate();
    sta.acquireLease();
    wiredWifi::poll();
    response("rotate");
    assert(Preferences::profile != original && Preferences::writes == 3);

    wiredWifi::begin();
    assert(sta.joining && sta.ssid == "Réseau" && sta.password == "fixture-key-rotated");
    sta.loseLink(WIFI_REASON_ASSOC_LEAVE);
    clockMs += 30001;
    wiredWifi::poll();
    assert(sta.joining && sta.ssid == "Réseau" && sta.rejectedWhileJoining == 0);
    webTests();
    Preferences::canOpen = false;
    wiredWifi::begin();
    wifi("no-store", "Network", "");
    response("no-store", "storage_unavailable");
    web("Network", "open", nullptr, 503, "storage_unavailable");
    feed("U8 " + std::string(1100, 'x') + "\n");
    response("", "invalid_request");
    puts("OK: serial and web provisioning, delayed switch, credentials, mutual exclusion, DHCP and rollback");
}
