#include <Arduino.h>
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <WebServer.h>
#include <esp_app_desc.h>
#include <esp_littlefs.h>
#include <esp_partition.h>
#include <esp_random.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <uri/UriBraces.h>
#include <algorithm>
#include <sys/stat.h>
#include <vector>
#include "web_assets.h"
#include "wired_wifi.h"
#include "ipp_service.h"
#include "spooler.h"
#include "ble_printer.h"
#include "preview.h"
#include "photo_upload.h"
#include "board_profile.h"

namespace {
constexpr size_t MAX_BYTES = 1024 * 1024;
constexpr char PARTIAL[] = "/incoming.tmp";
constexpr uint32_t MAX_LOG_ENTRIES = U8_WROOM4 ? 40 : 80;
constexpr uint32_t DASHBOARD_LINES = 32;
constexpr uint32_t EVENTS_PER_REPLY = 16;
uint32_t activeId = 0;
bool activeIpp = false;
bool manualPause = false;
bool photoDefault = false;
bool forcePhoto = false;
bool stopRequested = false;
WebServer http(80);
Preferences settings;
fs::LittleFSFS ippStore;
constexpr char ippPartition[] = "ippstore";
constexpr char ippMount[] = "/ippstore";
bool storageReady = false;
// All journal writers run on loopTask. The BLE worker hands off its traces.
char journal[MAX_LOG_ENTRIES][216];
uint32_t logSequence = 0;
char bootId[9], firmwareId[13];

uint32_t firstSequence() {
    return logSequence >= MAX_LOG_ENTRIES ? logSequence - MAX_LOG_ENTRIES + 1 : 1;
}

char* logLine(uint32_t sequence) {
    return journal[(sequence - 1) % MAX_LOG_ENTRIES];
}

const char* resetLabel() {
    switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "power-on";
    case ESP_RST_EXT: return "external";
    case ESP_RST_SW: return "software";
    case ESP_RST_PANIC: return "panic";
    case ESP_RST_INT_WDT: return "interrupt-watchdog";
    case ESP_RST_TASK_WDT: return "task-watchdog";
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_DEEPSLEEP: return "deep-sleep";
    case ESP_RST_BROWNOUT: return "brownout";
    case ESP_RST_USB: return "usb";
    case ESP_RST_JTAG: return "jtag";
    default: return "other";
    }
}

struct Job {
    uint32_t id;
    String name, status, path;
    size_t size;
};
std::vector<Job> jobs;

void fail(int status, const String& reason, const char* code = nullptr) {
    JsonDocument doc;
    doc["error"] = reason;
    if (code) doc["code"] = code;
    String body;
    serializeJson(doc, body);
    http.sendHeader("Cache-Control", "no-store");
    http.send(status, "application/json; charset=utf-8", body);
}

void sendJson(const JsonDocument& doc) {
    String body;
    if (doc.overflowed() || !body.reserve(measureJson(doc) + 1)) return fail(503, "Mémoire insuffisante.");
    serializeJson(doc, body);
    http.sendHeader("Cache-Control", "no-store");
    http.send(200, "application/json; charset=utf-8", body);
}

void describeDiagnostics(JsonObject info) {
    info["bootId"] = bootId;
    info["firmwareId"] = firmwareId;
    info["reset"] = resetLabel();
    info["resetCode"] = int(esp_reset_reason());
    info["uptimeMs"] = uint64_t(esp_timer_get_time()) / 1000;
    info["freeHeap"] = ESP.getFreeHeap();
    info["maxAllocHeap"] = ESP.getMaxAllocHeap();
    info["minFreeHeap"] = ESP.getMinFreeHeap();
    info["oldest"] = firstSequence();
    info["latest"] = logSequence;
}

void sendEvents() {
    const String cursor = http.arg("after");
    char* end = nullptr;
    const unsigned long long parsed = strtoull(cursor.c_str(), &end, 10);
    if (http.hasArg("after") && (cursor.isEmpty() || !isdigit(cursor[0]) || *end || parsed > UINT32_MAX))
        return fail(400, "Curseur de journal invalide.");
    const bool newBoot = http.hasArg("boot") && http.arg("boot") != bootId;
    const uint32_t after = newBoot ? 0 : uint32_t(parsed);
    if (after > logSequence) return fail(400, "Curseur au-delà du dernier événement.");
    const uint32_t first = firstSequence();
    JsonDocument doc;
    describeDiagnostics(doc.to<JsonObject>());
    doc["lost"] = after < first - 1 ? first - 1 - after : 0;
    auto events = doc["events"].to<JsonArray>();
    for (uint32_t n = std::max(first, after + 1); n <= logSequence && events.size() < EVENTS_PER_REPLY; ++n) {
        auto item = events.add<JsonObject>();
        item["seq"] = n;
        item["line"] = logLine(n);
    }
    sendJson(doc);
}

// Les actions sur la file appartiennent à son interface locale.
bool permittedOrigin() {
    const String origin = http.header("Origin");
    return origin.isEmpty() || origin == "http://" + http.hostHeader();
}

const char* bleAddressType(uint8_t type) {
    switch (type) {
        case 0: return "public";
        case 1: return "random";
        case 2: return "public-identity";
        case 3: return "random-identity";
        default: return "unknown";
    }
}

void sendDevices() {
    // The single HTTP loop owns this copy. Keep the 48-device snapshot off its stack.
    static blePrinter::Inventory scan;
    blePrinter::readInventory(scan);
    JsonDocument doc;
    doc["status"] = scan.status;
    doc["scanning"] = strcmp(scan.status, "scanning") == 0;
    doc["pending"] = strcmp(scan.status, "requested") == 0;
    doc["total"] = scan.total;
    doc["limit"] = blePrinter::inventoryCapacity;
    doc["truncated"] = scan.truncated;
    if (scan.available) doc["ageMs"] = uint32_t(millis() - scan.finishedAt);
    else doc["ageMs"] = nullptr;
    auto devices = doc["devices"].to<JsonArray>();
    for (unsigned i = 0; i < scan.count; ++i) {
        const auto& d = scan.devices[i];
        auto item = devices.add<JsonObject>();
        item["name"] = d.name;
        item["address"] = d.address;
        item["addressType"] = bleAddressType(d.addressType);
        item["rssi"] = d.rssi;
        item["connectable"] = d.connectable;
        item["isU8"] = d.probableU8;
        item["selected"] = d.selected;
    }
    sendJson(doc);
}

void scanDevices() {
    if (!permittedOrigin()) return fail(403, "Origine refusée.");
    if (activeId || wiredWifi::changing()) return fail(409, "Attendez la fin de l’envoi ou du changement de réseau.");
    using Request = blePrinter::ScanRequest;
    switch (blePrinter::requestScan()) {
        case Request::busy: return fail(409, "Le Bluetooth est occupé par une impression.");
        case Request::unavailable: return fail(503, "Le Bluetooth de la carte est indisponible.");
        case Request::accepted:
        case Request::alreadyRunning:
            http.sendHeader("Cache-Control", "no-store");
            return http.send(202, "application/json", "{}");
    }
}

// Use the WebServer raw handler: its default plain-body parser can log the entire
// request at verbose core log levels. Only this bounded buffer holds the JSON.
char wifiBody[1025] = {};
bool wifiBodyComplete = false;

bool isJsonRequest() {
    String type = http.header("Content-Type");
    const int separator = type.indexOf(';');
    if (separator >= 0) type.remove(separator);
    type.trim();
    return type.equalsIgnoreCase("application/json");
}

void readWifiBody() {
    // A multipart request goes through the upload callback, which has no raw body.
    if (!isJsonRequest()) return;
    const auto& raw = http.raw();
    const int length = http.clientContentLength();
    if (raw.status == RAW_START || raw.status == RAW_ABORTED) {
        memset(wifiBody, 0, sizeof(wifiBody));
        wifiBodyComplete = false;
        return;
    }
    if (!permittedOrigin() || length <= 0 || size_t(length) >= sizeof(wifiBody) || raw.totalSize > size_t(length)) return;
    if (raw.status == RAW_WRITE) memcpy(wifiBody + raw.totalSize - raw.currentSize, raw.buf, raw.currentSize);
    if (raw.status == RAW_END) wifiBodyComplete = raw.totalSize == size_t(length);
}

void updateWifi() {
    if (!permittedOrigin()) return fail(403, "Origine refusée.");
    if (!isJsonRequest()) return fail(415, "Envoyez les réglages au format JSON.");
    const int length = http.clientContentLength();
    if (length >= int(sizeof(wifiBody))) return fail(413, "Réglages Wi-Fi trop longs.");
    JsonDocument doc;
    const bool valid = wifiBodyComplete && length > 0 && !memchr(wifiBody, 0, length) &&
                       !deserializeJson(doc, wifiBody, size_t(length)) && doc.is<JsonObject>();
    const char* code = nullptr;
    const char* detail = nullptr;
    int status = 400;
    if (valid) {
        if (activeId || ippQueue::receiving()) {
            status = 409;
            code = "busy";
            detail = "Attendez la fin du travail en cours.";
        } else {
            status = wiredWifi::requestChange(doc.as<JsonObjectConst>(), code, detail);
        }
    }
    memset(wifiBody, 0, sizeof(wifiBody));
    wifiBodyComplete = false;
    if (status >= 400) return fail(status, detail ? detail : "Réglages Wi-Fi invalides.", code);
    http.sendHeader("Cache-Control", "no-store");
    http.send(status, "application/json", "{}");
}

bool validRawName(const String& name) {
    if (name.isEmpty() || name.length() > 96) return false;
    for (const char ch : name) {
        if (uint8_t(ch) < 32 || ch == 127 || ch == '/' || ch == '\\') return false;
    }
    String lower = name;
    lower.toLowerCase();
    return lower.endsWith(".bin") || lower.endsWith(".prn") || lower.endsWith(".raw");
}

bool blankPartition(const esp_partition_t* part) {
    if (!part) return false;
    uint8_t bytes[1024];
    for (size_t offset = 0; offset < part->size; offset += sizeof(bytes)) {
        if (esp_partition_read(part, offset, bytes, sizeof(bytes)) != ESP_OK) return false;
        for (auto byte : bytes) if (byte != 0xff) return false;
        if (!(offset % 65536)) delay(1);
    }
    return true;
}

bool loadVolume(fs::FS& volume, bool extra) {
    File root = volume.open("/");
    if (!root || !root.isDirectory()) return false;
    for (File file = root.openNextFile(); file; file = root.openNextFile()) {
        const String filename = file.name();
        int dot = filename.indexOf('.');
        if (dot < 1) continue;
        const String digits = filename.substring(0, dot);
        const uint32_t id = strtoul(digits.c_str(), nullptr, 10);
        if (!id || String(id) != digits) continue;
        String status = filename.substring(dot + 1);
        if (ippQueue::isRecord(status.c_str())) {
            if (!ippQueue::restore(id, status.c_str(), extra)) return false;
            continue;
        }
        if (extra) continue;
        // A reboot during transmission leaves the decision to retry with the user.
        if (status == "sending") status = "interrupted";
        else if (status == "queued") status = "held";  // Old releases only stored submissions.
        else if (status == "bleq") status = "queued";
        else if (status != "error" && status != "interrupted" && status != "transmitted" &&
                 status != "unconfirmed" && status != "reviewed") continue;
        const int length = file.read();
        char name[97] = {};
        if (length < 1 || length > 96 || file.readBytes(name, length) != size_t(length) ||
            !validRawName(name) || file.size() <= size_t(length + 1) || jobs.size() >= ippQueue::maxJobs) {
            logSpoolerEvent("[Stockage] Métadonnées de la file illisibles. Dépôt suspendu.");
            return false;
        }
        jobs.push_back({id, String(name), status, file.path(), file.size() - length - 1});
    }
    return true;
}

bool openQueue() {
    // A previous 4 MiB table has no ippstore entry. Its queue stays usable on the original volume.
    const auto* original = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "spiffs");
    const auto* extra = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, ippPartition);
    if (!LittleFS.begin() && !(blankPartition(original) && LittleFS.begin(true))) return false;
    if (extra) {
        if (extra->subtype != ESP_PARTITION_SUBTYPE_DATA_LITTLEFS || extra->address != 0x400000 || extra->size != 0xc00000) {
            logSpoolerEvent("[Stockage] Géométrie inattendue de la partition ippstore. File suspendue.");
            return false;
        }
        if (!ippStore.begin(false, ippMount, 10, ippPartition) &&
            !(blankPartition(extra) && ippStore.begin(true, ippMount, 10, ippPartition))) {
            logSpoolerEvent("[Stockage] Partition ippstore illisible. File suspendue, données conservées.");
            return false;
        }
    }
    if (LittleFS.exists(PARTIAL) && !LittleFS.remove(PARTIAL)) return false;
    if (LittleFS.exists("/u8-render.tmp") && !LittleFS.remove("/u8-render.tmp")) return false;
    if (!ippQueue::open("/littlefs", extra ? ippMount : nullptr) || !loadVolume(LittleFS, false) ||
        (extra && !loadVolume(ippStore, true))) return false;
    logSpoolerEvent(extra ? "[Stockage] Partition ippstore de 12 Mio montée pour les nouveaux documents IPP."
                          : "[Stockage] Table historique. Limite de 1 Mio par document IPP.");
    std::sort(jobs.begin(), jobs.end(), [](const Job& a, const Job& b) { return a.id < b.id; });
    for (const auto& doc : ippQueue::list()) {
        if (std::any_of(jobs.begin(), jobs.end(), [&](const Job& raw) { return raw.id == doc.id; })) return false;
    }
    return jobs.size() + ippQueue::list().size() <= ippQueue::maxJobs;
}

uint32_t blockedByJob() {
    for (const auto& job : jobs)
        if (job.status == "interrupted" || job.status == "unconfirmed") return job.id;
    for (const auto& job : ippQueue::list())
        if (job.state == ipp::JobState::interrupted || job.state == ipp::JobState::unconfirmed) return job.id;
    return 0;
}

bool setPaused(bool value) {
    if (manualPause == value && settings.getBool("paused", false) == value) return true;
    // Honour a stop in RAM even if flash is full. A resume must be durable first.
    if (value) manualPause = true;
    if (!settings.putBool("paused", value)) {
        logSpoolerEvent("[File] Échec de mémorisation de la pause.");
        return false;
    }
    manualPause = value;
    logSpoolerEvent(value ? "[File] Départs suspendus." : "[File] Départs autorisés.");
    return true;
}

void sendState() {
    JsonDocument doc;
    const uint32_t blocker = blockedByJob();
    const bool paused = manualPause || blocker;
    auto queue = doc["queue"].to<JsonObject>();
    queue["paused"] = paused;
    queue["manualPause"] = manualPause;
    queue["blockedByJob"] = blocker;
    queue["stopRequested"] = stopRequested;
    doc["mode"] = "hardware";
    doc["transportReady"] = blePrinter::ready() && !paused;
    doc["storageReady"] = storageReady;
    doc["maxBytes"] = MAX_BYTES;
    doc["maxIppBytes"] = ippQueue::documentLimit();
    doc["maxIppSourceBytes"] = ippQueue::sourceLimit();
    auto list = doc["jobs"].to<JsonArray>();
    for (const Job& job : jobs) {
        auto item = list.add<JsonObject>();
        item["id"] = job.id;
        item["name"] = job.name;
        item["size"] = job.size;
        item["status"] = job.status;
    }
    for (const auto& job : ippQueue::list()) {
        auto item = list.add<JsonObject>();
        item["id"] = job.id;
        item["name"] = job.name.c_str();
        item["size"] = job.size;
        item["status"] = ippQueue::stateName(job.state);
        item["storedBytes"] = job.storedBytes;
        item["storedFormat"] = ippQueue::storedFormat(job);
        item["format"] = job.format.c_str();
        if (job.format != "application/pdf") item["printQuality"] = ippQueue::renderQuality(job);
        item["source"] = "ipp";
    }
    wiredWifi::describe(doc["network"].to<JsonObject>());
    auto ipp = doc["ipp"].to<JsonObject>();
    ippService::describe(ipp);
    ipp["photoDefault"] = photoDefault;
    ipp["forcePhoto"] = forcePhoto;
    ipp["accepting"] = !wiredWifi::changing() && ippQueue::accepting();
    auto printer = doc["printer"].to<JsonObject>();
    printer["connected"] = blePrinter::ready();
    printer["ready"] = blePrinter::ready() && !paused;
    printer["detail"] = blePrinter::description();
    printer["bytesSent"] = activeId ? blePrinter::bytesSent() : 0;
    printer["bytesSubmitted"] = activeId ? blePrinter::bytesSubmitted() : 0;
    printer["creditMode"] = activeId && blePrinter::creditMode();
    printer["bytesTotal"] = activeId ? blePrinter::bytesTotal() : 0;
    printer["mtu"] = blePrinter::mtu();
    const auto report = blePrinter::lastGatt();
    if (report.detail) {
        auto gatt = printer["lastGatt"].to<JsonObject>();
        gatt["detail"] = report.detail;
        gatt["services"] = report.services;
        gatt["characteristicsFF00"] = report.characteristics;
        gatt["FF01"] = report.rx;
        gatt["FF02"] = report.tx;
        gatt["FF03"] = report.flow;
    }
    printer["activeJob"] = activeId;
    blePrinter::Discovery discovery = blePrinter::discovery();
    printer["selected"] = String(discovery.selected);
    printer["matchedNameBytes"] = discovery.matchedNameBytes;
    auto scan = printer["scan"].to<JsonObject>();
    scan["devices"] = discovery.scanDevices;
    scan["u8"] = discovery.scanU8;
    scan["nameBytes"] = discovery.u8NameBytes;
    scan["suffixHex"] = String(discovery.u8SuffixHex);
    if (discovery.rssi != 127) scan["rssi"] = discovery.rssi;
    printer["connectionSource"] = discovery.source;
    printer["lastLinkResult"] = discovery.lastResult;
    printer["lastAddressResult"] = discovery.addressResult;
    auto choices = printer["candidates"].to<JsonArray>();
    for (unsigned i = 0; i < discovery.count; ++i) choices.add(String(discovery.names[i]));
    auto logs = doc["logs"].to<JsonArray>();
    const uint32_t start = logSequence > DASHBOARD_LINES ? logSequence - DASHBOARD_LINES + 1 : 1;
    for (uint32_t n = start; n <= logSequence; ++n) logs.add(logLine(n));
    describeDiagnostics(doc["diagnostic"].to<JsonObject>());
    sendJson(doc);
}

struct Incoming {
    File file;
    String name, error;
    size_t bytes = 0, budget = 0;
    int status = 400;
    bool started = false, ended = false;
} incoming;

void discardIncoming() {
    incoming.file.close();
    if (storageReady && LittleFS.exists(PARTIAL)) LittleFS.remove(PARTIAL);
    incoming = Incoming{};
}

void rejectUpload(int status, const String& message) {
    incoming.file.close();
    incoming.status = status;
    incoming.error = message;
}

void receiveUpload() {
    // Arduino WebServer invokes the same callback for a raw body and a multipart file.
    if (!http.header("Content-Type").startsWith("multipart/form-data;")) return;
    const HTTPUpload& part = http.upload();
    switch (part.status) {
    case UPLOAD_FILE_START: {
        if (incoming.started) return rejectUpload(400, "Un seul fichier par dépôt.");
        incoming.started = true;
        logSpoolerEvent("[Web] Début du dépôt d’un fichier de commandes.");
        if (!permittedOrigin()) return rejectUpload(403, "Origine refusée.");
        if (wiredWifi::changing()) return rejectUpload(409, "Changement de réseau Wi-Fi en cours.");
        if (!storageReady) return rejectUpload(503, "Stockage indisponible.");
        if (ippQueue::receiving()) return rejectUpload(409, "Un document IPP est en cours de réception.");
        incoming.name = part.filename;
        if (part.name != "file" || !validRawName(incoming.name))
            return rejectUpload(400, "Sélectionner un fichier .raw, .prn ou .bin (nom de 96 octets maximum).");
        const auto slot = ippQueue::checkJobSlot();
        if (slot == ippQueue::Result::full) return rejectUpload(409, "Les 12 places sont occupées par des travaux à conserver.");
        if (slot != ippQueue::Result::ok) return rejectUpload(507, "Impossible de réserver une place dans la file.");
        const size_t overhead = ippQueue::storageReserve + incoming.name.length() + 1;
        if (ippQueue::ensureFree(overhead + 1) != ippQueue::Result::ok) return rejectUpload(507, "Espace de stockage insuffisant.");
        const size_t free = ippQueue::backend::freeBytes();
        if (free <= overhead) return rejectUpload(507, "Espace de stockage insuffisant.");
        incoming.budget = free - overhead;
        incoming.file = LittleFS.open(PARTIAL, FILE_WRITE);
        const uint8_t length = incoming.name.length();
        if (!incoming.file || incoming.file.write(length) != 1 || incoming.file.print(incoming.name) != length)
            return rejectUpload(507, "Impossible de créer le travail.");
        break;
    }
    case UPLOAD_FILE_WRITE:
        if (!incoming.file || !incoming.error.isEmpty()) break;
        if (part.currentSize > MAX_BYTES - incoming.bytes)
            return rejectUpload(413, "Le fichier dépasse 1 Mio.");
        if (ippQueue::extendBudget(incoming.bytes + part.currentSize, incoming.budget) != ippQueue::Result::ok)
            return rejectUpload(507, "Espace de stockage insuffisant.");
        if (incoming.file.write(part.buf, part.currentSize) != part.currentSize)
            return rejectUpload(507, "Espace de stockage insuffisant.");
        incoming.bytes += part.currentSize;
        break;
    case UPLOAD_FILE_END:
        if (incoming.error.isEmpty() && (!incoming.bytes || incoming.bytes != part.totalSize))
            return rejectUpload(400, "Le fichier est vide ou incomplet.");
        incoming.file.close();
        incoming.ended = true;
        break;
    case UPLOAD_FILE_ABORTED:
        logSpoolerEvent("[Web] Dépôt interrompu après " + String(incoming.bytes) + " octets enregistrés.");
        discardIncoming();
        break;
    }
}

void finishUpload() {
    if (!incoming.started || !incoming.ended || !incoming.error.isEmpty()) {
        const String reason = incoming.error.isEmpty() ? "Fichier absent ou incomplet." : incoming.error;
        logSpoolerEvent("[Web] Dépôt refusé (HTTP " + String(incoming.status) + "). " + reason);
        fail(incoming.status, reason);
        return discardIncoming();
    }
    const uint32_t id = ippQueue::backend::reserveId(UINT32_MAX);
    const String path = "/" + String(id) + ".bleq";
    File staged = LittleFS.open(PARTIAL, FILE_READ);
    const bool complete = staged && staged.size() == 1 + incoming.name.length() + incoming.bytes;
    staged.close();
    if (!complete || !id || LittleFS.exists(path) || ippQueue::makeRoomForJob() != ippQueue::Result::ok ||
        !LittleFS.rename(PARTIAL, path)) {
        logSpoolerEvent("[Stockage] Le stockage n’a pas confirmé le dépôt web (HTTP 507).");
        fail(507, "Le stockage n’a pas confirmé le dépôt.");
        return discardIncoming();
    }
    jobs.push_back({id, incoming.name, "queued", path, incoming.bytes});
    logSpoolerEvent("[Web] Travail " + String(id) + " enregistré, " + String(incoming.bytes) + " octets.");
    discardIncoming();
    http.send(201, "application/json", "{\"id\":" + String(id) + "}");
}

// WebServer invokes START, WRITE and END before it calls the final HTTP handler.
// Only the final handler may publish a job; a second file or a lost client aborts it.
struct PhotoRequest {
    webPhoto::Upload upload;
    bool started = false, ended = false;
    size_t size = 0;
    int status = 0;
    const char* error = nullptr;

    void clear() {
        upload.abort();
        started = ended = false;
        size = status = 0;
        error = nullptr;
    }
    void reject(int code, const char* reason) {
        upload.abort();
        if (!status) { status = code; error = reason; }
    }
    void check(ippQueue::Result result) {
        using R = ippQueue::Result;
        switch (result) {
        case R::ok: break;
        case R::invalid: reject(400, "Nom de fichier ou qualité invalide."); break;
        case R::badDocument: reject(422, "Photo PWG 1 bit A4 à 203 ppp incomplète ou incorrecte."); break;
        case R::tooLarge: reject(413, "La photo préparée dépasse 550 Kio."); break;
        case R::busy: reject(409, "Un autre document est en cours de réception."); break;
        case R::full: reject(507, "Place insuffisante pour conserver la photo."); break;
        default: reject(503, "Stockage de la file indisponible."); break;
        }
    }
} photoRequest;

bool photoOrigin() {
    return !http.hostHeader().isEmpty() && http.header("Origin") == "http://" + http.hostHeader();
}

void receivePhoto() {
    if (!http.header("Content-Type").startsWith("multipart/form-data;")) return;
    const auto& part = http.upload();
    auto& req = photoRequest;
    switch (part.status) {
    case UPLOAD_FILE_START: {
        if (req.started) return req.reject(400, "Sélectionnez une seule photo.");
        req.started = true;
        if (!photoOrigin()) return req.reject(403, "Origine refusée.");
        if (wiredWifi::changing()) return req.reject(409, "Changement de réseau Wi-Fi en cours.");
        if (!storageReady) return req.reject(503, "Stockage de la file indisponible.");
        if (part.name != "file") return req.reject(400, "Le champ fichier de la photo est absent.");
        const String quality = http.hasArg("quality") ? http.arg("quality") : String("5");
        if (quality != "4" && quality != "5") return req.reject(400, "Qualité de photo invalide.");
        req.check(req.upload.begin({part.filename.c_str(), part.filename.length()}, quality == "5" ? 5 : 4));
        break;
    }
    case UPLOAD_FILE_WRITE:
        if (req.upload.active()) req.check(req.upload.append(part.buf, part.currentSize));
        // The multipart reader owns the HTTP loop until its closing boundary.
        // Keep the IPP listener and any existing receiver moving between chunks.
        ippService::poll(wiredWifi::changing(), photoDefault, forcePhoto);
        break;
    case UPLOAD_FILE_END:
        req.ended = true;
        req.size = part.totalSize;
        break;
    case UPLOAD_FILE_ABORTED:
        req.reject(400, "Dépôt de photo interrompu.");
        break;
    }
}

void finishPhoto() {
    auto& req = photoRequest;
    if (!photoOrigin()) req.reject(403, "Origine refusée.");
    if (!req.ended) req.reject(400, "Photo absente ou dépôt incomplet.");
    if (wiredWifi::changing()) req.reject(409, "Changement de réseau Wi-Fi en cours.");
    uint32_t id = 0;
    if (!req.status) req.check(req.upload.finish(req.size, id));
    if (req.status) {
        fail(req.status, req.error);
        logSpoolerEvent("[Web] Photo refusée (HTTP " + String(req.status) + "). " + req.error);
    } else {
        http.send(201, "application/json", "{\"id\":" + String(id) + "}");
        logSpoolerEvent("[Web] Photo enregistrée, travail " + String(id) + ", " + String(req.size) + " octets.");
    }
    req.clear();
}

enum class JobAction { remove, retry, acknowledge };

void purgeCompleted() {
    if (!ippQueue::purgeCompleted())
        logSpoolerEvent("[Stockage] Impossible de libérer un document terminé. Un prochain nettoyage réessaiera.");
}

uint32_t requestJobId() {
    const String id = http.pathArg(0);
    const uint32_t number = strtoul(id.c_str(), nullptr, 10);
    return number && String(number) == id ? number : 0;
}

void changeJob(JobAction action) {
    if (!permittedOrigin()) return fail(403, "Origine refusée.");
    if (!storageReady) return fail(503, "Stockage indisponible.");
    const uint32_t number = requestJobId();
    if (!number) return fail(404, "Travail introuvable.");
    const String id(number);
    // Closing an incident must not release the next document without an explicit resume.
    if (number == blockedByJob() && !setPaused(true)) return fail(507, "Impossible de mémoriser la pause.");
    auto job = std::find_if(jobs.begin(), jobs.end(), [&](const Job& item) { return item.id == number; });
    if (job == jobs.end()) {
        const auto result = action == JobAction::retry ? ippQueue::retry(number) :
                            action == JobAction::acknowledge ? ippQueue::acknowledge(number) : ippQueue::remove(number);
        if (result == ippQueue::Result::notFound) return fail(404, "Travail introuvable.");
        if (result == ippQueue::Result::notPossible) return fail(409, "Action indisponible pour ce travail.");
        if (result != ippQueue::Result::ok) return fail(507, "Changement non enregistré.");
        logSpoolerEvent("[File] Document IPP " + id + (action == JobAction::retry ? " remis en file." :
                        action == JobAction::acknowledge ? " : incident clôturé." : " supprimé."));
        if (action == JobAction::acknowledge) purgeCompleted();
        return http.send(200, "application/json", "{}");
    }
    if (action == JobAction::acknowledge) {
        if (job->status != "unconfirmed" && job->status != "interrupted") return fail(409, "Aucun incident à clôturer.");
        const String path = "/" + id + ".reviewed";
        if (!LittleFS.rename(job->path, path)) return fail(507, "Clôture non enregistrée.");
        job->path = path;
        job->status = "reviewed";
        logSpoolerEvent("[File] Travail " + id + " : incident clôturé.");
        purgeCompleted();
    } else if (action == JobAction::retry) {
        if (job->status != "error" && job->status != "interrupted" && job->status != "unconfirmed" && job->status != "held")
            return fail(409, "Relance indisponible.");
        const String path = "/" + id + ".bleq";
        if (!LittleFS.rename(job->path, path)) return fail(507, "Relance non enregistrée.");
        job->path = path;
        job->status = "queued";
        logSpoolerEvent("[File] Relance demandée pour le travail " + id + ".");
    } else {
        if (job->status == "sending") return fail(409, "Travail en cours.");
        if (!LittleFS.remove(job->path)) return fail(507, "Suppression non enregistrée.");
        jobs.erase(job);
        logSpoolerEvent("[File] Travail " + id + " supprimé.");
    }
    http.send(200, "application/json", "{}");
}

void finishPrint(const blePrinter::Completion& done) {
    if (done.id != activeId) return;
    using Outcome = blePrinter::Outcome;
    const auto state = done.outcome == Outcome::transmitted ? ipp::JobState::transmitted :
                       done.outcome == Outcome::unconfirmed ? ipp::JobState::unconfirmed :
                       done.outcome == Outcome::interrupted ? ipp::JobState::interrupted : ipp::JobState::error;
    bool saved = false;
    if (activeIpp) {
        saved = ippQueue::finish(done.id, state) == ippQueue::Result::ok;
    } else {
        auto raw = std::find_if(jobs.begin(), jobs.end(), [&](const Job& j) { return j.id == done.id; });
        if (raw != jobs.end()) {
            const char* status = ippQueue::stateName(state);
            const String path = "/" + String(done.id) + "." + status;
            saved = LittleFS.rename(raw->path, path);
            if (saved) raw->path = path;
            raw->status = saved ? status : "interrupted";
        }
    }
    const bool credits = blePrinter::creditMode();
    logSpoolerEvent("[BLE] Travail " + String(done.id) + " · " +
                    String(credits ? blePrinter::bytesSubmitted() : blePrinter::bytesSent()) + "/" +
                    String(blePrinter::bytesTotal()) + (credits ? " octets remis au contrôleur BLE. " : " octets acquittés. ") +
                    done.message);
    if (!saved) logSpoolerEvent("[Stockage] État final non enregistré. Vérifier la feuille avant une relance.");
    if (saved && state == ipp::JobState::transmitted) purgeCompleted();
    if (!saved || state == ipp::JobState::interrupted || state == ipp::JobState::unconfirmed) setPaused(true);
    activeId = 0;
    stopRequested = false;
}

ippQueue::Result stopActiveJob(uint32_t id) {
    if (!activeId || activeId != id) return ippQueue::Result::notPossible;
    if (stopRequested) return ippQueue::Result::ok;
    if (!blePrinter::requestStop(id)) return ippQueue::Result::notPossible;
    stopRequested = true;
    setPaused(true);
    logSpoolerEvent("[File] Interruption de l’envoi demandée pour le travail " + String(id) + ".");
    return ippQueue::Result::ok;
}

void changePause(bool value) {
    if (!permittedOrigin()) return fail(403, "Origine refusée.");
    if (!storageReady) return fail(503, "Stockage indisponible.");
    if (!value && (blockedByJob() || stopRequested)) return fail(409, "Vérifiez la feuille et clôturez l’incident avant la reprise.");
    if (!setPaused(value)) return fail(507, "Impossible de mémoriser le changement.");
    http.send(200, "application/json", "{}");
}

void sendPreview() {
    if (activeId) return fail(409, "Attendez la fin de l’envoi pour ouvrir l’aperçu.");
    if (!storageReady) return fail(503, "Stockage indisponible.");
    ippQueue::Work work;
    if (ippQueue::describeWork(requestJobId(), work) != ippQueue::Result::ok)
        return fail(404, "Document IPP introuvable.");
    if (work.format == "application/pdf") return fail(415, "Aperçu réservé aux documents raster.");
    const String requested = http.hasArg("page") ? http.arg("page") : String("1");
    const unsigned page = strtoul(requested.c_str(), nullptr, 10);
    if (!page || String(page) != requested) return fail(400, "Numéro de page invalide.");
    FILE* source = fopen(work.path.c_str(), "rb");
    if (!source) return fail(503, "Lecture du document impossible.");
    struct Response {
        unsigned pages = 0;
        bool started = false;
    } response;
    const auto result = u8Preview::writePbm(source, work.offset, work.size, page, response.pages, &response,
        [](void* context, const uint8_t* data, size_t count) {
            auto& out = *static_cast<Response*>(context);
            if (!out.started) {
                http.sendHeader("Cache-Control", "no-store");
                http.sendHeader("X-Preview-Pages", String(out.pages));
                http.setContentLength(u8Preview::contentLength);
                http.send(200, "image/x-portable-bitmap", "");
                out.started = true;
            }
            return http.client().write(data, count) == count;
        }, work.printQuality == 5 ? u8Raster::Quality::high : u8Raster::Quality::normal);
    fclose(source);
    if (response.started) {
        if (result != u8Raster::Result::ok) http.client().stop();
        return;
    }
    if (result == u8Raster::Result::pageNotFound) return fail(404, "Cette page n’existe pas.");
    if (result == u8Raster::Result::outOfMemory) return fail(503, "Mémoire insuffisante.");
    fail(422, "Impossible de décoder ce document.");
}

void dispatch() {
    blePrinter::Completion done;
    if (blePrinter::take(done)) finishPrint(done);
    const bool paused = manualPause || blockedByJob();
    ippQueue::setTransportReady(blePrinter::ready(), activeId != 0, paused);
    static auto previous = blePrinter::Phase::starting;
    const auto current = blePrinter::phase();
    if (current != previous) {
        static String lastLinkEvent;
        if (current != blePrinter::Phase::scanning && current != blePrinter::Phase::connecting) {
            String message = String("[BLE] ") + blePrinter::description();
            if (current == blePrinter::Phase::incompatible || current == blePrinter::Phase::ready) {
                const auto report = blePrinter::lastGatt();
                char handles[100];
                snprintf(handles, sizeof(handles), " Services=%u, attributs FF00=%u, handles FF01/02/03=%04x/%04x/%04x.",
                         report.services, report.characteristics, unsigned(report.rx), unsigned(report.tx), unsigned(report.flow));
                message += handles;
            }
            if (message != lastLinkEvent) {
                logSpoolerEvent(message);
                lastLinkEvent = message;
            }
        }
        previous = current;
    }
    if (activeId || paused || !storageReady || wiredWifi::changing() || current != blePrinter::Phase::ready) return;
    const auto raw = std::find_if(jobs.begin(), jobs.end(), [](const Job& j) { return j.status == "queued"; });
    const auto& network = ippQueue::list();
    const auto ipp = std::find_if(network.begin(), network.end(), [](const auto& j) { return j.state == ipp::JobState::queued; });
    if (raw == jobs.end() && ipp == network.end()) return;
    blePrinter::Work work{};
    if (ipp != network.end() && (raw == jobs.end() || ipp->id < raw->id)) {
        if (ippQueue::receiving() || incoming.started) return;
        static uint32_t retryStorageAt = 0;
        if (retryStorageAt && int32_t(millis() - retryStorageAt) < 0) return;
        ippQueue::Work record;
        if (ippQueue::claimNext(record) != ippQueue::Result::ok) {
            retryStorageAt = millis() + 5000;
            return;
        }
        retryStorageAt = 0;
        work.id = record.id;
        work.offset = record.offset;
        work.length = record.size;
        work.raster = true;
        work.photoQuality = record.printQuality == 5;
        strlcpy(work.path, record.path.c_str(), sizeof(work.path));
        const auto room = ippQueue::reserveRenderPage(work.renderBudget);
        if (room != ippQueue::Result::ok) {
            const auto closed = ippQueue::finish(work.id, ipp::JobState::error);
            logSpoolerEvent("[Stockage] Travail " + String(work.id) + (room == ippQueue::Result::full
                ? " : espace insuffisant pour une page temporaire (470291 octets + marge de 32 Kio). Aucun envoi."
                : " : impossible de réserver la page temporaire. Aucun envoi."));
            if (closed != ippQueue::Result::ok) {
                logSpoolerEvent("[Stockage] État du travail non enregistré. File en pause.");
                setPaused(true);
            }
            return;
        }
    } else {
        const String sending = "/" + String(raw->id) + ".sending";
        if (!LittleFS.rename(raw->path, sending)) {
            raw->status = "error";
            logSpoolerEvent("[Stockage] Impossible de réserver le travail brut. Envoi suspendu.");
            return;
        }
        raw->status = "sending";
        raw->path = sending;
        work.id = raw->id;
        work.offset = 1 + raw->name.length();
        work.length = raw->size;
        snprintf(work.path, sizeof(work.path), "/littlefs%s", sending.c_str());
    }
    activeId = work.id;
    activeIpp = work.raster;
    logSpoolerEvent("[File] Prise en charge du travail " + String(activeId) + ".");
    if (!blePrinter::start(work))
        finishPrint({work.id, blePrinter::Outcome::error, "Liaison indisponible avant le transfert."});
}

}  // namespace

void logSpoolerEvent(const String& message) {
    const uint64_t ms = esp_timer_get_time() / 1000;
    char timestamp[32];
    snprintf(timestamp, sizeof(timestamp), "[+%llu.%03u s] ",
             static_cast<unsigned long long>(ms / 1000), unsigned(ms % 1000));
    char* line = logLine(++logSequence);
    const int size = snprintf(line, sizeof(journal[0]), "%s%s", timestamp, message.c_str());
    if (size >= int(sizeof(journal[0]))) {
        size_t cut = sizeof(journal[0]) - 4;
        while (cut && (uint8_t(line[cut]) & 0xc0) == 0x80) --cut;
        strcpy(line + cut, "...");
    }
    Serial.println(line);
}

namespace ippQueue::backend {
bool ready() { return storageReady; }
size_t rawCount() { return jobs.size(); }
uint32_t oldestTransmittedRaw() {
    const auto found = std::find_if(jobs.begin(), jobs.end(), [](const Job& job) {
        return job.status == "transmitted" || job.status == "reviewed";
    });
    return found == jobs.end() ? 0 : found->id;
}
bool removeTransmittedRaw(uint32_t id) {
    auto found = std::find_if(jobs.begin(), jobs.end(), [id](const Job& job) { return job.id == id; });
    if (found == jobs.end() || (found->status != "transmitted" && found->status != "reviewed") || !LittleFS.remove(found->path)) return false;
    jobs.erase(found);
    return true;
}
size_t extraFreeBytes() {
    size_t total = 0, used = 0;
    if (esp_littlefs_info(ippPartition, &total, &used) != ESP_OK || used >= total) return 0;
    return total - used;
}
size_t freeBytes() {
    const auto physicalFree = [] {
        const size_t total = LittleFS.totalBytes(), used = LittleFS.usedBytes();
        return total > used ? total - used : size_t{0};
    };
    if (!activeId || !activeIpp) return U8_WROOM4 ? freeForUploadDuringRender(physicalFree(),0) : physicalFree();
    // The staging file only grows between removals. Sample its size first, then free space;
    // a concurrent write can therefore only make our estimate more conservative.
    for (unsigned attempt = 0; attempt < 3; ++attempt) {
        const uint32_t generation = blePrinter::renderGeneration();
        if (!(generation & 1)) {
            struct stat file{};
            const size_t staged = stat("/littlefs/u8-render.tmp", &file) == 0 && file.st_size > 0 ? size_t(file.st_size) : 0;
            const size_t free = physicalFree();
            if (generation == blePrinter::renderGeneration()) return freeForUploadDuringRender(free, staged);
        }
        delay(1);
    }
    return freeForUploadDuringRender(physicalFree(), 0);
}
uint32_t uptime() { return uint32_t(esp_timer_get_time() / 1000000); }
uint32_t reserveId(uint32_t maximum) {
    const uint32_t raw = jobs.empty() ? 0 : jobs.back().id;
    const uint32_t ipp = list().empty() ? 0 : list().back().id;
    const uint32_t highest = std::max(settings.getUInt("lastJob", 0), std::max(raw, ipp));
    if (highest >= maximum) return 0;
    const uint32_t next = highest + 1;
    return settings.putUInt("lastJob", next) == sizeof(next) ? next : 0;
}
}

void setup() {
    Serial.setRxBufferSize(2048);
    Serial.begin(115200);
    snprintf(bootId, sizeof(bootId), "%08lx", (unsigned long)esp_random());
    const uint8_t* elfHash = esp_app_get_description()->app_elf_sha256;
    for (int i = 0; i < 6; ++i) snprintf(firmwareId + i * 2, 3, "%02x", elfHash[i]);
    logSpoolerEvent(String(U8_WROOM4 ? "[WROOM32] boot=" : "[C6] boot=") + bootId + " firmware=" + firmwareId + " reset=" + resetLabel() +
                    " (" + int(esp_reset_reason()) + ") heap=" + ESP.getFreeHeap());
    const bool haveSettings = settings.begin("u8spool", false);
    storageReady = haveSettings && openQueue();
    if (storageReady) purgeCompleted();
    manualPause = haveSettings && settings.getBool("paused", false);
    photoDefault = haveSettings && settings.getBool("photo", false);
    forcePhoto = haveSettings && settings.getBool("forcePhoto", false);
    if (storageReady && blockedByJob()) setPaused(true);
    ippQueue::onStopActive(stopActiveJob);
    if (storageReady) {
        logSpoolerEvent("[Stockage] File ouverte. Travaux IPP conservés : " + String(ippQueue::list().size()) +
                        ". Travaux bruts conservés : " + String(jobs.size()) + ".");
    } else {
        logSpoolerEvent("[Stockage] Impossible d’ouvrir la file persistante. Dépôt suspendu.");
    }
    wiredWifi::begin();
    blePrinter::begin();
    const char* headers[] = {"Origin", "Content-Type"};
    http.collectHeaders(headers, 2);
    http.on("/", HTTP_GET, [] {
        http.sendHeader("Content-Encoding", "gzip");
        http.send_P(200, "text/html; charset=utf-8", reinterpret_cast<const char*>(WEB_GZ), sizeof(WEB_GZ));
    });
    http.on("/assets/instrument-sans.woff2", HTTP_GET, [] {
        http.send_P(200, "font/woff2", reinterpret_cast<const char*>(INSTRUMENT_SANS), sizeof(INSTRUMENT_SANS));
    });
    http.on("/assets/uprint-u8.webp", HTTP_GET, [] {
        http.send_P(200, "image/webp", reinterpret_cast<const char*>(UPRINT_U8_PHOTO), sizeof(UPRINT_U8_PHOTO));
    });
    http.on("/api/state", HTTP_GET, sendState);
    http.on("/api/quality", HTTP_POST, [] {
        if (!permittedOrigin()) return fail(403, "Origine refusée.");
        if (!storageReady) return fail(503, "Stockage indisponible.");
        if (http.hasArg("forcePhoto")) {
            const String value = http.arg("forcePhoto");
            if (http.hasArg("mode") || (value != "0" && value != "1"))
                return fail(400, "Valeur de priorité Photo invalide.");
            const bool enabled = value == "1";
            if (enabled != forcePhoto) {
                if (!settings.putBool("forcePhoto", enabled))
                    return fail(507, "Impossible d’enregistrer la priorité du mode Photo.");
                forcePhoto = enabled;
                logSpoolerEvent(enabled ? "[IPP] Rendu Photo imposé aux prochains travaux réseau."
                                        : "[IPP] Choix de qualité rendu aux applications.");
            }
            return http.send(200, "application/json", "{}");
        }
        const String mode = http.arg("mode");
        if (mode != "normal" && mode != "photo") return fail(400, "Choisissez Document ou Photo.");
        const bool photo = mode == "photo";
        if (photo != photoDefault && !settings.putBool("photo", photo))
            return fail(507, "Impossible d’enregistrer la qualité par défaut.");
        photoDefault = photo;
        http.send(200, "application/json", "{}");
    });
    http.on("/api/ble/devices", HTTP_GET, sendDevices);
    http.on("/api/ble/scan", HTTP_POST, scanDevices);
    http.on("/api/wifi", HTTP_POST, updateWifi, readWifiBody);
    http.on("/api/printer", HTTP_POST, [] {
        if (!permittedOrigin()) return fail(403, "Origine refusée.");
        if (activeId) return fail(409, "Attendez la fin du travail en cours.");
        const String name = http.arg("name");
        if (!blePrinter::validName(name.c_str())) return fail(400, "Nom BLE attendu : U8_XXXX_LE.");
        const String address = http.arg("address");
        const String addressType = http.arg("addressType");
        const bool random = addressType == "static";
        const bool useAddress = http.hasArg("address");
        if ((http.hasArg("addressType") && (!useAddress || (!random && addressType != "public"))) ||
            (useAddress && !blePrinter::validAddress(address.c_str(), random)))
            return fail(400, "Adresse Bluetooth ou type d’adresse invalide.");
        if (!blePrinter::selectPrinter(name.c_str(), useAddress ? address.c_str() : nullptr, random))
            return fail(503, "Sélection BLE indisponible.");
        http.send(202, "application/json", "{}");
    });
    http.on("/api/debug/log", HTTP_GET, [] {
        size_t bytes = 0;
        for (uint32_t n = firstSequence(); n <= logSequence; ++n) bytes += strlen(logLine(n)) + 1;
        http.sendHeader("Cache-Control", "no-store");
        http.setContentLength(bytes);
        http.send(200, "text/plain; charset=utf-8", "");
        String chunk;
        chunk.reserve(1024);
        for (uint32_t n = firstSequence(); n <= logSequence; ++n) {
            chunk += logLine(n);
            chunk += '\n';
            if (chunk.length() > 800 || n == logSequence) {
                http.sendContent(chunk);
                chunk = "";
            }
        }
    });
    http.on("/api/debug/events", HTTP_GET, sendEvents);
    http.on("/api/jobs", HTTP_POST, finishUpload, receiveUpload);
    http.on("/api/photos", HTTP_POST, finishPhoto, receivePhoto);
    http.on("/api/queue/pause", HTTP_POST, [] { changePause(true); });
    http.on("/api/queue/resume", HTTP_POST, [] { changePause(false); });
    http.on(UriBraces("/api/jobs/{}"), HTTP_DELETE, [] { changeJob(JobAction::remove); });
    http.on(UriBraces("/api/jobs/{}/retry"), HTTP_POST, [] { changeJob(JobAction::retry); });
    http.on(UriBraces("/api/jobs/{}/ack"), HTTP_POST, [] { changeJob(JobAction::acknowledge); });
    http.on(UriBraces("/api/jobs/{}/preview"), HTTP_GET, sendPreview);
    http.on(UriBraces("/api/jobs/{}/stop"), HTTP_POST, [] {
        if (!permittedOrigin()) return fail(403, "Origine refusée.");
        if (stopActiveJob(requestJobId()) != ippQueue::Result::ok)
            return fail(409, "Aucun envoi à interrompre pour ce travail. La U8 peut déjà avoir reçu la page.");
        http.send(202, "application/json", "{}");
    });
    http.onNotFound([] { fail(404, "Route inconnue."); });
    http.begin();
}

void loop() {
    wiredWifi::poll();
    char trace[200];
    for (unsigned i = 0; i < 16 && blePrinter::takeTrace(trace, sizeof(trace)); ++i)
        logSpoolerEvent(trace);
    ippService::poll(wiredWifi::changing(), photoDefault, forcePhoto);
    http.handleClient();
    if (photoRequest.started) photoRequest.clear();
    dispatch();
    // Parsing and the final request handler run inside one handleClient() call.
    // Also discard a malformed multipart request that ended before the handler.
    if (incoming.started) discardIncoming();
    delay(2);
}
