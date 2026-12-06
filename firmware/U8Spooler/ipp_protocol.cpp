#include "ipp_protocol.h"
#include <algorithm>
#include <charconv>

namespace ipp {
namespace {
using Bytes = std::vector<uint8_t>;
using Text = std::string_view;
constexpr uint16_t operationUnsupported = 0x0501, versionUnsupported = 0x0503, charsetUnsupported = 0x040d;
constexpr Text a4 = "iso_a4_210x297mm", pwg = "image/pwg-raster", urf = "image/urf";
constexpr Text dpi203("\0\0\0\xcb\0\0\0\xcb\3", 9), dpi300("\0\0\1\x2c\0\0\1\x2c\3", 9),
               dpi600("\0\0\2\x58\0\0\2\x58\3", 9);
constexpr Text yes("\1", 1), no("\0", 1);
constexpr uint8_t integerTag = 0x21, boolean = 0x22, enumTag = 0x23, mime = 0x49, uriTag = 0x45,
                  keyword = 0x44, nameTag = 0x42, textTag = 0x41, collection = 0x34, endCollection = 0x37,
                  memberName = 0x4a, resolutionTag = 0x32, rangeTag = 0x33;

uint16_t be16(const uint8_t* p) {
    return (uint16_t(p[0]) << 8) | p[1];
}
uint32_t be32(const uint8_t* p) {
    return (uint32_t(be16(p)) << 16) | be16(p + 2);
}
uint32_t number(Text value) {
    return value.size() == 4 ? be32(reinterpret_cast<const uint8_t*>(value.data())) : UINT32_MAX;
}
bool positive(uint32_t n) {
    return n && n <= INT32_MAX;
}
bool printable(Text value, size_t max) {
    return !value.empty() && value.size() <= max &&
           std::none_of(value.begin(), value.end(), [](unsigned char c) { return c < 0x20 || c == 0x7f; });
}
bool inputFormat(Text value) {
    return value == pwg || value == urf;
}
void put16(Bytes& b, size_t n) {
    b.push_back(n >> 8);
    b.push_back(n & 255);
}
void attr(Bytes& b, uint8_t tag, Text name, Text value) {
    b.push_back(tag);
    for (Text part : {name, value}) {
        put16(b, part.size());
        if (!part.empty()) b.insert(b.end(), part.begin(), part.end());
    }
}
void numeric(Bytes& b, uint8_t tag, Text name, uint32_t n) {
    char value[] = {char(n >> 24), char(n >> 16), char(n >> 8), char(n)};
    attr(b, tag, name, Text(value, 4));
}
struct Record {
    uint8_t tag;
    Text name, value;
};
bool readRecord(const uint8_t* p, size_t n, size_t& pos, Record& rec) {
    if (pos >= n) return false;
    rec.tag = p[pos++];
    for (Text* part : {&rec.name, &rec.value}) {
        if (n - pos < 2) return false;
        size_t length = be16(p + pos);
        pos += 2;
        if (n - pos < length) return false;
        *part = Text(reinterpret_cast<const char*>(p + pos), length);
        pos += length;
    }
    return true;
}

// IPP collections encode member names separately, with nameless member values.
// Accept the advertised media-size member and its A4 dimensions in either order.
bool readCollection(const uint8_t* p, size_t n, size_t& pos, unsigned depth, bool& matchesA4) {
    if (depth > 8) return false;
    bool seen = false, pending = false, x = false, y = false, size = false, supported = true;
    Text member;
    Record rec{};
    while (readRecord(p, n, pos, rec)) {
        if (!rec.name.empty() || rec.tag < 0x10) return false;
        if (rec.tag == endCollection) {
            if (!rec.value.empty() || pending) return false;
            matchesA4 = supported && (depth == 1 ? size : x && y);
            return true;
        }
        if (rec.tag == memberName) {
            if (pending || !printable(rec.value, 255)) return false;
            seen = pending = true;
            member = rec.value;
            continue;
        }
        if (!seen) return false;
        if (!pending) supported = false; // This profile has only single-valued members.
        pending = false;
        if (rec.tag == collection) {
            bool nested = false;
            if (!rec.value.empty() || !readCollection(p, n, pos, depth + 1, nested)) return false;
            if (depth == 1 && member == "media-size" && !size)
                size = nested;
            else
                supported = false;
        } else if (depth == 2 && rec.tag == integerTag && member == "x-dimension" && !x) {
            x = number(rec.value) == 21000;
            supported &= x;
        } else if (depth == 2 && rec.tag == integerTag && member == "y-dimension" && !y) {
            y = number(rec.value) == 29700;
            supported &= y;
        } else
            supported = false;
    }
    return false;
}

uint16_t target(Request& r, Text name, Text uri) {
    if (uri.substr(0, 6) != "ipp://") return badRequest;
    auto path = uri.find('/', 6);
    if (path == 6) return badRequest;
    if (path == Text::npos && uri.size() == 6) return badRequest;
    auto resource = path == Text::npos ? Text("/") : uri.substr(path);
    if (name == "printer-uri")
        return resource == "/ipp/print" || (r.op == getPrinter && resource == "/") ? 0 : notFound;
    if ((r.op != getJob && r.op != cancelJob) || resource.substr(0, 11) != "/ipp/print/") return notFound;
    auto digits = resource.substr(11);
    uint32_t id = 0;
    if (digits.empty()) return notFound;
    auto result = std::from_chars(digits.data(), digits.data() + digits.size(), id);
    if (result.ec != std::errc{} || result.ptr != digits.data() + digits.size() || !positive(id))
        return notFound;
    r.jobId = id;
    return 0;
}
bool validTemplate(const Record& a, Request& r) {
    if (a.name == "media") return (a.tag == keyword || a.tag == nameTag) && a.value == a4;
    if (a.name == "copies") return a.tag == integerTag && number(a.value) == 1;
    if (a.name == "sides") return a.tag == keyword && a.value == "one-sided";
    if (a.name == "print-color-mode") return a.tag == keyword && a.value == "monochrome";
    if (a.name == "output-bin") return a.tag == keyword && a.value == "auto";
    if (a.name == "printer-resolution") {
        const uint16_t dpi = a.value == dpi203 ? 203 : a.value == dpi300 ? 300 : a.value == dpi600 ? 600 : 0;
        if (a.tag != resolutionTag || !acceptsDpi(r.format, dpi)) return false;
        r.resolutionDpi = dpi;
        return true;
    }
    if (a.name == "print-quality") {
        const auto quality = number(a.value);
        if (a.tag != enumTag || (quality != normalQuality && quality != highQuality)) return false;
        r.printQuality = uint8_t(quality);
        return true;
    }
    if (a.name == "finishings" || a.name == "orientation-requested")
        return a.tag == enumTag && number(a.value) == 3;
    return false;
}
uint16_t readAttributes(const uint8_t* p, size_t n, Request& r, uint32_t maxDocumentBytes) {
    if (n < 10 || p[8] != 1 || !positive(r.id)) return badRequest;
    size_t pos = 9, count = 0;
    uint8_t group = 1;
    bool gotTarget = false, fidelity = false, jobUri = false, gotJobId = false;
    Text lastName;
    while (pos < n && p[pos] != 3) {
        if (p[pos] < 0x10) {
            if (p[pos++] != 2 || group != 1 || count < 3 || (r.op != printJob && r.op != validateJob))
                return badRequest;
            group = 2;
            lastName = {};
            continue;
        }
        Record a{};
        if (!readRecord(p, n, pos, a)) return badRequest;
        bool additional = a.name.empty();
        if (additional) a.name = lastName;
        if (!printable(a.name, 255)) return badRequest;
        lastName = a.name;
        ++count;
        if (count == 1) {
            if (a.tag != 0x47 || a.name != "attributes-charset") return badRequest;
            if (a.value != "utf-8") return charsetUnsupported;
        } else if (count == 2) {
            if (a.tag != 0x48 || a.name != "attributes-natural-language" || !printable(a.value, 63))
                return badRequest;
        } else if (a.tag == collection) {
            bool valid = false;
            if (!a.value.empty() || !readCollection(p, n, pos, 1, valid)) return badRequest;
            if (!(group == 2 && a.name == "media-col" && valid))
                r.unsupported.push_back(
                    {0x10, a.name, {}}); // Unsupported collection, no default substitutions claimed.
        } else if (a.tag == memberName || a.tag == endCollection)
            return badRequest;
        else if (group == 2) {
            if (!validTemplate(a, r)) r.unsupported.push_back({a.tag, a.name, a.value});
        } else if (a.name == "printer-uri" || a.name == "job-uri") {
            if (gotTarget || a.tag != uriTag) return badRequest;
            if (auto s = target(r, a.name, a.value)) return s;
            gotTarget = true;
            jobUri = a.name == "job-uri";
        } else if (a.name == "job-k-octets" && (r.op == printJob || r.op == validateJob)) {
            if (a.tag != integerTag || a.value.size() != 4 || number(a.value) > INT32_MAX) return badRequest;
            if (number(a.value) > (uint64_t(maxDocumentBytes) + 1023) / 1024) {
                r.unsupported.push_back({a.tag, a.name, a.value});
                return unsupportedAttributes;
            }
        } else if (a.name == "job-id") {
            if (a.tag != integerTag || !positive(number(a.value)) || gotJobId || jobUri) return badRequest;
            gotJobId = true;
            r.jobId = number(a.value);
        } else if (a.name == "job-name" || a.name == "requesting-user-name") {
            Text v = a.value;
            if (a.tag == 0x36) { // nameWithLanguage
                if (v.size() < 4) return badRequest;
                size_t lang = be16(reinterpret_cast<const uint8_t*>(v.data()));
                if (!lang || lang + 4 > v.size()) return badRequest;
                auto length = be16(reinterpret_cast<const uint8_t*>(v.data() + 2 + lang));
                if (v.size() != lang + 4 + length) return badRequest;
                v = v.substr(lang + 4);
            } else if (a.tag != nameTag)
                return badRequest;
            if (!printable(v, 255)) return badRequest;
            (a.name == "job-name" ? r.name : r.owner) = v;
        } else if (a.name == "document-format") {
            if (a.tag != mime) return badRequest;
            if (!inputFormat(a.value) && !(r.op == getPrinter && a.value == "application/octet-stream")) {
                r.unsupported.push_back({a.tag, a.name, a.value});
                return badFormat;
            }
            r.format = a.value;
        } else if (a.name == "compression" && (a.tag != keyword || a.value != "none")) {
            r.unsupported.push_back({a.tag, a.name, a.value});
            return 0x040f;
        } else if (a.name == "requested-attributes") {
            if (a.tag != keyword || !printable(a.value, 255) || r.requested.size() >= 128) return badRequest;
            r.requested.push_back(a.value);
        } else if (a.name == "which-jobs") {
            if (a.tag != keyword || (a.value != "all" && a.value != "completed" &&
                                     a.value != "not-completed" && a.value != "pending-held")) {
                r.unsupported.push_back({a.tag, a.name, a.value});
                return unsupportedAttributes;
            }
            r.whichJobs = a.value;
        } else if (a.name == "limit") {
            if (a.tag != integerTag || !positive(number(a.value))) return badRequest;
            r.limit = number(a.value);
        } else if (a.name == "my-jobs" || a.name == "ipp-attribute-fidelity") {
            if (a.tag != boolean || (a.value != yes && a.value != no)) return badRequest;
            (a.name == "my-jobs" ? r.myJobs : fidelity) = a.value == yes;
        }
        if (r.unsupported.size() > 32) return tooLarge;
    }
    if (!gotTarget || (jobUri && gotJobId) || pos + 1 != n || p[pos] != 3) return badRequest;
    if ((r.op == cancelJob || r.op == getJob) && !positive(r.jobId)) return badRequest;
    if (fidelity && !r.unsupported.empty()) return unsupportedAttributes;
    switch (r.op) {
    case printJob:
    case validateJob:
    case cancelJob:
    case getJob:
    case getJobs:
    case getPrinter:
        return 0;
    default:
        return operationUnsupported;
    }
}

bool wants(const Request& r, Text name, Text group) {
    if (r.requested.empty()) return true;
    return std::any_of(r.requested.begin(), r.requested.end(),
                       [&](Text key) { return key == name || key == "all" || key == group; });
}
void sizes(Bytes& b) {
    attr(b, memberName, {}, "x-dimension");
    numeric(b, integerTag, {}, 21000);
    attr(b, memberName, {}, "y-dimension");
    numeric(b, integerTag, {}, 29700);
}
struct JobStatus { uint8_t code; Text reason, message; };
JobStatus jobStatus(JobState state, bool ready, bool paused) {
    switch (state) {
    case JobState::held: return {4, "resources-are-not-ready", "Ancien dépôt conservé pour vérification."};
    case JobState::queued:
        if (paused) return {4, "printer-stopped", "File en pause. Le document est conservé."};
        if (ready) return {3, "none", "En attente de traitement."};
        return {4, "resources-are-not-ready", "En attente de la liaison avec la U8."};
    case JobState::processing: return {5, "none", "Préparation ou transmission à la U8."};
    case JobState::interrupted: return {6, "waiting-for-user-action", "Envoi interrompu. Vérifiez le papier avant de relancer."};
    case JobState::unconfirmed: return {6, "waiting-for-user-action", "Page transmise. Fin de page non confirmée par la U8."};
    case JobState::reviewed: return {9, "job-completed-with-warnings", "Incident clôturé par l’utilisateur."};
    case JobState::transmitted: return {9, "job-completed-successfully", "La U8 a confirmé la fin de la dernière page."};
    case JobState::error: return {8, "aborted-by-system", "La passerelle a arrêté le traitement du document."};
    }
    return {8, "aborted-by-system", "État du travail inconnu."};
}

void printerAttributes(Bytes& b, const Request& r, const Queue& q, Text uri, Text uuid, uint32_t uptime) {
    size_t start = b.size();
    b.push_back(4);
    Text group = "printer-description";
    auto one = [&](uint8_t type, Text name, Text value) {
        if (wants(r, name, group)) attr(b, type, name, value);
    };
    auto many = [&](uint8_t type, Text name, std::initializer_list<Text> values) {
        if (!wants(r, name, group)) return;
        for (auto v : values) {
            attr(b, type, name, v);
            name = {};
        }
    };
    auto num = [&](uint8_t type, Text name, uint32_t value) {
        if (wants(r, name, group)) numeric(b, type, name, value);
    };
    one(uriTag, "printer-uri-supported", uri);
    one(uriTag, "printer-uuid", uuid);
    one(nameTag, "printer-name", "UPrint U8");
    one(textTag, "printer-info", "UPrint U8 - Passerelle Wi-Fi");
    one(textTag, "printer-make-and-model", "UPrint U8 36368");
    if (uri.substr(0, 6) == "ipp://") {
        auto host = uri.substr(6, uri.find('/', 6) - 6);
        if (host.size() >= 4 && host.substr(host.size() - 4) == ":631") host.remove_suffix(4);
        one(uriTag, "printer-more-info", "http://" + std::string(host) + "/");
    }
    one(textTag, "printer-location", "");
    const bool processing = q.transportActive || std::any_of(q.jobs.begin(), q.jobs.end(),
        [](const Job& j) { return j.state == JobState::processing; });
    num(enumTag, "printer-state", processing ? 4 : (q.paused || !q.transportReady) ? 5 : 3);
    one(keyword, "printer-state-reasons", q.paused ? (processing ? "moving-to-paused" : "paused") :
                                          q.transportReady ? "none" : "connecting-to-device");
    one(textTag, "printer-state-message", q.paused ? "La file est en pause." : !q.transportReady ? "En attente de la liaison avec la U8." :
                                         processing ? "Travail en cours." : "Passerelle prête.");
    one(boolean, "printer-is-accepting-jobs", q.accepting ? yes : no);
    num(integerTag, "queued-job-count", std::count_if(q.jobs.begin(), q.jobs.end(),
        [](const Job& j) { return j.state != JobState::error && j.state != JobState::transmitted && j.state != JobState::reviewed; }));
    num(integerTag, "printer-up-time", uptime);
    one(textTag, "printer-device-id", "MFG:UPrint;MDL:U8 Wi-Fi Gateway;CMD:URF,PWGRaster;");
    many(keyword, "ipp-versions-supported", {"1.1", "2.0"});
    if (wants(r, "operations-supported", group))
        for (uint16_t op : {printJob, validateJob, cancelJob, getJob, getJobs, getPrinter})
            numeric(b, enumTag, op == printJob ? "operations-supported" : "", op);
    one(keyword, "uri-authentication-supported", "none");
    one(keyword, "uri-security-supported", "none");
    one(0x47, "charset-configured", "utf-8");
    one(0x47, "charset-supported", "utf-8");
    one(0x48, "natural-language-configured", "fr");
    one(0x48, "generated-natural-language-supported", "fr");
    one(keyword, "compression-supported", "none");
    one(keyword, "pdl-override-supported", "not-attempted");
    one(boolean, "multiple-document-jobs-supported", no);
    one(boolean, "color-supported", no);
    // The physical printer does not report its mechanical speed.
    num(integerTag, "pages-per-minute", 0);
    many(keyword, "which-jobs-supported", {"not-completed", "completed", "all", "pending-held"});
    one(mime, "document-format-default", pwg);
    many(mime, "document-format-supported", {pwg, urf});
    many(keyword, "urf-supported", {"V1.4", "CP1", "PQ4-5", "RS300", "W8"});
    many(resolutionTag, "pwg-raster-document-resolution-supported", {dpi203, dpi300, dpi600});
    many(keyword, "pwg-raster-document-type-supported", {"sgray_8", "black_1"});
    many(keyword, "job-creation-attributes-supported",
         {"job-name", "job-k-octets", "copies", "finishings", "media", "media-col", "orientation-requested", "output-bin",
          "printer-resolution", "print-quality", "print-color-mode", "sides"});
    if (wants(r, "job-k-octets-supported", group)) {
        uint32_t k = q.maxBytes / 1024;
        char limits[] = {0, 0, 0, 0, char(k >> 24), char(k >> 16), char(k >> 8), char(k)};
        attr(b, rangeTag, "job-k-octets-supported", Text(limits, 8));
    }
    group = "job-template";
    num(integerTag, "copies-default", 1);
    one(rangeTag, "copies-supported", Text("\0\0\0\1\0\0\0\1", 8));
    for (Text name : {"media-default", "media-supported"})
        one(keyword, name, a4);
    for (Text name : {"sides-default", "sides-supported"})
        one(keyword, name, "one-sided");
    for (Text name : {"print-color-mode-default", "print-color-mode-supported"})
        one(keyword, name, "monochrome");
    for (Text name : {"output-bin-default", "output-bin-supported"})
        one(keyword, name, "auto");
    one(resolutionTag, "printer-resolution-default", dpi300);
    if (r.format == urf) one(resolutionTag, "printer-resolution-supported", dpi300);
    else many(resolutionTag, "printer-resolution-supported", {dpi203, dpi300, dpi600});
    num(enumTag, "print-quality-default", r.printQuality);
    if (wants(r, "print-quality-supported", group)) {
        numeric(b, enumTag, "print-quality-supported", normalQuality);
        numeric(b, enumTag, {}, highQuality);
    }
    for (Text name : {"finishings-default", "finishings-supported", "orientation-requested-default",
                      "orientation-requested-supported"})
        num(enumTag, name, 3);
    one(keyword, "media-col-supported", "media-size");
    for (Text name : {"media-col-default", "media-col-database", "media-size-supported"}) {
        if (!wants(r, name, group)) continue;
        attr(b, collection, name, {});
        if (name != "media-size-supported") {
            attr(b, memberName, {}, "media-size");
            attr(b, collection, {}, {});
        }
        sizes(b);
        attr(b, endCollection, {}, {});
        if (name != "media-size-supported") attr(b, endCollection, {}, {});
    }
    if (b.size() == start + 1) b.pop_back();
}
void jobAttributes(Bytes& b, const Request& r, const Job& j, Text uri, uint32_t uptime, const Queue& q) {
    size_t start = b.size();
    b.push_back(2);
    Text group = "job-description";
    auto want = [&](Text name) {
        if (r.op == printJob)
            return name == "job-id" || name == "job-uri" || name == "job-state" ||
                   name == "job-state-reasons";
        if (r.op == getJobs && r.requested.empty()) return name == "job-id" || name == "job-uri";
        return wants(r, name, group);
    };
    auto one = [&](uint8_t tag, Text name, Text value) {
        if (want(name)) attr(b, tag, name, value);
    };
    auto num = [&](uint8_t tag, Text name, uint32_t v) {
        if (want(name)) numeric(b, tag, name, v);
    };
    num(integerTag, "job-id", j.id);
    one(uriTag, "job-uri", std::string(uri) + "/" + std::to_string(j.id));
    one(uriTag, "job-printer-uri", uri);
    one(nameTag, "job-name", j.name);
    one(nameTag, "job-originating-user-name", j.owner);
    one(mime, "document-format-supplied", j.format);
    const JobStatus status = jobStatus(j.state, q.transportReady, q.paused);
    num(enumTag, "job-state", status.code);
    one(keyword, "job-state-reasons", status.reason);
    one(textTag, "job-state-message", status.message);
    num(integerTag, "job-k-octets", (j.size + 1023) / 1024);
    if (j.state == JobState::queued || j.state == JobState::held)
        num(integerTag, "job-impressions-completed", 0);
    else one(0x12, "job-impressions-completed", {});  // Physical output is unknown.
    num(integerTag, "time-at-creation", j.createdAt);
    num(integerTag, "job-printer-up-time", uptime);
    one(0x13, "time-at-processing", {});
    if (status.code < 7) one(0x13, "time-at-completed", {});
    else if (j.completionOrder) num(integerTag, "time-at-completed", j.completedAt);
    else one(0x12, "time-at-completed", {});
    group = "job-template";
    num(integerTag, "copies", 1);
    num(enumTag, "finishings", 3);
    num(enumTag, "orientation-requested", 3);
    num(enumTag, "print-quality", j.printQuality);
    one(keyword, "media", a4);
    one(keyword, "sides", "one-sided");
    one(keyword, "output-bin", "auto");
    one(keyword, "print-color-mode", "monochrome");
    one(resolutionTag, "printer-resolution", j.resolutionDpi == 203 ? dpi203 : j.resolutionDpi == 600 ? dpi600 : dpi300);
    if (b.size() == start + 1) b.pop_back();
}
} // namespace

Parse findEnd(const uint8_t* p, size_t n, size_t& pos) {
    if (n < 8) return Parse::incomplete;
    while (pos < n) {
        uint8_t tag = p[pos];
        if (tag == 3) {
            ++pos;
            return Parse::complete;
        }
        if (!tag) return Parse::malformed;
        if (tag < 0x10) {
            ++pos;
            continue;
        }
        if (n - pos < 3) break;
        size_t at = pos + 3 + be16(p + pos + 1);
        if (at + 2 > maxAttributes) return Parse::malformed;
        if (at + 2 > n) break;
        size_t end = at + 2 + be16(p + at);
        if (end > maxAttributes) return Parse::malformed;
        if (end > n) break;
        pos = end;
    }
    return n >= maxAttributes ? Parse::malformed : Parse::incomplete;
}
Request parse(const uint8_t* p, size_t n, bool malformed, bool photoDefault, uint32_t maxDocumentBytes) {
    Request r;
    r.printQuality = photoDefault ? highQuality : normalQuality;
    r.status = badRequest;
    if (n < 8) return r;
    r.id = be32(p + 4);
    r.op = be16(p + 2);
    if (!((p[0] == 1 && p[1] == 1) || (p[0] == 2 && p[1] == 0))) {
        r.status = versionUnsupported;
        return r;
    }
    r.major = p[0];
    r.minor = p[1];
    if (!malformed && n <= maxAttributes) r.status = readAttributes(p, n, r, maxDocumentBytes);
    return r;
}
Bytes respond(const Request& r, const Queue& q, Text uri, Text uuid, uint32_t uptime, uint16_t failure,
              uint32_t committedId, Text statusMessage) {
    uint16_t status = r.status ? r.status : failure;
    auto job = q.jobs.end();
    if (!status) {
        if (r.op == printJob || r.op == getJob) {
            auto id = r.op == printJob ? committedId : r.jobId;
            job = std::find_if(q.jobs.begin(), q.jobs.end(),
                               [&](const Job& j) { return j.id == id && positive(id); });
            if (job == q.jobs.end())
                status = r.op == getJob ? notFound : (q.accepting ? internalError : notAccepting);
        } else if (r.op == validateJob && !q.accepting)
            status = notAccepting;
    }
    if (!status && !r.unsupported.empty()) status = 1;
    Bytes b{r.major, r.minor};
    put16(b, status);
    b.insert(b.end(), {uint8_t(r.id >> 24), uint8_t(r.id >> 16), uint8_t(r.id >> 8), uint8_t(r.id), 1});
    attr(b, 0x47, "attributes-charset", "utf-8");
    attr(b, 0x48, "attributes-natural-language", "fr");
    if (!statusMessage.empty()) attr(b, textTag, "status-message", statusMessage);
    if (!r.unsupported.empty()) {
        b.push_back(5);
        Text previous;
        for (auto a : r.unsupported) {
            attr(b, a.tag, previous == a.name ? Text{} : a.name, a.value);
            previous = a.name;
        }
    }
    if (status <= 1) {
        if (r.op == getPrinter) printerAttributes(b, r, q, uri, uuid, uptime);
        if (r.op == printJob || r.op == getJob) jobAttributes(b, r, *job, uri, uptime, q);
        if (r.op == getJobs) {
            uint32_t count = 0;
            for (const auto& j : q.jobs) {
                if (r.myJobs && j.owner != r.owner) continue;
                const auto code = jobStatus(j.state, q.transportReady, q.paused).code;
                if ((r.whichJobs == "completed" && code < 7) || (r.whichJobs == "not-completed" && code >= 7) ||
                    (r.whichJobs == "pending-held" && code != 4)) continue;
                jobAttributes(b, r, j, uri, uptime, q);
                if (++count == r.limit) break;
            }
        }
    }
    b.push_back(3);
    return b;
}
} // namespace ipp
