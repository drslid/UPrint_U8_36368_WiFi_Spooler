#include <Arduino.h>
#include <NetworkServer.h>
#include <WiFi.h>
#include <esp_mac.h>
#include <esp_timer.h>
#include <http_parser.h>
#include <lwip/sockets.h>
#include <mbedtls/sha1.h>
#include <mdns.h>
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <memory>
#include <new>
#include <string>
#include "ipp_protocol.h"
#include "board_profile.h"
#include "ipp_service.h"
#include "raster_stream.h"
#include "spooler.h"

namespace {
constexpr uint32_t uploadIdleMs = 180000;
constexpr uint32_t reportIntervalMs = 15000;
NetworkServer listener(631, 3);
IPAddress address;
String uri;
bool advertised;
bool changingNetwork;
const char* lastStartIssue = nullptr;
uint32_t lastNetworkCheck, lastStart, lastParallelCheck;
char hostname[32], instance[32], uuid[46];
// Counters survive the rolling event log and reveal where a client stopped.
// Only protocol metadata is retained.
struct {
    uint32_t tcp = 0, headers = 0, queries = 0, validations = 0, prints = 0;
    uint32_t earlyCloses = 0, tlsStarts = 0, lastTcpAt = 0, lastOpAt = 0, lastErrorAt = 0;
    uint16_t lastOp = 0, lastHttpError = 0, lastIppError = 0;
} traffic;
uint32_t lastQueryLog = 0, lastEarlyLog = 0;

bool identity() {
    // The C6 returns an eight-byte EUI-64. Keep the published six-byte name stable.
    uint8_t mac[8]{};
    if (esp_efuse_mac_get_default(mac) != ESP_OK) return false;
    snprintf(hostname, sizeof(hostname), "uprint-u8-%02x%02x%02x%02x%02x%02x",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    snprintf(instance, sizeof(instance), "UPrint U8 - %02X%02X%02X", mac[3], mac[4], mac[5]);
    // UUIDv5, DNS namespace, stable across firmware updates and DHCP leases.
    uint8_t name[64] = {0x6b,0xa7,0xb8,0x10,0x9d,0xad,0x11,0xd1,0x80,0xb4,0x00,0xc0,0x4f,0xd4,0x30,0xc8};
    int n = snprintf(reinterpret_cast<char*>(name + 16), sizeof(name) - 16, "%s.local", hostname);
    uint8_t d[20];
    if (mbedtls_sha1(name, 16 + n, d) != 0) return false;
    d[6] = (d[6] & 15) | 0x50;
    d[8] = (d[8] & 63) | 0x80;
    snprintf(uuid, sizeof(uuid), "urn:uuid:%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
             d[0],d[1],d[2],d[3],d[4],d[5],d[6],d[7],d[8],d[9],d[10],d[11],d[12],d[13],d[14],d[15]);
    return true;
}

void closeConnections(const char* interruption);

bool advertise() {
    if (mdns_init() != ESP_OK) return false;
    const String adminUrl = "http://" + address.toString() + "/";
    mdns_txt_item_t txt[] = {
        {"txtvers", "1"}, {"qtotal", "1"}, {"rp", "ipp/print"},
        {"ty", "UPrint U8"}, {"product", "(UPrint U8 36368)"},
        {"adminurl", adminUrl.c_str()}, {"UUID", uuid + 9},
        {"pdl", "image/urf,image/pwg-raster"},
        {"URF", "V1.4,CP1,PQ4-5,RS300,W8"}, {"Color", "F"}, {"Duplex", "F"}
    };
    if (mdns_hostname_set(hostname) == ESP_OK &&
        mdns_service_add(instance, "_ipp", "_tcp", 631, txt, sizeof(txt)/sizeof(txt[0])) == ESP_OK &&
        mdns_service_subtype_add_for_host(instance, "_ipp", "_tcp", nullptr, "_universal") == ESP_OK) return true;
    mdns_free();
    return false;
}

void reportStartIssue(const char* message) {
    if (!lastStartIssue || strcmp(lastStartIssue, message)) logSpoolerEvent(message);
    lastStartIssue = message;
}

void updateNetwork(uint32_t now) {
    if (now - lastNetworkCheck < 250) return;
    lastNetworkCheck = now;
    const IPAddress ip = WiFi.status() == WL_CONNECTED ? WiFi.localIP() : IPAddress(uint32_t(0));
    if (address != ip) {
        closeConnections("changement de connexion réseau");
        if (listener)
            logSpoolerEvent(advertised ? "[IPP] Écoute interrompue ; annonce DNS-SD retirée."
                                       : "[IPP] Écoute interrompue.");
        if (listener) listener.end();
        if (advertised) mdns_free();
        advertised = false;
        uri = "";
        address = ip;
        lastStartIssue = nullptr;
        lastStart = now - 5000;
    }
    if (!uint32_t(ip) || advertised || now - lastStart < 5000) return;
    lastStart = now;
    if (!uuid[0] && !identity()) return reportStartIssue("[IPP] Identité du service indisponible.");
    if (!listener) listener.begin();
    if (!listener) return reportStartIssue("[IPP] Impossible d’écouter sur le port 631.");
    uri = "ipp://" + ip.toString() + ":631/ipp/print";
    advertised = advertise();
    if (!advertised) return reportStartIssue("[IPP] Écoute sur le port 631 ; échec de l’annonce DNS-SD.");
    lastStartIssue = nullptr;
    logSpoolerEvent("[IPP] Écoute sur le port 631 ; annonce DNS-SD enregistrée.");
}

// Only IPP attributes occupy this buffer. The HTTP parser delivers the following
// document in decoded chunks, even when its first bytes share the attributes' packet.
struct Exchange {
    http_parser parser{};
    std::string path, field, value, type, expect, transfer, encoding;
    bool inValue = false, messageDone = false, attributesDone = false, receiving = false, fixedLength = false;
    bool sawData = false, sawHeaders = false, notedParallelQuery = false;
    uint64_t bodyLength = 0;
    ipp::Request operation;
    uint16_t failure = 0;
    uint16_t wireOp = 0;
    bool depositSeen = false;
    bool photoDefault = false, forcePhoto = false;
    uint32_t documentBytes = 0, storedBytes = 0;
    uint32_t lastReport = 0;
    uint8_t urfHeader[44]{};
    char sizeDetail[112]{};
    const char* failureDetail = nullptr;
    size_t cursor = 8, headerBytes = 0, inputSize = 0;
    int error = 0;
};

struct Connection {
    Exchange req;
    u8Raster::Stream raster;
    NetworkClient client;
    uint8_t input[ipp::maxAttributes];
    bool active = false, responded = false;
    uint32_t started = 0, activity = 0, replyTime = 0;

    void start(NetworkClient peer, bool photoDefault, bool forcePhoto, uint32_t now);
    void poll(uint32_t now);
    void closeClient(const char* interruption = nullptr);
    void discardDocument();
    uint16_t storageStatus(ippQueue::Result result, const char* phase);
    void logResult(uint16_t status, uint32_t committedId, const std::vector<ipp::Job>& jobs);
    bool validResource();
    void logUploadStart();
    void inspectUrf(const uint8_t* data, size_t size);
    void logUploadProgress(uint32_t now);
    void consumeBody(const uint8_t* data, size_t size);
    static bool saveRaster(void* context, const uint8_t* data, size_t size);
    void rasterStatus(u8Raster::Result result);
    int appendHeader(std::string& to, const char* p, size_t n, size_t limit);
    void finishField();
    int headersComplete(http_parser* parser);
    void httpError(int code, const char* detail = "requête HTTP incomplète ou mal formée");
};
Connection primary;
std::unique_ptr<Connection> parallel;

void closeConnections(const char* interruption) {
    primary.closeClient(interruption);
    if (parallel) parallel->closeClient(interruption);
    parallel.reset();
}

void Connection::discardDocument() {
    if (req.receiving) ippQueue::abort();
    raster.reset();
    req.receiving = false;
}

const char* operationName(uint16_t op) {
    switch (op) {
    case ipp::printJob: return "Print-Job";
    case 3: return "Print-URI";
    case ipp::validateJob: return "Validate-Job";
    case 5: return "Create-Job";
    case 6: return "Send-Document";
    case 7: return "Send-URI";
    case ipp::cancelJob: return "Cancel-Job";
    case ipp::getJob: return "Get-Job-Attributes";
    case ipp::getJobs: return "Get-Jobs";
    case ipp::getPrinter: return "Get-Printer-Attributes";
    default: return "opération";
    }
}

void Connection::closeClient(const char* interruption) {
    if (active && !responded && req.depositSeen && interruption) {
        char line[160];
        snprintf(line, sizeof(line), "[IPP] %s interrompu : %lu octets source, %lu octets PWG en %lu s, sans données depuis %lu s : %s.",
                 operationName(req.wireOp), (unsigned long)req.documentBytes,
                 (unsigned long)req.storedBytes,
                 (unsigned long)((millis() - started) / 1000), (unsigned long)((millis() - activity) / 1000), interruption);
        logSpoolerEvent(line);
    } else if (active && !responded && interruption && !req.wireOp) {
        ++traffic.earlyCloses;
        if (traffic.earlyCloses == 1 || millis() - lastEarlyLog >= 30000) {
            lastEarlyLog = millis();
            char line[180];
            const char* stage = req.sawHeaders ? "en-têtes HTTP reçus, corps IPP incomplet" :
                                req.sawData ? "en-têtes HTTP incomplets" : "aucun octet HTTP";
            snprintf(line, sizeof(line), "[IPP] Connexion fermée avant l’opération IPP (%s) : %s.", stage, interruption);
            logSpoolerEvent(line);
        }
    }
    discardDocument();
    if (active) client.stop();
    active = false;
}

uint16_t Connection::storageStatus(ippQueue::Result result, const char* phase) {
    using R = ippQueue::Result;
    switch (result) {
    case R::ok:          return 0;
    case R::notFound:    return ipp::notFound;
    case R::notPossible: return ipp::notPossible;
    case R::tooLarge:    return ipp::tooLarge;
    case R::badDocument: return ipp::badDocument;
    case R::invalid:     req.failureDetail = "enregistrement de file invalide"; return ipp::badRequest;
    case R::busy:        return ipp::busy;
    case R::full:
        req.failureDetail = req.receiving ? "espace insuffisant ou écriture du PWG monochrome incomplète" :
                                          "capacité de la file ou du stockage épuisée";
        return ipp::notAccepting;
    case R::unavailable: req.failureDetail = phase; return ipp::notAccepting;
    }
    return ipp::internalError;
}

const char* statusReason(uint16_t status) {
    switch (status) {
    case ipp::badRequest: return "requête IPP mal formée";
    case ipp::notFound: return "travail ou ressource introuvable";
    case ipp::notPossible: return "l’état du travail ne permet pas cette opération";
    case ipp::tooLarge: return "document supérieur à la limite du stockage IPP";
    case ipp::badFormat: return "format de document non pris en charge";
    case ipp::unsupportedAttributes: return "attribut ou valeur non pris en charge";
    case 0x040d: return "jeu de caractères non pris en charge";
    case 0x040f: return "compression non prise en charge";
    case ipp::badDocument: return "document vide ou signature de fichier invalide";
    case 0x0501: return "opération non prise en charge";
    case 0x0503: return "version IPP non prise en charge";
    case ipp::notAccepting: return "file indisponible pour le dépôt";
    case ipp::busy: return "autre dépôt en cours";
    default: return "erreur interne";
    }
}

void Connection::logResult(uint16_t status, uint32_t committedId, const std::vector<ipp::Job>& jobs) {
    const uint16_t op = req.operation.op;
    const bool success = status < 0x0100;
    if (!success) {
        traffic.lastIppError = status;
        traffic.lastErrorAt = millis();
    }
    if (success && (op == ipp::getPrinter || op == ipp::getJob || op == ipp::getJobs)) return;
    char line[192];
    if (!success) {
        snprintf(line, sizeof(line), "[IPP] %s (0x%04X) refusé, statut 0x%04X : %s.",
                 operationName(op), unsigned(op), unsigned(status),
                 req.failureDetail ? req.failureDetail : statusReason(status));
    } else if (committedId) {
        const auto job = std::find_if(jobs.begin(), jobs.end(), [committedId](const ipp::Job& j) {
            return j.id == committedId;
        });
        if (job == jobs.end()) return;
        snprintf(line, sizeof(line), "[IPP] Print-Job (0x0002), statut 0x%04X : travail %lu, %s, %lu octets source, %lu octets PWG stockés en %lu s, qualité IPP %u%s.",
                 unsigned(status), (unsigned long)job->id, job->format.c_str(), (unsigned long)job->size, (unsigned long)job->storedBytes,
                 (unsigned long)((millis() - started) / 1000), unsigned(job->printQuality),
                 job->photoOverride ? ", tramage Photo imposé" : "");
    } else {
        snprintf(line, sizeof(line), "[IPP] %s (0x%04X), statut 0x%04X : %s.",
                 operationName(op), unsigned(op), unsigned(status),
                 op == ipp::cancelJob ? "annulation enregistrée" : "validation acceptée");
    }
    logSpoolerEvent(line);
}

bool Connection::validResource() {
    if (req.path == "/ipp/print") return true;
    if (req.path == "/") return req.operation.op == ipp::getPrinter;
    return (req.operation.op == ipp::getJob || req.operation.op == ipp::cancelJob) &&
           req.path == "/ipp/print/" + std::to_string(req.operation.jobId);
}

void Connection::logUploadStart() {
    char length[90], line[200];
    if (req.fixedLength)
        snprintf(length, sizeof(length), "Content-Length=%llu, document=%llu octets",
                 (unsigned long long)req.bodyLength, (unsigned long long)(req.bodyLength - req.inputSize));
    else strlcpy(length, "chunked, taille du document inconnue", sizeof(length));
    const auto& op = req.operation;
    snprintf(line, sizeof(line), "[IPP] Dépôt %.*s ; %s ; résolution IPP %u ppp ; Expect 100-continue=%s.",
             int(op.format.size()), op.format.data(), length, unsigned(op.resolutionDpi),
             req.expect.empty() ? "non" : "oui");
    logSpoolerEvent(line);
    req.lastReport = millis();
}

void Connection::inspectUrf(const uint8_t* data, size_t size) {
    if (req.operation.format != "image/urf" || req.documentBytes >= sizeof(req.urfHeader)) return;
    const auto count = std::min<size_t>(size, sizeof(req.urfHeader) - req.documentBytes);
    memcpy(req.urfHeader + req.documentBytes, data, count);
    if (req.documentBytes + count < sizeof(req.urfHeader) || memcmp(req.urfHeader, "UNIRAST\0", 8)) return;
    auto read32 = [](const uint8_t* p) {
        return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
    };
    const auto* page = req.urfHeader + 12;
    char line[160];
    snprintf(line, sizeof(line), "[IPP] URF page 1 : %lu x %lu pixels, %lu ppp réels, %u bits/pixel, espace couleur %u.",
             (unsigned long)read32(page + 12), (unsigned long)read32(page + 16), (unsigned long)read32(page + 20),
             unsigned(page[0]), unsigned(page[1]));
    logSpoolerEvent(line);
}

void Connection::logUploadProgress(uint32_t now) {
    if (!req.receiving || now - req.lastReport < reportIntervalMs) return;
    req.lastReport = now;
    char line[150];
    snprintf(line, sizeof(line), "[IPP] Réception : %lu octets source, %lu octets PWG stockés en %lu s ; sans données depuis %lu s.",
             (unsigned long)req.documentBytes, (unsigned long)req.storedBytes, (unsigned long)((now - started) / 1000),
             (unsigned long)((now - activity) / 1000));
    logSpoolerEvent(line);
#if U8_WROOM4 && defined(ARDUINO_ARCH_ESP32)
    if (now - activity >= reportIntervalMs) {
        snprintf(line, sizeof(line), "[IPP] Attente réseau : heap=%lu, plus grand bloc=%lu, minimum=%lu.",
                 (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getMaxAllocHeap(), (unsigned long)ESP.getMinFreeHeap());
        logSpoolerEvent(line);
    }
#endif
}

void Connection::consumeBody(const uint8_t* data, size_t size) {
    if (!req.attributesDone) {
        const size_t previous = req.inputSize;
        const size_t count = std::min(size, ipp::maxAttributes - previous);
        memcpy(input + previous, data, count);
        req.inputSize += count;
        if (previous < 8 && req.inputSize >= 8) {
            req.wireOp = (uint16_t(input[2]) << 8) | input[3];
            traffic.lastOp = req.wireOp;
            traffic.lastOpAt = millis();
            if (req.wireOp == ipp::getPrinter) {
                ++traffic.queries;
                if (traffic.queries == 1 || millis() - lastQueryLog >= 60000) {
                    lastQueryLog = millis();
                    logSpoolerEvent("[IPP] Consultation des capacités reçue (Get-Printer-Attributes).");
                }
            } else if (req.wireOp == ipp::validateJob) ++traffic.validations;
            else if (req.wireOp == ipp::printJob) ++traffic.prints;
            req.depositSeen = req.wireOp >= 2 && req.wireOp <= 7 && req.wireOp != ipp::validateJob;
            if (req.depositSeen) {
                char line[100];
                snprintf(line, sizeof(line), "[IPP] Début de dépôt %s (0x%04X), IPP %u.%u.",
                         operationName(req.wireOp), unsigned(req.wireOp), unsigned(input[0]), unsigned(input[1]));
                logSpoolerEvent(line);
            }
        }
        const auto end = ipp::findEnd(input, req.inputSize, req.cursor);
        if (end == ipp::Parse::incomplete) return;
        req.attributesDone = true;
        const bool malformed = end == ipp::Parse::malformed;
        if (!malformed) req.inputSize = req.cursor;
        req.operation = ipp::parse(input, req.inputSize, malformed, req.photoDefault, ippQueue::sourceLimit());
        req.failure = req.operation.status;
        auto* other = this == &primary ? parallel.get() : &primary;
        if (other && other->req.receiving) {
            if (!other->req.notedParallelQuery) {
                char msg[110];
                snprintf(msg, sizeof(msg), "[IPP] Connexion parallèle pendant un dépôt : %s (0x%04X).",
                         operationName(req.wireOp), unsigned(req.wireOp));
                logSpoolerEvent(msg);
                other->req.notedParallelQuery = true;
            }
            if (!req.failure && req.operation.op == ipp::printJob) {
                req.failure = ipp::busy;
                req.failureDetail = "un dépôt est déjà en cours";
            }
        }
        if (malformed) req.failureDetail = "attributs IPP invalides ou supérieurs à 8 Kio";
        else if (req.failure == ipp::tooLarge) req.failureDetail = "trop d’attributs IPP non pris en charge";
        if (!req.failure && !validResource()) {
            req.failure = ipp::notFound;
            req.failureDetail = "chemin HTTP incompatible avec l’opération";
        }
        if (req.failure) return;
        const size_t used = req.cursor - previous;
        data += used;
        size -= used;
        if (req.operation.op == ipp::printJob) {
            if (changingNetwork) {
                req.failure = ipp::notAccepting;
                req.failureDetail = "changement de réseau Wi-Fi en cours";
                return;
            }
            logUploadStart();
            if (req.fixedLength && req.bodyLength > uint64_t(req.inputSize) + ippQueue::sourceLimit()) {
                req.failure = ipp::tooLarge;
                return;
            }
            req.failure = storageStatus(ippQueue::begin(req.operation.name, req.operation.format, req.operation.owner,
                                                       req.operation.resolutionDpi, req.operation.printQuality,
                                                       req.forcePhoto && req.operation.printQuality != ipp::highQuality, true),
                                        "stockage indisponible à l’ouverture du dépôt");
            req.receiving = !req.failure;
            if (req.receiving) {
                const bool photo = req.forcePhoto || req.operation.printQuality == ipp::highQuality;
                const bool keepGray = req.fixedLength && req.bodyLength > req.inputSize &&
                                      req.bodyLength - req.inputSize <= 512u * 1024;
                // The parsed request retains string views into input[0..inputSize).
                // The unused tail is available for this connection until its stream is reset.
                rasterStatus(raster.init(photo ? u8Raster::Quality::high : u8Raster::Quality::normal,
                                         saveRaster, this, req.operation.format, keepGray,
                                         input + req.inputSize, sizeof(input) - req.inputSize));
#if U8_WROOM4 && defined(ARDUINO_ARCH_ESP32)
                char memory[128];
                snprintf(memory,sizeof(memory),"[IPP] Ouverture raster : heap=%lu, plus grand bloc=%lu, minimum=%lu.",
                         (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getMaxAllocHeap(), (unsigned long)ESP.getMinFreeHeap());
                logSpoolerEvent(memory);
#endif
            }
        }
    }
    if (!size || req.failure) return;
    if (!req.receiving) {
        req.failure = ipp::badRequest;
        req.failureDetail = "données de document inattendues pour cette opération";
        return;
    }
    if (size > ippQueue::sourceLimit() - req.documentBytes) {
        req.failure = ipp::tooLarge;
        return discardDocument();
    }
    inspectUrf(data, size);
    req.documentBytes += size;
    rasterStatus(raster.chunk(data, size));
}

bool Connection::saveRaster(void* context, const uint8_t* data, size_t size) {
    auto& c = *static_cast<Connection*>(context);
    auto& req = c.req;
    const auto result = ippQueue::append(data, size);
    req.failure = c.storageStatus(result, "écriture du PWG monochrome impossible");
    if (result == ippQueue::Result::tooLarge) {
        snprintf(req.sizeDetail, sizeof(req.sizeDetail), "PWG monochrome trop volumineux pour le stockage, maximum %lu Kio",
                 (unsigned long)(ippQueue::documentLimit() / 1024));
        req.failureDetail = req.sizeDetail;
    }
    if (req.failure) return false;
    req.storedBytes += size;
    return true;
}

void Connection::rasterStatus(u8Raster::Result result) {
    using R = u8Raster::Result;
    if (result == R::ok) return;
    if (!req.failure) {
        if (result == R::outOfMemory) {
            req.failure = ipp::notAccepting;
            req.failureDetail = "mémoire de réception raster indisponible";
        } else {
            req.failure = ipp::badDocument;
            req.failureDetail = result == R::unsupported ? "profil raster non pris en charge" :
                                                           "raster tronqué, invalide ou incompatible avec le format déclaré";
        }
    }
    discardDocument();
}

int Connection::appendHeader(std::string& to, const char* p, size_t n, size_t limit) {
    req.headerBytes += n;
    if (to.size() + n > limit || req.headerBytes > 4096) { req.error = 431; return -1; }
    to.append(p, n);
    return 0;
}

void Connection::finishField() {
    std::transform(req.field.begin(), req.field.end(), req.field.begin(), [](unsigned char ch){ return std::tolower(ch); });
    std::transform(req.value.begin(), req.value.end(), req.value.begin(), [](unsigned char ch){ return std::tolower(ch); });
    const auto last = req.value.find_last_not_of(" \t");
    req.value.erase(last == std::string::npos ? 0 : last + 1);
    if (req.field == "content-type") req.type = req.value;
    else if (req.field == "expect") req.expect = req.value;
    else if (req.field == "transfer-encoding") req.transfer = req.value;
    else if (req.field == "content-encoding") req.encoding = req.value;
    req.field.clear();
    req.value.clear();
    req.inValue = false;
}

int Connection::headersComplete(http_parser* parser) {
    finishField();
    req.sawHeaders = true;
    ++traffic.headers;
    if (req.path != "/ipp/print" && req.path != "/" && req.path.rfind("/ipp/print/", 0) != 0) req.error = 404;
    else if (parser->method != HTTP_POST) req.error = 405;
    else if (req.type != "application/ipp" || (!req.encoding.empty() && req.encoding != "identity")) req.error = 415;
    else if (!req.transfer.empty() && req.transfer != "chunked") req.error = 501;
    else if (!(parser->flags & (F_CONTENTLENGTH | F_CHUNKED))) req.error = 411;
    else if (!req.expect.empty() && req.expect != "100-continue") req.error = 417;
    if (req.error) return -1;
    req.fixedLength = (parser->flags & F_CONTENTLENGTH) != 0;
    if (req.fixedLength) req.bodyLength = parser->content_length;
    if (req.expect == "100-continue") client.print("HTTP/1.1 100 Continue\r\n\r\n");
    return 0;
}

Connection& connection(http_parser* parser) { return *static_cast<Connection*>(parser->data); }
const http_parser_settings callbacks = [] {
    http_parser_settings s{};
    s.on_url = [](http_parser* parser, const char* p, size_t n) {
        auto& c = connection(parser);
        return c.appendHeader(c.req.path, p, n, 128);
    };
    s.on_header_field = [](http_parser* parser, const char* p, size_t n) {
        auto& c = connection(parser);
        if (c.req.inValue) c.finishField();
        return c.appendHeader(c.req.field, p, n, 96);
    };
    s.on_header_value = [](http_parser* parser, const char* p, size_t n) {
        auto& c = connection(parser);
        c.req.inValue = true;
        return c.appendHeader(c.req.value, p, n, 1024);
    };
    s.on_headers_complete = [](http_parser* parser) { return connection(parser).headersComplete(parser); };
    s.on_body = [](http_parser* parser, const char* p, size_t n) {
        connection(parser).consumeBody(reinterpret_cast<const uint8_t*>(p), n);
        return 0;
    };
    s.on_message_complete = [](http_parser* parser) {
        connection(parser).req.messageDone = true;
        http_parser_pause(parser, 1);  // Connection: close; ignore pipelined requests.
        return 0;
    };
    return s;
}();

void Connection::httpError(int code, const char* detail) {
    traffic.lastHttpError = code;
    traffic.lastErrorAt = millis();
    const char* reason = "Bad Request";
    switch (code) {
    case 404: reason = "Not Found"; detail = "chemin IPP inconnu"; break;
    case 405: reason = "Method Not Allowed"; detail = "méthode HTTP différente de POST"; break;
    case 411: reason = "Length Required"; detail = "longueur du corps ou transfert par blocs absent"; break;
    case 415: reason = "Unsupported Media Type"; detail = "type de contenu ou encodage HTTP non pris en charge"; break;
    case 417: reason = "Expectation Failed"; detail = "attente HTTP non prise en charge"; break;
    case 431: reason = "Request Header Fields Too Large"; detail = "en-têtes ou chemin HTTP trop longs"; break;
    case 501: reason = "Not Implemented"; detail = "mode de transfert HTTP non pris en charge"; break;
    }
    char line[160];
    if (req.inputSize >= 8)
        snprintf(line, sizeof(line), "[HTTP] %d sur %s (0x%04X) : %s.", code,
                 operationName(req.wireOp), unsigned(req.wireOp), detail);
    else
        snprintf(line, sizeof(line), "[HTTP] %d sur le port IPP : %s.", code, detail);
    logSpoolerEvent(line);
    client.printf("HTTP/1.1 %d %s\r\n%sContent-Length: 0\r\nConnection: close\r\n\r\n",
                  code, reason, code == 405 ? "Allow: POST\r\n" : "");
    closeClient();
}

void Connection::start(NetworkClient peer, bool photoDefault, bool forcePhoto, uint32_t now) {
    client = peer;
    req = Exchange{};
    ++traffic.tcp;
    traffic.lastTcpAt = now;
    req.photoDefault = photoDefault || forcePhoto;
    req.forcePhoto = forcePhoto;
    http_parser_init(&req.parser, HTTP_REQUEST);
    req.parser.data = this;
    active = true;
    responded = false;
    started = activity = now;
}

void Connection::poll(uint32_t now) {
    if (responded && now - replyTime > 2000) return closeClient();
    if (!req.receiving && !responded && now - started > 120000)
        return closeClient("délai total avant admission du dépôt (120 s)");
    const int available = client.available();
    if (available <= 0) {
        // Arduino-ESP32 3.3.8 NetworkClient::connected() consults errno even when
        // recv returns zero. An orderly FIN is distinct from EWOULDBLOCK here.
        uint8_t dummy;
        const int peek = lwip_recv(client.fd(), &dummy, 1, MSG_PEEK | MSG_DONTWAIT);
        const int socketError = errno;
        if (peek == 0) return closeClient("connexion fermée par le client (TCP FIN)");
        if (peek < 0 && socketError != EAGAIN && socketError != EWOULDBLOCK && socketError != EINTR) {
            char why[72];
            snprintf(why, sizeof(why), "erreur de connexion TCP (errno=%d)", socketError);
            return closeClient(why);
        }
        logUploadProgress(now);
        if (peek < 0 && socketError != EINTR && now - activity > (req.receiving ? uploadIdleMs : 12000u))
            return closeClient(req.receiving ? "aucun octet reçu pendant 180 s" : "aucun octet reçu pendant 12 s avant dépôt");
        return;
    }
    static uint8_t buffer[U8_WROOM4 ? 2048 : 4096];
    const int n = client.read(buffer, std::min(sizeof(buffer), size_t(available)));
    if (n <= 0) return;
    activity = now;
    if (!req.sawData && n >= 3 && buffer[0] == 0x16 && buffer[1] == 3 && buffer[2] <= 4) {
        ++traffic.tlsStarts;
        return httpError(400, "début de connexion TLS reçu sur le port IPP en clair");
    }
    req.sawData = true;
    http_parser_execute(&req.parser, &callbacks, reinterpret_cast<const char*>(buffer), n);
    logUploadProgress(millis());
    if (req.error || (HTTP_PARSER_ERRNO(&req.parser) != HPE_OK && HTTP_PARSER_ERRNO(&req.parser) != HPE_PAUSED)) {
        if (responded) return closeClient();
        return httpError(req.error ? req.error : 400);
    }
    if (!responded && (req.failure || req.messageDone)) {
        if (req.inputSize < 8) return httpError(400, "en-tête IPP manquant ou incomplet");
        if (!req.attributesDone) {
            req.operation = ipp::parse(input, req.inputSize, true, req.photoDefault, ippQueue::sourceLimit());
            req.failureDetail = "attributs IPP incomplets";
        }
        uint32_t jobId = 0;
        if (req.receiving && req.messageDone && !req.failure) rasterStatus(raster.finish());
        if (req.receiving && req.messageDone && !req.failure) {
            raster.reset();
            req.failure = storageStatus(ippQueue::commit(jobId, req.documentBytes), "stockage : confirmation du dépôt impossible");
            if (req.failure) discardDocument();
            req.receiving = false;
        } else if (req.messageDone && req.operation.op == ipp::cancelJob && !req.operation.status && !req.failure) {
            req.failure = storageStatus(ippQueue::cancel(req.operation.jobId), "stockage : annulation impossible");
        }
        const ipp::Queue queue{!changingNetwork && ippQueue::accepting(), uint32_t(ippQueue::sourceLimit()), ippQueue::reportedJobs(req.operation),
                               ippQueue::transportReady(), ippQueue::transportActive(), ippQueue::isPaused()};
        const auto& unsupported = req.operation.unsupported;
        const bool sizeAttribute = std::any_of(unsupported.begin(), unsupported.end(), [](const ipp::Unsupported& item) {
            return item.name == "job-k-octets";
        });
        if ((req.failure == ipp::tooLarge && !req.failureDetail) || sizeAttribute) {
            snprintf(req.sizeDetail, sizeof(req.sizeDetail), "Document source trop volumineux, maximum à la réception : %lu Kio",
                     (unsigned long)(queue.maxBytes / 1024));
            req.failureDetail = req.sizeDetail;
        }
        const auto failure = req.operation.status ? req.operation.status : req.failure;
        const char* detail = req.failureDetail ? req.failureDetail : failure ? statusReason(failure) : "";
        auto body = ipp::respond(req.operation, queue, uri.c_str(), uuid,
                                 uint32_t(esp_timer_get_time() / 1000000), req.failure, jobId, detail);
        client.printf("HTTP/1.1 200 OK\r\nContent-Type: application/ipp\r\nContent-Length: %u\r\nConnection: close\r\n\r\n",
                      unsigned(body.size()));
        const uint16_t status = (uint16_t(body[2]) << 8) | body[3];
        logResult(status, jobId, queue.jobs);
        if (client.write(body.data(), body.size()) != body.size())
            logSpoolerEvent("[IPP] Réponse incomplètement transmise au client.");
        // Make an early refusal visible while a client is still streaming a document.
        if (!req.messageDone) lwip_shutdown(client.fd(), SHUT_WR);
        responded = true;
        replyTime = now;
    }
    if (req.messageDone) closeClient();
}
}  // namespace

namespace ippService {
void describe(JsonObject state) {
    state["uri"] = listener ? uri.c_str() : "";
    state["advertised"] = advertised;
    if (advertised) state["localHostname"] = String(hostname) + ".local";
    if (primary.req.receiving) state["receivingBytes"] = primary.req.documentBytes;
    else if (parallel && parallel->req.receiving) state["receivingBytes"] = parallel->req.documentBytes;
    auto incoming = state["traffic"].to<JsonObject>();
    incoming["connections"] = traffic.tcp;
    incoming["headers"] = traffic.headers;
    incoming["getPrinter"] = traffic.queries;
    incoming["validateJob"] = traffic.validations;
    incoming["printJob"] = traffic.prints;
    incoming["earlyCloses"] = traffic.earlyCloses;
    incoming["tlsStarts"] = traffic.tlsStarts;
    incoming["lastTcpMs"] = traffic.lastTcpAt;
    incoming["lastOperation"] = traffic.lastOp;
    incoming["lastOperationMs"] = traffic.lastOpAt;
    incoming["lastHttpError"] = traffic.lastHttpError;
    incoming["lastIppError"] = traffic.lastIppError;
    incoming["lastErrorMs"] = traffic.lastErrorAt;
}

void poll(bool networkChangePending, bool photoDefault, bool forcePhoto) {
    changingNetwork = networkChangePending;
    const uint32_t now = millis();
    updateNetwork(now);
    if (!listener) return;
    if (!primary.active) {
        auto peer = listener.accept();
        if (peer) primary.start(peer, photoDefault, forcePhoto, now);
    }
    if (primary.active) primary.poll(now);
    // Clients can open a speculative idle connection, then query or submit on a
    // second one. Either connection may request the queue's single writer.
    if (!parallel && primary.active && now - lastParallelCheck >= 100) {
        lastParallelCheck = now;
        auto peer = listener.accept();
        if (peer) {
            parallel.reset(new(std::nothrow) Connection);
            if (parallel) parallel->start(peer, photoDefault, forcePhoto, millis());
            else {
                peer.print("HTTP/1.1 503 Service Unavailable\r\nRetry-After: 2\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                peer.stop();
            }
        }
    }
    if (parallel) {
        parallel->poll(millis());
        if (!parallel->active) parallel.reset();
    }
}
}
