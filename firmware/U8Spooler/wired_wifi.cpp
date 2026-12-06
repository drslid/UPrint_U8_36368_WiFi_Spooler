#include <Arduino.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <WiFi.h>
#include <atomic>
#include "wired_wifi.h"
#include "board_profile.h"
#include "spooler.h"

namespace {
constexpr unsigned long JOIN_TIMEOUT_MS = 20000;
constexpr unsigned long RECONNECT_MS = 30000;
constexpr unsigned long WEB_RESPONSE_GRACE_MS = 750;
struct Profile {
    char ssid[33];
    char password[65];
};
Preferences config;
bool configReady;
Profile saved{}, candidate{};
String requestId;
unsigned long lastAttempt;
unsigned long queuedAt;
enum class Change { idle, pending, connecting, saved, failed };
Change change = Change::idle;
const char* changeCode = "";
const char* changeMessage = "";
char targetSsid[33]{};
char frame[1025];
size_t received;
bool overflow;
std::atomic<uint8_t> lastDisconnectReason{0};

bool connected() {
    return WiFi.STA.connected() && WiFi.STA.hasIP() && uint32_t(WiFi.localIP()) != 0;
}

void reply(const String& id, const char* code = nullptr, const char* error = nullptr) {
    JsonDocument message;
    auto root = message.to<JsonObject>();
    root["id"] = id;
    root["device"] = U8_WROOM4 ? "uprint-u8-esp32" : "uprint-u8-c6";
    root["ok"] = code == nullptr;
    if (code) {
        root["code"] = code;
        root["error"] = error;
    }
    wiredWifi::describe(root);
    String line;
    serializeJson(message, line);
    Serial.print("U8 ");
    Serial.print(line);
    Serial.write('\n');
}

bool startJoin(const Profile& profile) {
    lastAttempt = millis();
    logSpoolerEvent("[Wi-Fi] Début de l’association au point d’accès.");
    // Arduino's disconnect(timeout) only waits for an established link. During
    // a scan/association, the previous join can still own the driver configuration.
    // Stop STA before replacing it; begin(false) starts a fresh, unassociated STA.
    if ((WiFi.getMode() & WIFI_STA) && !WiFi.STA.end()) return false;
    lastDisconnectReason.store(0);
    if (!WiFi.STA.begin(false)) return false;
    return WiFi.STA.connect(profile.ssid, profile.password);
}

bool sameProfile(const Profile& a, const Profile& b) {
    return strcmp(a.ssid, b.ssid) == 0 && strcmp(a.password, b.password) == 0;
}

void finishChange(const char* code = nullptr, const char* message = nullptr) {
    change = code ? Change::failed : Change::saved;
    changeCode = code ? code : "";
    changeMessage = message ? message : "";
    candidate = {};
    if (!requestId.isEmpty()) reply(requestId, code, message);
    requestId = "";
}

void restoreSaved(const char* code, const char* error) {
    if (saved.ssid[0]) startJoin(saved);
    else WiFi.STA.end();
    finishChange(code, error);
}

void beginCandidate() {
    change = Change::connecting;
    if (!startJoin(candidate))
        restoreSaved("wifi_start_failed", "Impossible de lancer la connexion Wi-Fi.");
}

void joinTimedOut() {
    if (WiFi.STA.connected() && WiFi.SSID() == candidate.ssid)
        return restoreSaved("wifi_dhcp_timeout", "Point d’accès associé, mais aucune adresse IPv4 reçue par DHCP.");
    switch (lastDisconnectReason.load()) {
    case WIFI_REASON_NO_AP_FOUND:
        return restoreSaved("wifi_not_found", "Le réseau Wi-Fi 2,4 GHz n’a pas été trouvé.");
    case WIFI_REASON_AUTH_FAIL:
        return restoreSaved("wifi_auth_failed", "L’authentification Wi-Fi a échoué.");
    default:
        return restoreSaved("wifi_assoc_timeout", "Association Wi-Fi inachevée dans le délai prévu.");
    }
}

void onStationEvent(arduino_event_t* event) {
    // Events run on another FreeRTOS task, in station event order. START begins a
    // new driver session. A deliberate disconnect must not replace a failure reason.
    if (event->event_id == ARDUINO_EVENT_WIFI_STA_START || event->event_id == ARDUINO_EVENT_WIFI_STA_CONNECTED)
        lastDisconnectReason.store(0);
    else if (event->event_id == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
        const uint8_t reason = event->event_info.wifi_sta_disconnected.reason;
        if (reason != WIFI_REASON_ASSOC_LEAVE) lastDisconnectReason.store(reason);
    }
}

bool textField(JsonVariantConst field, size_t maxBytes, bool allowEmpty = false) {
    const JsonString value = field.as<JsonString>();
    return !value.isNull() && (allowEmpty || value.size()) && value.size() <= maxBytes &&
           strlen(value.c_str()) == value.size();
}

// A serial request supplies the password explicitly (empty means open). A web
// request must specify how to handle the saved key. Both use the same transaction.
int stageChange(JsonObjectConst body, const String& serialId, const char*& code, const char*& message) {
    auto reject = [&](int status, const char* reason, const char* detail) {
        code = reason;
        message = detail;
        return status;
    };
    code = message = nullptr;
    if (wiredWifi::changing()) return reject(409, "busy", "Configuration Wi-Fi déjà en cours.");
    if (!configReady) return reject(503, "storage_unavailable", "Stockage des réglages Wi-Fi indisponible.");
    if (!textField(body["ssid"], 32)) return reject(400, "invalid_ssid", "SSID de longueur invalide.");

    const bool serial = !serialId.isEmpty();
    const bool hasPassword = !body["password"].isUnbound();
    if ((serial || hasPassword) && !textField(body["password"], 64, true))
        return reject(400, "invalid_password", "Mot de passe Wi-Fi invalide.");
    const char* password = hasPassword ? body["password"].as<const char*>() : "";
    const char* ssid = body["ssid"].as<const char*>();
    if (!serial) {
        if (!textField(body["mode"], 7)) return reject(400, "invalid_mode", "Mode de clé Wi-Fi invalide.");
        const char* mode = body["mode"].as<const char*>();
        if (strcmp(mode, "keep") == 0) {
            if (*password) return reject(400, "invalid_password", "La conservation du profil ne demande aucune clé.");
            if (strcmp(saved.ssid, ssid) != 0)
                return reject(400, "no_saved_profile", "Aucun profil enregistré pour ce réseau.");
            password = saved.password;
        } else if (strcmp(mode, "open") == 0) {
            if (*password) return reject(400, "invalid_password", "Un réseau ouvert ne prend aucune clé.");
        } else if (strcmp(mode, "replace") == 0) {
            if (!*password) return reject(400, "invalid_password", "Saisir une nouvelle clé Wi-Fi.");
        } else return reject(400, "invalid_mode", "Mode de clé Wi-Fi invalide.");
    }
    const size_t length = strlen(password);
    if (length && (length < 8 || (length == 64 && strspn(password, "0123456789abcdefABCDEF") != length)))
        return reject(400, "invalid_password", "Mot de passe Wi-Fi invalide.");

    strlcpy(candidate.ssid, ssid, sizeof(candidate.ssid));
    strlcpy(candidate.password, password, sizeof(candidate.password));
    strlcpy(targetSsid, ssid, sizeof(targetSsid));
    changeCode = changeMessage = "";
    if (sameProfile(saved, candidate) && connected() && WiFi.SSID() == saved.ssid) {
        finishChange();
        return 200;
    }
    requestId = serialId;
    change = Change::pending;
    queuedAt = millis();
    if (serial) beginCandidate();
    return 202;
}

void handleFrame() {
    if (received < 3 || memcmp(frame, "U8 ", 3)) return;
    JsonDocument doc;
    if (overflow || memchr(frame, 0, received) ||
        deserializeJson(doc, static_cast<const char*>(frame + 3), received - 3)) {
        return reply("", "invalid_request", "Trame série illisible.");
    }
    if (!textField(doc["id"], 64)) return reply("", "invalid_request", "Identifiant de requête invalide.");
    const String id = doc["id"].as<String>();
    if (doc["op"] == "status") return reply(id);
    if (doc["op"] != "wifi") return reply(id, "unsupported_operation", "Opération inconnue.");
    if (requestId == id) return;  // A repeated frame receives the pending result.
    const char *code, *message;
    if (stageChange(doc.as<JsonObjectConst>(), id, code, message) != 202) reply(id, code, message);
}
}  // namespace

namespace wiredWifi {
bool changing() { return change == Change::pending || change == Change::connecting; }

int requestChange(JsonObjectConst body, const char*& code, const char*& message) {
    return stageChange(body, String(), code, message);
}

void describe(JsonObject network) {
    const bool online = connected();
    const bool linked = WiFi.STA.connected();
    const String current = linked ? WiFi.SSID() : String();
    network["connected"] = online;
    network["ssid"] = online ? current : String(saved.ssid);
    network["ip"] = online ? WiFi.localIP().toString() : String();
    network["configured"] = saved.ssid[0] != 0;
    network["savedSsid"] = saved.ssid;
    network["savedProtected"] = saved.password[0] != 0;
    network["currentSsid"] = current;
    const char* state = "idle";
    switch (change) {
    case Change::idle: break;
    case Change::pending: state = "pending"; break;
    case Change::connecting: state = "connecting"; break;
    case Change::saved: state = "saved"; break;
    case Change::failed: state = "failed"; break;
    }
    network["changeState"] = state;
    network["changeError"] = changeCode;
    network["changeMessage"] = changeMessage;
    network["targetSsid"] = targetSsid;
    if (linked) {
        network["rssi"] = WiFi.RSSI();
        network["channel"] = WiFi.channel();
    }
}

void begin() {
    change = Change::idle;
    changeCode = changeMessage = "";
    targetSsid[0] = 0;
    candidate = {};
    requestId = "";
    configReady = config.begin("u8network", false);
    if (configReady && config.getBytesLength("profile") == sizeof(Profile) &&
        config.getBytes("profile", &saved, sizeof(saved)) == sizeof(saved)) {
        saved.ssid[sizeof(saved.ssid) - 1] = 0;
        saved.password[sizeof(saved.password) - 1] = 0;
    } else {
        saved = {};
    }
    WiFi.persistent(false);
    WiFi.setAutoReconnect(false);
    WiFi.onEvent(onStationEvent);
    if (saved.ssid[0]) startJoin(saved);
    else WiFi.STA.begin(false);
}

void poll() {
    static bool wasOnline = false;
    const bool online = connected();
    if (online != wasOnline) {
        wasOnline = online;
        if (online) logSpoolerEvent(String("[Wi-Fi] IPv4=") + WiFi.localIP().toString() +
                                   " canal=" + WiFi.channel() + " RSSI=" + WiFi.RSSI() + " dBm");
        else logSpoolerEvent(String("[Wi-Fi] Liaison perdue, raison du pilote=") + lastDisconnectReason.load());
    }
    // Process a bounded amount per pass so queue requests keep making progress.
    for (int i = 0; i < 256 && Serial.available(); ++i) {
        const int ch = Serial.read();
        if (ch < 0) break;
        if (ch == '\n') {
            handleFrame();
            memset(frame, 0, received);
            received = 0;
            overflow = false;
        } else if (received < sizeof(frame)) {
            frame[received++] = char(ch);
        } else {
            overflow = true;
        }
    }
    if (!changing()) {
        if (saved.ssid[0] && !connected() && millis() - lastAttempt >= RECONNECT_MS) startJoin(saved);
        return;
    }
    if (change == Change::pending) {
        if (millis() - queuedAt >= WEB_RESPONSE_GRACE_MS) beginCandidate();
        return;
    }
    if (connected() && WiFi.SSID() == candidate.ssid) {
        // Store both values in one NVS entry, only after receiving an IP address.
        if (!sameProfile(saved, candidate) && config.putBytes("profile", &candidate, sizeof(candidate)) != sizeof(candidate))
            return restoreSaved("save_failed", "Impossible de mémoriser le réseau Wi-Fi.");
        saved = candidate;
        finishChange();
    } else if (millis() - lastAttempt >= JOIN_TIMEOUT_MS) {
        joinTimedOut();
    }
}
}  // namespace wiredWifi
