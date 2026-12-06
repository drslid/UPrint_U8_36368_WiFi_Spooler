#include "ble_printer.h"
#include "board_profile.h"
#include "u8_name.h"
#include "raster_convert.h"
#include "u8_a4.h"
#include <Arduino.h>
#include <NimBLEDevice.h>
#if U8_WROOM4 && defined(ARDUINO_ARCH_ESP32)
// Arduino 3.3.8 releases BTDM before setup unless a linked library registers its use.
#include <esp32-hal-bt-mem.h>
#endif
#include <Preferences.h>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <unistd.h>

namespace blePrinter {
namespace {
constexpr char renderedPath[] = "/littlefs/u8-render.tmp";
constexpr uint32_t pageBytes = u8Raster::nativePageBytes;
constexpr size_t legacyChunk = 180; // PC paper test, used with ATT Write Requests.
constexpr size_t maxChunk = 244;    // Negotiated ATT MTU is capped at 247.
std::atomic<Phase> stage{Phase::starting};
std::atomic<uint32_t> acknowledged{0}, submitted{0}, total{0};
std::atomic<uint32_t> renderEpoch{0};
std::atomic<bool> usingCredits{false}, sawGrant{false};
std::atomic<unsigned> credits{0}, flowLimit{0};
std::atomic<uint32_t> endNotices{0}, selectedVersion{0}, appliedVersion{0};
std::atomic<uint16_t> linkMtu{0};
std::mutex workMutex;
uint32_t activeId = 0;
bool stopClosed = false;  // Final write reserved or worker has sealed its result; guarded by workMutex.
std::atomic<bool> stopPending{false};
QueueHandle_t requests, completions, selections, traces;
struct TraceLine { char text[traceCapacity]; };
std::atomic<uint32_t> droppedTraces{0};
void trace(const char* format, ...) __attribute__((format(printf, 1, 2)));
// GAP callbacks run on the NimBLE host task. Enqueue a copy without waiting for the web/serial logger.
void trace(const char* format, ...) {
    if (!traces) return;
    TraceLine line{};
    const int prefix = snprintf(line.text, sizeof(line.text), "BLE t=%lu ms ", (unsigned long)millis());
    va_list args;
    va_start(args, format);
    vsnprintf(line.text + prefix, sizeof(line.text) - prefix, format, args);
    va_end(args);
    if (xQueueSend(traces, &line, 0) != pdPASS) ++droppedTraces;
}

// Host errors are unshifted; HCI reasons from GAP disconnect events include the 0x200 base.
const char* reasonText(int code) {
    switch (code) {
    case 0: return "aucun code d'erreur";
    case BLE_HS_EALREADY: return "operation deja engagee";
    case BLE_HS_ENOMEM: return "memoire insuffisante";
    case BLE_HS_ENOTCONN: return "liaison absente";
    case BLE_HS_ECONTROLLER: return "erreur controleur";
    case BLE_HS_ETIMEOUT: return "delai hote depasse";
    case BLE_HS_EBUSY: return "hote occupe";
    case BLE_HS_EREJECT: return "requete rejetee";
    case BLE_HS_ETIMEOUT_HCI: return "delai HCI depasse";
    case BLE_HS_ENOTSYNCED: return "hote non synchronise";
    case BLE_HS_HCI_ERR(BLE_ERR_CONN_SPVN_TMO): return "delai de supervision depasse";
    case BLE_HS_HCI_ERR(BLE_ERR_CONN_REJ_RESOURCES): return "connexion refusee (ressources)";
    case BLE_HS_HCI_ERR(BLE_ERR_CONN_REJ_SECURITY): return "connexion refusee (securite)";
    case BLE_HS_HCI_ERR(BLE_ERR_CONN_ACCEPT_TMO): return "delai d'acceptation depasse";
    case BLE_HS_HCI_ERR(BLE_ERR_REM_USER_CONN_TERM): return "deconnexion demandee par le pair";
    case BLE_HS_HCI_ERR(BLE_ERR_CONN_TERM_LOCAL): return "deconnexion demandee localement";
    case BLE_HS_HCI_ERR(BLE_ERR_CONN_ESTABLISHMENT): return "etablissement de liaison en echec";
    default: return "code non interprete";
    }
}

class LinkCallbacks final : public NimBLEClientCallbacks {
    void onDisconnect(NimBLEClient*, int reason) override {
        trace("GAP deconnexion raison=%d (0x%X, %s)", reason, unsigned(reason), reasonText(reason));
    }
    void onMTUChange(NimBLEClient*, uint16_t mtu) override {
        trace("GAP MTU negocie=%u", unsigned(mtu));
    }
} linkCallbacks;
std::atomic<int> scanEndCode{-1};
enum class ScanState { idle, requested, scanning, complete, preempted, failed };
std::atomic<ScanState> scanState{ScanState::idle};
Inventory lastInventory;
std::mutex inventoryMutex;
class ScanCallbacks final : public NimBLEScanCallbacks {
    void onScanEnd(const NimBLEScanResults&, int reason) override { scanEndCode = reason; }
} scanCallbacks;
// NimBLE objects and files below belong exclusively to the worker.
NimBLEClient* client;
NimBLERemoteCharacteristic* tx;
struct Binding {
    char name[16]{};
    ble_addr_t address{};  // Native NimBLE byte order and address type.
};
static_assert(sizeof(Binding) == 23, "Keep the peer1 NVS format stable");
struct Target { Binding peer; uint32_t version = 0; };
Preferences config;
bool configOpen{};
Binding saved;
std::mutex configMutex;
Discovery found;
GattReport lastProfile;
portMUX_TYPE foundLock = portMUX_INITIALIZER_UNLOCKED;

void saveDiscovery(const Discovery& value) {
    portENTER_CRITICAL(&foundLock);
    found = value;
    portEXIT_CRITICAL(&foundLock);
}

bool stableAddress(const ble_addr_t& value) {
    const NimBLEAddress address(value);
    if (!address.isPublic() && !address.isStatic()) return false;
    const uint8_t mask = address.isStatic() ? 0x3f : 0xff;
    unsigned nonzero = value.val[5] & mask, nonones = ~value.val[5] & mask;
    for (unsigned i = 0; i < 5; ++i) {
        nonzero |= value.val[i];
        nonones |= value.val[i] ^ 0xff;
    }
    return nonzero && nonones;
}

// Keep complete UTF-8 characters, drop control and bidi formatting codes, and stop at C padding.
void displayName(std::string_view input, char (&out)[49]) {
    size_t written = 0;
    for (size_t i = 0; i < input.size() && input[i] && written < sizeof(out) - 1;) {
        const uint8_t lead = input[i];
        const unsigned n = lead < 0x80 ? 1 : lead >= 0xc2 && lead <= 0xdf ? 2 :
                           lead >= 0xe0 && lead <= 0xef ? 3 : lead >= 0xf0 && lead <= 0xf4 ? 4 : 0;
        uint32_t cp = n == 1 ? lead : n ? lead & (0x7f >> n) : 0;
        bool valid = n && i + n <= input.size();
        for (unsigned j = 1; valid && j < n; ++j) {
            const uint8_t next = input[i + j];
            valid = (next & 0xc0) == 0x80;
            cp = (cp << 6) | (next & 0x3f);
        }
        if (!valid || (n == 3 && cp < 0x800) || (n == 4 && cp < 0x10000) ||
            (cp >= 0xd800 && cp <= 0xdfff) || cp > 0x10ffff) {
            out[written++] = '?';
            ++i;
            continue;
        }
        const bool control = cp < 32 || (cp >= 0x7f && cp <= 0x9f) || cp == 0x61c ||
            cp == 0x200e || cp == 0x200f || (cp >= 0x2028 && cp <= 0x202e) || (cp >= 0x2066 && cp <= 0x2069);
        if (!control) {
            if (n > sizeof(out) - 1 - written) break;
            memcpy(out + written, input.data() + i, n);
            written += n;
        }
        i += n;
    }
    out[written] = 0;
}

bool precedes(const SeenDevice& a, const SeenDevice& b) {
    if (a.selected != b.selected) return a.selected;
    if (a.probableU8 != b.probableU8) return a.probableU8;
    if (a.rssi != b.rssi) return b.rssi == 127 || (a.rssi != 127 && a.rssi > b.rssi);
    return strcmp(a.address, b.address) < 0;
}

bool isSelected(const SeenDevice& item, const Binding& peer, const std::string& address) {
    if (!address.empty()) return item.addressType == peer.address.type && address == item.address;
    return peer.name[0] && item.probableU8 && !strcmp(item.name, peer.name);
}

std::string preferredAddress(const Binding& peer) {
    return stableAddress(peer.address) ? NimBLEAddress(peer.address).toString() : std::string{};
}

void selectInInventory(const Binding& peer) {
    const auto address = preferredAddress(peer);
    const std::lock_guard<std::mutex> lock(inventoryMutex);
    auto* items = lastInventory.devices;
    for (unsigned i = 0; i < lastInventory.count; ++i) items[i].selected = isSelected(items[i], peer, address);
    std::sort(items, items + lastInventory.count, precedes);
}

void publishInventory(const NimBLEScanResults& results, const Binding& peer) {
    const auto address = preferredAddress(peer);
    const std::lock_guard<std::mutex> lock(inventoryMutex);
    auto& inv = lastInventory;
    const unsigned previousCount = inv.count;
    inv.total = results.getCount();
    inv.count = 0;
    for (unsigned i = 0; i < inv.total; ++i) {
        const auto* device = results.getDevice(i);
        SeenDevice item;
        const auto name = device->getName();
        item.probableU8 = !advertisedName(name).empty();
        displayName(name, item.name);
        const auto& addr = device->getAddress();
        strlcpy(item.address, addr.toString().c_str(), sizeof(item.address));
        item.addressType = addr.getType();
        item.rssi = device->getRSSI();
        item.connectable = device->isConnectable();
        item.selected = isSelected(item, peer, address);
        auto* end = inv.devices + inv.count;
        auto* pos = std::lower_bound(inv.devices, end, item, precedes);
        if (inv.count == inventoryCapacity && pos == end) continue;
        if (inv.count < inventoryCapacity) ++inv.count;
        std::move_backward(pos, inv.devices + inv.count - 1, inv.devices + inv.count);
        *pos = item;
    }
    if (previousCount > inv.count) std::fill(inv.devices + inv.count, inv.devices + previousCount, SeenDevice{});
    inv.truncated = inv.total > inv.count;
    inv.finishedAt = millis();
    inv.available = true;
    scanState = ScanState::complete;
}

bool parseAddress(const char* text, uint8_t type, ble_addr_t& value) {
    if (!text || strlen(text) != 17 || type > BLE_ADDR_RANDOM) return false;
    value.type = type;
    for (unsigned i = 0; i < 6; ++i) {
        if (i && text[i * 3 - 1] != ':') return false;
        uint8_t byte = 0;
        for (unsigned j = 0; j < 2; ++j) {
            const char c = text[i * 3 + j];
            if (c >= '0' && c <= '9') byte = byte * 16 + c - '0';
            else if (c >= 'a' && c <= 'f') byte = byte * 16 + c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') byte = byte * 16 + c - 'A' + 10;
            else return false;
        }
        value.val[5 - i] = byte;
    }
    return stableAddress(value);
}

bool openConfig() {
    if (!configOpen) configOpen = config.begin("u8ble", false);
    return configOpen;
}

bool readBinding(const char* key, Binding& result) {
    Binding peer;
    if (config.getBytesLength(key) != sizeof(peer) || config.getBytes(key, &peer, sizeof(peer)) != sizeof(peer) ||
        peer.name[sizeof(peer.name) - 1] != 0 || !validName(peer.name)) return false;
    if (!stableAddress(peer.address)) peer.address = {};
    result = peer;
    return true;
}

void loadTarget(Target& target) {
    const std::lock_guard<std::mutex> lock(configMutex);
    if (!openConfig()) { trace("NVS Bluetooth indisponible"); return; }
    const bool hasSaved = readBinding("peer1", saved);
    if (readBinding("intent1", target.peer)) {
        trace("NVS cible demandee=%s adresse stable=%u (validation requise)", target.peer.name,
              unsigned(stableAddress(target.peer.address)));
    } else if (hasSaved) {
        target.peer = saved;
        trace("NVS cible memorisee=%s adresse stable=%u", saved.name, unsigned(stableAddress(saved.address)));
    } else {
        const auto legacy = config.getString("printer", "");
        if (validName(legacy.c_str())) strlcpy(target.peer.name, legacy.c_str(), sizeof(target.peer.name));
        trace("NVS %s", target.peer.name[0] ? "selection historique par nom" : "aucune cible memorisee");
    }
}

void confirmBinding(const Target& target) {
    const std::lock_guard<std::mutex> lock(configMutex);
    if (!configOpen || target.version != selectedVersion.load()) return;
    if (memcmp(&target.peer, &saved, sizeof(saved)) != 0) {
        if (config.putBytes("peer1", &target.peer, sizeof(saved)) != sizeof(saved)) {
            trace("NVS echec de sauvegarde du pair valide; demande conservee");
            return;
        }
        saved = target.peer;
        trace("NVS pair valide enregistre=%s adresse stable=%u", saved.name, unsigned(stableAddress(saved.address)));
    }
    // The intent wins at boot. Clear it only after the replacement has been committed.
    if (config.getBytesLength("intent1") && !config.remove("intent1"))
        trace("NVS echec de retrait de la demande validee");
}

// Notifications run on the NimBLE host task. Log at most one sample per channel per second.
struct NoticeLog { uint32_t last = 0, suppressed = 0; bool logged = false; };
NoticeLog rxLog, flowLog;
void notice(const char* characteristic, NoticeLog& log, const uint8_t* data, size_t n) {
    const uint32_t now = millis();
    if (log.logged && now - log.last < 1000) { ++log.suppressed; return; }
    char value[10] = {};
    for (size_t i = 0; i < std::min<size_t>(n, 3); ++i)
        snprintf(value + i * 3, 4, "%02X ", unsigned(data[i]));
    trace("%s notification taille=%u debut=%sregroupees=%lu", characteristic, unsigned(n), value,
          (unsigned long)log.suppressed);
    log = {now, 0, true};
}

// FF03 DataFC, identified by FlashToy's FF00 profile and the U8's matching notifications.
// 01 nn grants nn writes. 02 lo hi reports a maximum payload. Neither is an acknowledgement.
void flowNotice(const uint8_t* data, size_t n) {
    if (n == 2 && data[0] == 1 && data[1]) {
        unsigned old = credits.load();
        while (!credits.compare_exchange_weak(old, std::min(8U, old + data[1]))) {}
        sawGrant = true;
    } else if (n == 3 && data[0] == 2) {
        const unsigned limit = data[1] | (unsigned(data[2]) << 8);
        if (limit && limit <= 512 && !flowLimit.exchange(limit))
            trace("FF03 limite de bloc annoncee=%u octets", limit);
    }
}
bool takeCredit() {
    unsigned old = credits.load();
    while (old && !credits.compare_exchange_weak(old, old - 1)) {}
    return old != 0;
}

// NimBLE bounds each CCCD lookup by the next characteristic in its cache.
// Populate that cache in ATT handle order, including any characteristics we do not use.
const char* configureGatt(GattReport& info) {
    const uint32_t started = millis();
    const auto& services = client->getServices(true);
    info.services = services.size();
    NimBLERemoteService* service = nullptr;
    for (auto* item : services) {
        if (item->getUUID() == NimBLEUUID(uint16_t(0xff00))) { service = item; break; }
    }
    trace("GATT services=%u FF00=%u handles=%u..%u apres %lu ms", info.services, unsigned(service != nullptr),
          service ? unsigned(service->getStartHandle()) : 0U, service ? unsigned(service->getEndHandle()) : 0U,
          (unsigned long)(millis() - started));
    if (!client->isConnected()) return "Connexion perdue pendant la découverte des services.";
    if (services.empty()) return "U8 connectée, aucun service GATT obtenu.";
    if (!service) return "U8 connectée, FF00 absent des services découverts.";

    const auto& chars = service->getCharacteristics(true);
    info.characteristics = chars.size();
    NimBLERemoteCharacteristic *rx = nullptr, *out = nullptr, *flow = nullptr;
    for (auto* item : chars) {
        const auto& uuid = item->getUUID();
        if (uuid == NimBLEUUID(uint16_t(0xff01))) { rx = item; info.rx = item->getHandle(); }
        if (uuid == NimBLEUUID(uint16_t(0xff02))) { out = item; info.tx = item->getHandle(); }
        if (uuid == NimBLEUUID(uint16_t(0xff03))) { flow = item; info.flow = item->getHandle(); }
    }
    trace("GATT FF00 caracteristiques=%u FF01=%u notify=%u FF02=%u write=%u FF03=%u notify=%u",
          info.characteristics, unsigned(info.rx), unsigned(rx && rx->canNotify()), unsigned(info.tx),
          unsigned(out && out->canWrite()), unsigned(info.flow), unsigned(flow && flow->canNotify()));
    if (!client->isConnected()) return "Connexion perdue pendant la découverte des caractéristiques FF00.";
    if (!rx || !rx->canNotify()) return "FF00 trouvé. FF01 absente ou notifications indisponibles.";
    if (!out || !out->canWrite()) return "FF00 trouvé. FF02 absente ou écriture avec réponse indisponible.";
    if (!flow || !flow->canNotify()) return "FF00 trouvé. FF03 absente ou notifications indisponibles.";
    const NimBLEUUID cccd(uint16_t(0x2902));
    const auto* rxCccd = rx->getDescriptor(cccd);
    trace("GATT FF01 CCCD 2902 handle=%u", rxCccd ? unsigned(rxCccd->getHandle()) : 0U);
    if (!rxCccd) return "FF01 trouvée. Descripteur de notification 2902 inaccessible.";
    const auto* flowCccd = flow->getDescriptor(cccd);
    trace("GATT FF03 CCCD 2902 handle=%u", flowCccd ? unsigned(flowCccd->getHandle()) : 0U);
    if (!flowCccd) return "FF03 trouvée. Descripteur de notification 2902 inaccessible.";
    const bool rxSubscribed = rx->subscribe(true, [](NimBLERemoteCharacteristic*, uint8_t* data, size_t n, bool) {
        if (n == 1 && data[0] == 0xaa) ++endNotices;
        notice("FF01", rxLog, data, n);
    }, true);
    trace("GATT abonnement FF01 avec reponse=%u", unsigned(rxSubscribed));
    if (!rxSubscribed) return "FF01 trouvée. Échec de l’abonnement aux notifications.";
    credits = 0;
    flowLimit = 0;
    sawGrant = false;
    const bool flowSubscribed = flow->subscribe(true, [](NimBLERemoteCharacteristic*, uint8_t* data, size_t n, bool) {
        flowNotice(data, n);
        notice("FF03", flowLog, data, n);
    }, true);
    trace("GATT abonnement FF03 avec reponse=%u", unsigned(flowSubscribed));
    if (!flowSubscribed) return "FF03 trouvée. Échec de l’abonnement aux notifications.";
    tx = out;
    return nullptr;
}

void recordAttempt(Discovery& visible, const char* result) {
    visible.lastResult = result;
    if (strcmp(visible.source, "address") == 0) visible.addressResult = result;
    saveDiscovery(visible);
}

bool connectPeer(Target& preferred, const Binding& peer, Discovery& visible) {
    stage = Phase::connecting;
    recordAttempt(visible, "connecting");
    const NimBLEAddress address(peer.address);
    const uint32_t started = millis();
    const int previousError = client->getLastError();
    trace("connexion source=%s cible=%s adresse=%s type=%u delai=5000 ms",
          visible.source, peer.name, address.toString().c_str(), unsigned(peer.address.type));
    if (!client->connect(address)) {
        const int error = client->getLastError();
        trace("connexion echouee apres %lu ms dernier code NimBLE=%d (0x%X, %s)%s",
              (unsigned long)(millis() - started), error, unsigned(error), reasonText(error),
              error == previousError ? " ; identique avant appel" : "");
        stage = Phase::connectFailed;
        recordAttempt(visible, "connect-failed");
        return false;
    }
    const bool lengthRequested = client->setDataLen(251);
    trace("connexion etablie en %lu ms MTU=%u demande DLE 251=%u",
          (unsigned long)(millis() - started), unsigned(client->getMTU()), unsigned(lengthRequested));
    GattReport report;
    const char* failure = configureGatt(report);
    report.detail = failure ? failure : "Canal FF00 prêt, notifications FF01 et FF03 activées.";
    portENTER_CRITICAL(&foundLock);
    lastProfile = report;
    portEXIT_CRITICAL(&foundLock);
    if (failure) {
        trace("GATT echec apres %lu ms : %s", (unsigned long)(millis() - started), failure);
        tx = nullptr;
        client->disconnect();
        stage = Phase::incompatible;
        recordAttempt(visible, "gatt-failed");
        return false;
    }
    // The paper-tested sequence lets the printer publish initial status before the first write.
    vTaskDelay(pdMS_TO_TICKS(800));
    if (!client->isConnected() || preferred.version != selectedVersion.load()) {
        trace("stabilisation interrompue en %lu ms lien=%u selection modifiee=%u", (unsigned long)(millis() - started),
              unsigned(client->isConnected()), unsigned(preferred.version != selectedVersion.load()));
        tx = nullptr;
        if (client->isConnected()) client->disconnect();
        stage = Phase::missing;
        recordAttempt(visible, "link-changed");
        return false;
    }
    preferred.peer = peer;
    if (!stableAddress(peer.address)) preferred.peer.address = {};
    confirmBinding(preferred);
    strlcpy(visible.selected, peer.name, sizeof(visible.selected));
    const int rssi = client->getRssi();
    if (rssi) visible.rssi = rssi;
    recordAttempt(visible, "ready");
    selectInInventory(peer);
    linkMtu = client->getMTU();
    if (rssi) trace("U8 prete apres %lu ms MTU=%u RSSI=%d dBm", (unsigned long)(millis() - started),
                    unsigned(linkMtu.load()), rssi);
    else trace("U8 prete apres %lu ms MTU=%u RSSI indisponible", (unsigned long)(millis() - started),
               unsigned(linkMtu.load()));
    stage = Phase::ready;
    return true;
}

bool connectU8(Target& preferred) {
    const bool direct = stableAddress(preferred.peer.address);
    Discovery visible = discovery();
    strlcpy(visible.selected, preferred.peer.name, sizeof(visible.selected));
    visible.rssi = 127;
    static uint32_t cycle = 0;
    trace("cycle %lu cible=%s depart=%s", (unsigned long)++cycle,
          preferred.peer.name[0] ? preferred.peer.name : "decouverte", direct ? "adresse" : "scan");
    if (direct) {
        visible.source = "address";
        const Binding peer = preferred.peer;
        if (connectPeer(preferred, peer, visible)) return true;
        if (preferred.version != selectedVersion.load()) return false;
    }

    const Phase addressPhase = stage.load();
    stage = Phase::scanning;
    visible.source = "scan";
    recordAttempt(visible, "scanning");
    auto* scan = NimBLEDevice::getScan();
    const uint32_t started = millis();
    trace("scan actif 7000 ms intervalle=90 ms fenetre=60 ms");
    scanEndCode = -1;
    scanState = ScanState::scanning;
    const auto results = scan->getResults(7000);
    const int scanReason = scanEndCode.load();
    if (scanReason == -1) trace("scan revenu sans evenement de fin GAP");
    else if (scanReason == BLE_HS_ENOTSYNCED) trace("scan rappel de resynchronisation NimBLE=%d", scanReason);
    else trace("scan fin GAP raison=%d", scanReason);
    if (scanReason != 0) {
        scanState = ScanState::failed;
        scan->clearResults();
        stage = Phase::missing;
        recordAttempt(visible, "scan-failed");
        return false;
    }
    publishInventory(results, preferred.peer);
    Binding match;
    unsigned matches = 0, named = 0, connectable = 0, ff00 = 0;
    bool seenAddress = false;
    const NimBLEUUID printerService(uint16_t(0xff00));
    visible.count = visible.scanU8 = visible.u8NameBytes = visible.matchedNameBytes = 0;
    visible.u8SuffixHex[0] = 0;
    visible.scanDevices = results.getCount();
    for (int i = 0; i < results.getCount(); ++i) {
        const auto* device = results.getDevice(i);
        const auto advertised = device->getName();
        const auto address = device->getAddress();
        const bool sameAddress = direct && address == NimBLEAddress(preferred.peer.address);
        const auto name = advertisedName(advertised);
        if (device->isConnectable()) ++connectable;
        if (device->isAdvertisingService(printerService)) ++ff00;
        if (!advertised.empty()) ++named;
        if (sameAddress) {
            seenAddress = true;
            visible.rssi = device->getRSSI();
            trace("scan adresse cible vue type=%u RSSI=%d dBm nom annonce=%u", unsigned(preferred.peer.address.type),
                  visible.rssi, unsigned(!advertised.empty()));
        }
        if (advertised.compare(0, 3, "U8_") != 0) continue;
        ++visible.scanU8;
        if (!visible.u8NameBytes || sameAddress ||
            (preferred.peer.name[0] && advertised.compare(0, 10, preferred.peer.name) == 0)) {
            visible.u8NameBytes = advertised.size();
            visible.u8SuffixHex[0] = 0;
            for (size_t j = 10; j < std::min<size_t>(18, advertised.size()); ++j)
                snprintf(visible.u8SuffixHex + (j - 10) * 2, 3, "%02X", unsigned(uint8_t(advertised[j])));
        }
        if (name.empty()) continue;
        if (visible.count < 8) {
            strlcpy(visible.names[visible.count++], name.data(), sizeof(visible.names[0]));
        }
        if (preferred.peer.name[0] && name != preferred.peer.name) continue;
        ++matches;
        match.address = *address.getBase();
        strlcpy(match.name, name.data(), sizeof(match.name));
        visible.matchedNameBytes = advertised.size();
        visible.rssi = device->getRSSI();
    }
    scan->clearResults();
    trace("scan %lu ms appareils=%u nommes=%u connectables=%u FF00=%u prefixeU8=%u correspondances=%u adresseCible=%s",
          (unsigned long)(millis() - started), visible.scanDevices, named, connectable, ff00, visible.scanU8,
          matches, direct ? (seenAddress ? "vue" : "absente") : "inconnue");
    if (preferred.version != selectedVersion.load()) return false;
    if (matches > 1) { stage = Phase::ambiguous; recordAttempt(visible, "ambiguous"); return false; }
    if (!matches) { stage = Phase::missing; recordAttempt(visible, "no-match"); return false; }
    if (direct && NimBLEAddress(match.address) == NimBLEAddress(preferred.peer.address)) {
        stage = addressPhase;
        recordAttempt(visible, "already-tried");
        return false;
    }
    return connectPeer(preferred, match, visible);
}

bool nativePageStream(FILE* source, uint32_t offset, uint32_t length) {
    if (!length || length % pageBytes) return false;
    uint8_t bytes[sizeof(u8::header)];
    for (uint32_t pos = 0; pos < length; pos += pageBytes) {
        if (fseek(source, offset + pos, SEEK_SET) || fread(bytes, 1, sizeof(bytes), source) != sizeof(bytes) ||
            memcmp(bytes, u8::header, sizeof(bytes)) ||
            fseek(source, offset + pos + pageBytes - sizeof(u8::trailer), SEEK_SET) ||
            fread(bytes, 1, sizeof(u8::trailer), source) != sizeof(u8::trailer) ||
            memcmp(bytes, u8::trailer, sizeof(u8::trailer))) return false;
    }
    return !fseek(source, offset, SEEK_SET);
}

Completion stopped(uint32_t id) {
    return {id, Outcome::interrupted, "Envoi interrompu à la demande. Vérifier le papier avant de relancer."};
}

// source is positioned at the first byte of this span. All counters refer to the whole job.
Completion sendPageFile(const Work& work, FILE* source, uint32_t first, uint32_t end, uint32_t length) {
    stage = Phase::sending;
    total = length;
    uint8_t block[maxChunk];
    if (!first) usingCredits = tx->canWriteNoResponse() && sawGrant.load() && flowLimit.load() != 0;
    const bool fast = usingCredits.load();
    bool attempted = first != 0;
    const uint32_t started = millis();
    uint32_t lastProgress = first;
    const auto info = client->getConnInfo();
    trace("travail %lu FF02 %s octets=%lu MTU=%u limiteFF03=%u credits=%u intervalle=%u x1.25ms supervision=%u ms",
          (unsigned long)work.id, fast ? "sans reponse, credits FF03" : "avec reponse",
          (unsigned long)length, unsigned(client->getMTU()), flowLimit.load(), credits.load(),
          unsigned(info.getConnInterval()), unsigned(info.getConnTimeout()) * 10U);
    for (uint32_t sent = first; sent < end;) {
        if (stopPending.load()) return stopped(work.id);
        const uint16_t mtu = client->getMTU();
        if (!client->isConnected() || mtu < 23) {
            trace("travail %lu liaison inutilisable offset=%lu MTU=%u lien=%u", (unsigned long)work.id,
                  (unsigned long)sent, unsigned(mtu), unsigned(client->isConnected()));
            return {work.id, attempted ? Outcome::interrupted : Outcome::error, "Connexion BLE perdue."};
        }
        if (fast) {
            const uint32_t waiting = millis();
            while (!takeCredit()) {
                if (stopPending.load()) return stopped(work.id);
                if (!client->isConnected() || millis() - waiting >= 10000) {
                    trace("travail %lu attente credit FF03 interrompue remis=%lu lien=%u",
                          (unsigned long)work.id, (unsigned long)sent, unsigned(client->isConnected()));
                    return {work.id, attempted ? Outcome::interrupted : Outcome::error,
                            "Crédit FF03 indisponible. Envoi arrêté, vérifier le papier."};
                }
                vTaskDelay(pdMS_TO_TICKS(5) ? pdMS_TO_TICKS(5) : 1);
            }
        } else {
            // Grants that arrive during a legacy transfer must not accumulate for a later job.
            takeCredit();
        }
        const size_t cap = fast ? std::min<size_t>(sizeof(block), flowLimit.load()) : legacyChunk;
        const size_t count = std::min<size_t>({cap, size_t(mtu - 3), size_t(pageBytes - sent % pageBytes)});
        if (fread(block, 1, count, source) != count) {
            trace("travail %lu lecture locale en echec offset=%lu taille=%u",
                  (unsigned long)work.id, (unsigned long)sent, unsigned(count));
            return {work.id, attempted ? Outcome::interrupted : Outcome::error, "Lecture du document interrompue."};
        }
        const bool pageEnd = (sent + count) % pageBytes == 0;
        {
            // Reserve exactly one write. Never hold the mutex during a synchronous ATT operation.
            const std::lock_guard<std::mutex> lock(workMutex);
            if (stopPending.load()) return stopped(work.id);
            if (sent + count == length) stopClosed = true;
        }
        const uint32_t lastEnd = pageEnd ? endNotices.load() : 0;
        attempted = true;
        if (!tx->writeValue(block, count, !fast)) {
            trace("travail %lu FF02 %s offset=%lu taille=%u lien=%u apres %lu ms",
                  (unsigned long)work.id, fast ? "commande en echec" : "sans acquittement",
                  (unsigned long)sent, unsigned(count), unsigned(client->isConnected()),
                  (unsigned long)(millis() - started));
            return {work.id, Outcome::interrupted, "Écriture BLE non confirmée. Vérifier la feuille avant de relancer."};
        }
        sent += count;
        submitted = sent;
        if (!fast) acknowledged = sent;
        if (sent - lastProgress >= 64 * 1024 || sent == end) {
            trace("travail %lu FF02 %s=%lu/%lu apres %lu ms", (unsigned long)work.id,
                  fast ? "remis au controleur" : "acquittes", (unsigned long)sent,
                  (unsigned long)length, (unsigned long)(millis() - started));
            lastProgress = sent;
        }
        if (pageEnd) {
            const uint32_t start = millis();
            const uint32_t timeout = 30000; // A buffered page can finish well after its last radio write.
            while (!stopPending.load() && client->isConnected() && endNotices.load() == lastEnd && millis() - start < timeout)
                vTaskDelay(pdMS_TO_TICKS(20));
            const bool pageNotice = endNotices.load() != lastEnd;
            trace("travail %lu page=%lu FF01 fin AA=%u attente=%lu ms lien=%u", (unsigned long)work.id,
                  (unsigned long)(sent / pageBytes), unsigned(pageNotice), (unsigned long)(millis() - start),
                  unsigned(client->isConnected()));
            if (stopPending.load()) return stopped(work.id);
            if (sent < length && !pageNotice)
                return {work.id, Outcome::interrupted, "La U8 n’a pas signalé la fin de page. Vérifier la feuille."};
            if (sent == end && pageNotice)
                return {work.id, Outcome::transmitted, fast ?
                    "Blocs remis au contrôleur, fin de page AA reçue de la U8. Vérifier le papier." :
                    "Blocs BLE acquittés, notification finale AA reçue. Vérifier le papier."};
            if (sent == end) break;
        }
        if (!fast) vTaskDelay(pdMS_TO_TICKS(4) ? pdMS_TO_TICKS(4) : 1);
    }
    return {work.id, Outcome::unconfirmed, fast ?
        "Blocs remis au contrôleur, fin de page AA non reçue. Réception à vérifier sur la U8." :
        "Tous les blocs BLE sont acquittés. Fin de page AA non reçue, vérifier le papier."};
}

Completion renderFailure(const Work& work, u8Raster::Result code) {
    using u8Raster::Result;
    if (code == Result::interrupted) return stopped(work.id);
    const char* reason = "Document raster invalide ou incomplet.";
    switch (code) {
    case Result::unsupported: reason = "Format ou paramètres raster non pris en charge."; break;
    case Result::limitExceeded: reason = "Le nombre de pages dépasse la limite du compteur de transfert."; break;
    case Result::writeError: reason = "Écriture du fichier temporaire de page impossible."; break;
    case Result::readError: reason = "Lecture du document ou de la page temporaire impossible."; break;
    case Result::outOfMemory: reason = "Mémoire de travail insuffisante pour convertir la page."; break;
    default: break;
    }
    return {work.id, submitted.load() ? Outcome::interrupted : Outcome::error, reason};
}

bool releasePageFile() {
    ++renderEpoch;
    const bool removed = unlink(renderedPath) == 0 || errno == ENOENT;
    ++renderEpoch;
    return removed;
}

Completion sendRaster(const Work& work, FILE* source) {
    using u8Raster::Result;
    const auto cancel = [] { return stopPending.load(); };
    const auto quality = work.photoQuality ? u8Raster::Quality::high : u8Raster::Quality::normal;
    u8Raster::PageCursor cursor;
    stage = Phase::rendering;
    const Result checked = cursor.prepare(source, work.offset, work.length, cancel);
    trace("travail %lu validation raster resultat=%d pages=%u", (unsigned long)work.id, int(checked), cursor.pages());
    if (checked != Result::ok) return renderFailure(work, checked);
    const uint32_t length = cursor.pages() * pageBytes;
    total = length;
    if (work.renderBudget < pageBytes)
        return {work.id, Outcome::error, "Espace libre insuffisant pour une page U8."};
    if (!releasePageFile()) return renderFailure(work, Result::writeError);

    for (unsigned page = 1; page <= cursor.pages(); ++page) {
        if (cancel()) return stopped(work.id);
        stage = Phase::rendering;
        const uint32_t started = millis();
        FILE* output = fopen(renderedPath, "wb");
        if (!output) return renderFailure(work, Result::writeError);
        Result rendered = cursor.next(output, cancel, quality);
        if (fclose(output) && rendered == Result::ok) rendered = Result::writeError;
        trace("travail %lu conversion page=%u/%u resultat=%d en %lu ms",
              (unsigned long)work.id, page, cursor.pages(), int(rendered), (unsigned long)(millis() - started));
        if (rendered != Result::ok) return renderFailure(work, rendered);
        if (cancel()) return stopped(work.id);

        FILE* input = fopen(renderedPath, "rb");
        if (!input) return renderFailure(work, Result::readError);
        const uint32_t end = page * pageBytes;
        const Completion result = nativePageStream(input, 0, pageBytes)
            ? sendPageFile(work, input, end - pageBytes, end, length)
            : renderFailure(work, Result::readError);
        fclose(input);
        if (result.outcome != Outcome::transmitted || page == cursor.pages()) return result;
        // Free the committed LittleFS blocks before allocating the next page (copy-on-write).
        if (!releasePageFile()) return renderFailure(work, Result::writeError);
    }
    return renderFailure(work, Result::badDocument);
}

Completion process(const Work& work) {
    if (stopPending.load()) return stopped(work.id);
    FILE* source = fopen(work.path, "rb");
    if (!source) return {work.id, Outcome::error, "Document en mémoire flash inaccessible."};
    Completion result;
    if (work.raster) {
        result = sendRaster(work, source);
        if (!releasePageFile() && result.outcome == Outcome::transmitted)
            result = {work.id, Outcome::interrupted, "Page transmise. Nettoyage du fichier temporaire impossible."};
    } else if (nativePageStream(source, work.offset, work.length)) {
        result = sendPageFile(work, source, 0, work.length, work.length);
    } else {
        result = {work.id, Outcome::error, "Flux U8 A4 incomplet ou non reconnu."};
    }
    fclose(source);
    return result;
}

void runRequestedScan(const Target& preferred) {
    if (scanState.load() != ScanState::requested) return;
    constexpr uint32_t duration = 3000;
    auto* scan = NimBLEDevice::getScan();
    {
        const std::lock_guard<std::mutex> lock(workMutex);
        if (activeId) { scanState = ScanState::preempted; return; }
        scanState = ScanState::scanning;
        scanEndCode = -1;
    }
    // Keep the existing GATT connection. The controller may decline this GAP operation.
    if (!scan->start(duration)) { scanState = ScanState::failed; return; }
    const uint32_t started = millis();
    bool preempt = false;
    for (;;) {
        {
            const std::lock_guard<std::mutex> lock(workMutex);
            preempt = activeId != 0;
        }
        const int reason = scanEndCode.load();
        if (!preempt && reason == 0) {
            publishInventory(scan->getResults(), preferred.peer);
            scan->clearResults();
            return;
        }
        if (preempt || reason != -1 || millis() - started > duration + 1000) {
            // NimBLE stop() cancels discovery synchronously without disconnecting the GATT peer.
            if (!scan->isScanning() || scan->stop()) {
                scan->clearResults();
                scanState = preempt ? ScanState::preempted : ScanState::failed;
                return;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

void worker(void*) {
    Target preferred;
    loadTarget(preferred);
#if U8_WROOM4 && defined(ARDUINO_ARCH_ESP32)
    trace("avant init BLE heap=%lu plus grand bloc=%lu", (unsigned long)ESP.getFreeHeap(),
          (unsigned long)ESP.getMaxAllocHeap());
#endif
    const bool initialized = NimBLEDevice::init(U8_WROOM4 ? "UPrint ESP32" : "UPrint C6");
    if (!initialized || !(client = NimBLEDevice::createClient())) {
        trace(initialized ? "creation du client BLE en echec" : "initialisation NimBLE en echec");
        stage = Phase::offline;
        vTaskDelete(nullptr);
        return;
    }
#if U8_WROOM4 && defined(ARDUINO_ARCH_ESP32)
    trace("apres init BLE heap=%lu plus grand bloc=%lu", (unsigned long)ESP.getFreeHeap(),
          (unsigned long)ESP.getMaxAllocHeap());
#endif
    NimBLEDevice::setMTU(247);
    client->setClientCallbacks(&linkCallbacks, false);
    client->setConnectionParams(12, 24, 0, 800);
    client->setConnectTimeout(5000);
    auto* scan = NimBLEDevice::getScan();
    scan->setScanCallbacks(&scanCallbacks, false);
    scan->setActiveScan(true);
    scan->setInterval(90);
    scan->setWindow(60);
    trace("client initialise MTU demande=247 delai connexion=5000 ms");
    uint32_t nextScan = 0;
    for (;;) {
        Target requested;
        if (xQueueReceive(selections, &requested, 0)) {
            const bool sameName = strcmp(preferred.peer.name, requested.peer.name) == 0;
            if (sameName && !stableAddress(requested.peer.address))
                requested.peer.address = preferred.peer.address;
            preferred = requested;
            selectInInventory(preferred.peer);
            trace("selection appliquee=%s adresse stable=%u", preferred.peer.name,
                  unsigned(stableAddress(preferred.peer.address)));
            Discovery visible;
            strlcpy(visible.selected, preferred.peer.name, sizeof(visible.selected));
            saveDiscovery(visible);
            tx = nullptr;
            stage = Phase::connecting;
            appliedVersion = requested.version;
            nextScan = 0;
        }
        runRequestedScan(preferred);
        if (!client->isConnected() || !tx) {
            tx = nullptr;
            if (stage == Phase::ready) stage = Phase::missing;
            if (!nextScan || int32_t(millis() - nextScan) >= 0) {
                if (client->isConnected()) {
                    // GAP termination is asynchronous. Let the old link close before attempting the new target.
                    client->disconnect();
                    nextScan = millis() + 250;
                } else {
                    const uint32_t started = millis();
                    const bool connected = connectU8(preferred);
                    trace("fin du cycle en %lu ms resultat=%s%s", (unsigned long)(millis() - started),
                          discovery().lastResult, connected ? "" : " prochain essai dans 5500 ms");
                    nextScan = millis() + 5500;
                }
            }
        }
        Work job;
        if (xQueueReceive(requests, &job, pdMS_TO_TICKS(100))) {
            const uint32_t started = millis();
            auto result = client->isConnected() && tx && preferred.version == selectedVersion.load() ? process(job) :
                Completion{job.id, Outcome::error, "Connexion perdue avant le début du travail."};
            {
                const std::lock_guard<std::mutex> lock(workMutex);
                if (stopPending.load()) result = stopped(job.id);
                stopClosed = true;
            }
            trace("travail %lu fin en %lu ms : %s", (unsigned long)job.id, (unsigned long)(millis() - started),
                  result.message);
            stage = client->isConnected() && tx ? Phase::ready : Phase::missing;
            xQueueSend(completions, &result, portMAX_DELAY);
        }
    }
}
}

bool validName(const char* name) {
    return name && !canonicalName(name).empty();
}
void begin() {
    traces = xQueueCreate(U8_WROOM4 ? 12 : 24, sizeof(TraceLine));
    requests = xQueueCreate(1, sizeof(Work));
    completions = xQueueCreate(1, sizeof(Completion));
    selections = xQueueCreate(1, sizeof(Target));
    if (!requests || !completions || !selections ||
        xTaskCreate(worker, "u8-ble", 8192, nullptr, 1, nullptr) != pdPASS) {
        stage = Phase::offline;
        trace("creation de la tache ou des files de travaux en echec");
    }
}
Phase phase() { return selectedVersion.load() == appliedVersion.load() ? stage.load() : Phase::connecting; }
bool ready() {
    const Phase current = phase();
    return current == Phase::ready || current == Phase::rendering || current == Phase::sending;
}
uint32_t bytesSent() { return acknowledged.load(); }
uint32_t bytesSubmitted() { return submitted.load(); }
bool creditMode() { return usingCredits.load(); }
uint32_t renderGeneration() { return renderEpoch.load(); }
uint32_t bytesTotal() { return total.load(); }
uint16_t mtu() { return ready() ? linkMtu.load() : 0; }
bool start(const Work& work) {
    const std::lock_guard<std::mutex> lock(workMutex);
    if (!work.id || activeId || phase() != Phase::ready || !requests) return false;
    activeId = work.id;
    stopClosed = false;
    stopPending = false;
    acknowledged = 0;
    submitted = 0;
    usingCredits = false;
    total = 0;
    if (xQueueSend(requests, &work, 0)) {
        ScanState pending = ScanState::requested;
        scanState.compare_exchange_strong(pending, ScanState::preempted);
        return true;
    }
    activeId = 0;
    return false;
}
bool requestStop(uint32_t id) {
    const std::lock_guard<std::mutex> lock(workMutex);
    if (!id || id != activeId || stopClosed) return false;
    stopPending = true;
    return true;
}
bool take(Completion& result) {
    const std::lock_guard<std::mutex> lock(workMutex);
    if (!completions || !xQueueReceive(completions, &result, 0)) return false;
    activeId = 0;
    return true;
}
void readInventory(Inventory& out) {
    static constexpr const char* status[] = {"idle", "requested", "scanning", "complete", "preempted", "failed"};
    const std::lock_guard<std::mutex> lock(inventoryMutex);
    out = lastInventory;
    out.status = status[static_cast<unsigned>(scanState.load())];
}
ScanRequest requestScan() {
    const std::lock_guard<std::mutex> lock(workMutex);
    const auto current = phase();
    if (!requests || current == Phase::starting || current == Phase::offline) return ScanRequest::unavailable;
    if (activeId) return ScanRequest::busy;
    const auto state = scanState.load();
    if (state == ScanState::requested || state == ScanState::scanning || current == Phase::scanning)
        return ScanRequest::alreadyRunning;
    scanState = ScanState::requested;
    return ScanRequest::accepted;
}
bool takeTrace(char* dst, size_t capacity) {
    if (!dst || !capacity || !traces) return false;
    const auto lost = droppedTraces.exchange(0);
    if (lost) {
        snprintf(dst, capacity, "BLE t=%lu ms journal sature : %lu lignes perdues", (unsigned long)millis(),
                 (unsigned long)lost);
        return true;
    }
    TraceLine line;
    if (!xQueueReceive(traces, &line, 0)) return false;
    strlcpy(dst, line.text, capacity);
    return true;
}
bool validAddress(const char* address, uint8_t addressType) {
    ble_addr_t value{};
    return parseAddress(address, addressType, value);
}
bool selectPrinter(const char* name, const char* address, uint8_t addressType) {
    if (!selections || stage == Phase::offline || !validName(name)) return false;
    Target selection;
    if (address && !parseAddress(address, addressType, selection.peer.address)) return false;
    strlcpy(selection.peer.name, name, sizeof(selection.peer.name));
    const std::lock_guard<std::mutex> lock(configMutex);
    if (!openConfig()) { trace("NVS selection impossible"); return false; }
    Binding pending, previous;
    const bool hasPending = readBinding("intent1", pending);
    // Re-selecting a name alone should retain its previously supplied or confirmed stable address.
    if (!address) {
        if (hasPending && !strcmp(pending.name, name)) selection.peer.address = pending.address;
        else if (readBinding("peer1", previous) && !strcmp(previous.name, name))
            selection.peer.address = previous.address;
    }
    if (!hasPending || memcmp(&pending, &selection.peer, sizeof(pending)) != 0) {
        if (config.putBytes("intent1", &selection.peer, sizeof(selection.peer)) != sizeof(selection.peer)) {
            trace("NVS echec de sauvegarde de la selection");
            return false;
        }
    }
    trace("NVS selection demandee=%s adresse fournie=%u", selection.peer.name, unsigned(address != nullptr));
    selection.version = ++selectedVersion;
    return xQueueOverwrite(selections, &selection) == pdPASS;
}
Discovery discovery() {
    portENTER_CRITICAL(&foundLock);
    const Discovery value = found;
    portEXIT_CRITICAL(&foundLock);
    return value;
}
GattReport lastGatt() {
    portENTER_CRITICAL(&foundLock);
    const auto value = lastProfile;
    portEXIT_CRITICAL(&foundLock);
    return value;
}
const char* description() {
    switch (phase()) {
    case Phase::starting: return "Initialisation du Bluetooth.";
    case Phase::scanning: return "Recherche de la U8 en Bluetooth.";
    case Phase::missing:
        return !strcmp(discovery().lastResult, "no-match")
            ? "Le dernier scan Bluetooth n’a trouvé aucune annonce correspondant à la U8 choisie."
            : "La liaison Bluetooth avec la U8 est interrompue.";
    case Phase::ambiguous: return "Plusieurs U8 sont visibles. Indiquez le nom BLE de votre imprimante.";
    case Phase::connecting: return "Connexion à la U8 en Bluetooth.";
    case Phase::connectFailed: return "La connexion Bluetooth à la U8 a échoué. Le journal indique le code et la durée de la tentative.";
    case Phase::incompatible: return lastGatt().detail;
    case Phase::ready: return "U8 connectée en BLE, prête à recevoir des pages.";
    case Phase::rendering: return "Conversion du document en pages U8.";
    case Phase::sending: return "Envoi de la page à la U8 en BLE.";
    default: return "Bluetooth indisponible sur la carte.";
    }
}
}
