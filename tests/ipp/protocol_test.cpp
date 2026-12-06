// C++17: compile with firmware/U8Spooler/ipp_protocol.cpp.
#include "../../firmware/U8Spooler/ipp_protocol.h"
#include <algorithm>
#include <cassert>
#include <string>
using Bytes = std::vector<uint8_t>;
using Text = std::string_view;
const std::string uri = "ipp://192.0.2.1:631/ipp/print";
const std::string uuid = "urn:uuid:11111111-2222-5333-8444-555555555555";
ipp::Queue queue{true, 1048576, {}};

void attr(Bytes& b, int tag, Text name, Text value) {
    b.push_back(tag);
    for (auto v : {name, value}) {
        b.push_back(v.size() >> 8);
        b.push_back(v.size() & 255);
        if (!v.empty()) b.insert(b.end(), v.begin(), v.end());
    }
}
Bytes request(int op, Text target = "printer-uri", Text resource = uri) {
    Bytes b{2, 0, 0, uint8_t(op), 0, 0, 0, 17, 1};
    attr(b, 0x47, "attributes-charset", "utf-8");
    attr(b, 0x48, "attributes-natural-language", "fr");
    attr(b, 0x45, target, resource);
    return b;
}
Bytes response(Bytes b, int expected, uint16_t failure = 0, uint32_t committedId = 0, bool photoDefault = false) {
    b.push_back(3);
    size_t cursor = 8;
    for (size_t i = 0; i < b.size(); ++i)
        assert(ipp::findEnd(b.data(), i, cursor) == ipp::Parse::incomplete);
    assert(ipp::findEnd(b.data(), b.size(), cursor) == ipp::Parse::complete);
    auto r = ipp::parse(b.data(), cursor, false, photoDefault, queue.maxBytes);
    auto out = ipp::respond(r, queue, uri, uuid, 31, failure, committedId);
    assert(out[7] == 17 && out.back() == 3 && out[2] * 256 + out[3] == expected);
    return out;
}
bool contains(const Bytes& data, Text s) {
    return std::search(data.begin(), data.end(), s.begin(), s.end()) != data.end();
}
bool has(const Bytes& b, int tag, Text name, Text value) {
    Bytes expected;
    attr(expected, tag, name, value);
    return std::search(b.begin(), b.end(), expected.begin(), expected.end()) != b.end();
}

int main() {
    auto all = response(request(11, "printer-uri", "ipp://192.0.2.1/"), 0);
    assert(all[0] == 2 && all[1] == 0 && contains(all, "connecting-to-device") && contains(all, uuid));
    assert(has(all, 0x23, "printer-state", Text("\0\0\0\5", 4)));
    assert(has(all, 0x22, "printer-is-accepting-jobs", Text("\1", 1)));
    assert(has(all, 0x21, "pages-per-minute", Text("\0\0\0\0", 4)));
    assert(has(all, 0x44, "output-bin-default", "auto") && has(all, 0x44, "output-bin-supported", "auto"));
    constexpr Text dpi203("\0\0\0\xcb\0\0\0\xcb\3",9), dpi300("\0\0\1\x2c\0\0\1\x2c\3",9),
                   dpi600("\0\0\2\x58\0\0\2\x58\3",9), normal("\0\0\0\4",4), high("\0\0\0\5",4);
    for (auto tag : {"printer-resolution-supported", "pwg-raster-document-resolution-supported"}) {
        Bytes series;
        attr(series,0x32,tag,dpi203); attr(series,0x32,{},dpi300); attr(series,0x32,{},dpi600);
        assert(std::search(all.begin(),all.end(),series.begin(),series.end()) != all.end());
    }
    assert(has(all, 0x32, "printer-resolution-default", dpi300));
    Bytes pwgTypes;
    attr(pwgTypes,0x44,"pwg-raster-document-type-supported","sgray_8");
    attr(pwgTypes,0x44,{},"black_1");
    assert(std::search(all.begin(),all.end(),pwgTypes.begin(),pwgTypes.end()) != all.end());
    assert(has(all, 0x23, "print-quality-default", normal));
    assert(has(response(request(11),0,0,0,true),0x23,"print-quality-default", high));
    assert(contains(all,"PQ4-5") && has(all,0x44,{},"RS300") && !contains(all,"RS300-600"));
    // IPP uses 1024-octet units. The same code serves either storage layout.
    for (unsigned mib : {1U, 128U}) {
        queue.maxBytes = mib * 1024 * 1024;
        const char maximum[] = {0, char(mib >> 6), char(mib * 4), 0};
        const char over[] = {0, char(mib >> 6), char(mib * 4), 1};
        std::string range(4, '\0');
        range.append(maximum, 4);
        assert(has(response(request(11), 0), 0x33, "job-k-octets-supported", range));
        auto validate = request(4);
        attr(validate, 0x21, "job-k-octets", Text(maximum, 4));
        response(validate, 0);
        for (auto op : {ipp::printJob, ipp::validateJob}) {
            auto large = request(op);
            attr(large, 0x21, "job-k-octets", Text(over, 4));
            assert(has(response(large, ipp::unsupportedAttributes), 0x21, "job-k-octets", Text(over, 4)));
        }
    }
    queue.maxBytes = 1048576;
    assert(has(all, 0x49, "document-format-supported", "image/pwg-raster"));
    assert(has(all, 0x49, "", "image/urf") && !contains(all, "application/pdf"));
    assert(has(all, 0x34, "media-col-default", {}) && has(all, 0x4a, {}, "y-dimension"));
    auto filtered = request(11);
    attr(filtered, 0x44, "requested-attributes", "job-template");
    auto templates = response(filtered, 0);
    assert(contains(templates, "media-default") && !contains(templates, "printer-name"));
    auto grouped = request(11);
    attr(grouped, 0x44, "requested-attributes", "printer-description");
    auto description = response(grouped, 0);
    assert(contains(description, "printer-name") && !contains(description, "copies-default"));
    auto legacy = request(11);
    legacy[0] = legacy[1] = 1;
    auto v1 = response(legacy, 0);
    assert(v1[0] == 1 && v1[1] == 1);
    auto higher = request(11);
    higher[1] = 2;
    response(higher, 0x0503);
    response(request(127), 0x0501);
    auto bad = request(11);
    bad.resize(9);
    response(bad, 0x0400);
    auto tooBig = request(11);
    tooBig.insert(tooBig.end(), {0x42, 0xff, 0xff});
    size_t cursor = 8;
    assert(ipp::findEnd(tooBig.data(), tooBig.size(), cursor) == ipp::Parse::malformed);

    assert(!contains(response(request(10), 0), "job-id"));
    for (Text format : {"image/pwg-raster", "image/urf"}) {
        auto check = request(4);
        attr(check, 0x49, "document-format", format);
        assert(!contains(response(check, 0), "job-id"));
    }
    for (auto format : {"image/pwg-raster","image/urf"}) {
        auto gpa = request(11);
        attr(gpa,0x49,"document-format",format);
        assert(has(response(gpa,0),0x32,"printer-resolution-supported",Text(format) == "image/urf" ? dpi300 : dpi203));
        if (Text(format) == "image/urf") {
            attr(gpa,0x44,"requested-attributes","printer-resolution-supported");
            auto preferred = response(gpa,0);
            assert(has(preferred,0x32,"printer-resolution-supported",dpi300));
            assert(!has(preferred,0x32,{},dpi600) && !has(preferred,0x32,{},dpi203));
        }
        for (auto dpi : {dpi203,dpi300,dpi600}) {
            const bool supported = dpi != dpi203 || Text(format) == "image/pwg-raster";
            for (auto op : {ipp::printJob,ipp::validateJob}) {
                for (auto choice : {Text{}, normal, high}) {
                    auto b = request(op);
                    attr(b,0x49,"document-format",format);
                    attr(b,0x22,"ipp-attribute-fidelity",Text("\1",1));
                    b.push_back(2);
                    attr(b,0x32,"printer-resolution",dpi);
                    if (!choice.empty()) attr(b,0x23,"print-quality",choice);
                    b.push_back(3);
                    for (bool defaultPhoto : {false,true}) {
                        auto parsed = ipp::parse(b.data(),b.size(),false,defaultPhoto);
                        assert(parsed.status == (supported ? 0 : ipp::unsupportedAttributes));
                        if (!supported) continue;
                        assert(parsed.resolutionDpi == (dpi == dpi203 ? 203 : dpi == dpi300 ? 300 : 600));
                        assert(parsed.printQuality == (choice == high || (choice.empty() && defaultPhoto) ? 5 : 4));
                    }
                }
            }
        }
    }
    auto unsupported = request(4);
    attr(unsupported,0x22,"ipp-attribute-fidelity",Text("\1",1));
    unsupported.push_back(2);
    attr(unsupported,0x23,"print-quality",Text("\0\0\0\3",4));
    attr(unsupported,0x32,"printer-resolution",Text("\0\0\4\xb0\0\0\4\xb0\3",9));
    auto rejected = response(unsupported,ipp::unsupportedAttributes);
    assert(has(rejected,0x23,"print-quality",Text("\0\0\0\3",4)));
    assert(has(rejected,0x32,"printer-resolution",Text("\0\0\4\xb0\0\0\4\xb0\3",9)));
    auto invalidFormat = request(4);
    attr(invalidFormat, 0x49, "document-format", "application/pdf");
    assert(has(response(invalidFormat, 0x040a), 0x49, "document-format", "application/pdf"));
    auto compressed = request(2);
    attr(compressed, 0x44, "compression", "gzip");
    response(compressed, 0x040f);
    auto collection = request(4);
    attr(collection, 0x22, "ipp-attribute-fidelity", Text("\1", 1));
    collection.push_back(2);
    attr(collection, 0x34, "media-col", {});
    attr(collection, 0x4a, {}, "media-size");
    attr(collection, 0x34, {}, {});
    attr(collection, 0x4a, {}, "y-dimension");
    attr(collection, 0x21, {}, {"\0\0\x74\x04", 4});
    attr(collection, 0x4a, {}, "x-dimension");
    attr(collection, 0x21, {}, {"\0\0\x52\x08", 4});
    attr(collection, 0x37, {}, {});
    attr(collection, 0x37, {}, {});
    response(collection, 0);
    collection.resize(collection.size() - 5);
    response(collection, 0x0400);
    auto wrong = request(4);
    attr(wrong, 0x22, "ipp-attribute-fidelity", Text("\1", 1));
    wrong.push_back(2);
    attr(wrong, 0x44, "media", "iso_a5_148x210mm");
    assert(has(response(wrong, 0x040b), 0x44, "media", "iso_a5_148x210mm"));
    auto relaxed = request(4);
    relaxed.push_back(2);
    attr(relaxed, 0x44, "media", "iso_a5_148x210mm");
    response(relaxed, 1);

    queue.accepting = false;
    response(request(4), 0x0506);
    assert(!contains(response(request(2), 0x0506), "job-id"));
    queue.accepting = true;
    for (auto error : {ipp::tooLarge, ipp::badDocument, ipp::internalError})
        assert(!contains(response(request(2), error, error), "job-id"));
    assert(!contains(response(request(2), ipp::internalError), "job-id"));
    queue.jobs.push_back({7, "Example", "fixture", "application/pdf", 18000, 12});
    queue.jobs.push_back({9, "Example URF", "other", "image/urf", 32000, 29});
    queue.accepting = false; // Last free slot can close after this job was committed.
    auto accepted = response(request(2), 0, 0, 7);
    assert(has(accepted, 0x21, "job-id", Text("\0\0\0\7", 4)));
    assert(has(accepted, 0x23, "job-state", Text("\0\0\0\4", 4)));
    assert(has(accepted, 0x44, "job-state-reasons", "resources-are-not-ready"));
    auto get = request(9, "job-uri", uri + "/7");
    auto known = response(get, 0);
    auto jobTemplate = get;
    attr(jobTemplate, 0x44, "requested-attributes", "job-template");
    auto jobProfile = response(jobTemplate, 0);
    assert(has(jobProfile, 0x44, "media", "iso_a4_210x297mm") && !contains(jobProfile, "job-state"));
    assert(has(known, 0x42, "job-name", "Example") &&
           has(known, 0x49, "document-format-supplied", "application/pdf"));
    assert(has(known, 0x21, "time-at-creation", Text("\0\0\0\x0c", 4)));
    auto list = request(10);
    attr(list, 0x42, "requesting-user-name", "other");
    attr(list, 0x22, "my-jobs", Text("\1", 1));
    attr(list, 0x44, "requested-attributes", "job-name");
    auto mine = response(list, 0);
    assert(has(mine, 0x42, "job-name", "Example URF") && !has(mine, 0x42, "job-name", "Example"));
    auto completed = request(10);
    attr(completed, 0x44, "which-jobs", "completed");
    assert(!contains(response(completed, 0), "job-id"));
    auto limited = request(10);
    attr(limited, 0x21, "limit", Text("\0\0\0\1", 4));
    assert(!contains(response(limited, 0), uri + "/9"));
    response(request(8, "job-uri", uri + "/bogus"), ipp::notFound);
    response(request(9, "job-uri", uri + "/2147483648"), ipp::notFound);
    response(request(8), ipp::badRequest);
    auto cancel = request(8);
    attr(cancel, 0x21, "job-id", Text("\0\0\0\7", 4));
    response(cancel, ipp::internalError, ipp::internalError);
    queue.jobs.erase(queue.jobs.begin());
    response(cancel, 0);
    response(get, ipp::notFound);
    response(cancel, ipp::notFound, ipp::notFound);
    response(cancel, ipp::notPossible, ipp::notPossible);

    using State = ipp::JobState;
    queue.jobs = {
        {1, "Legacy", "u", "image/urf", 150, 0, State::held},
        {2, "Ready", "u", "image/urf", 150, 0, State::queued},
        {3, "Active", "u", "image/urf", 150, 0, State::processing},
        {4, "Suspended", "u", "image/urf", 150, 0, State::interrupted},
        {5, "Forwarded", "u", "image/urf", 150, 0, State::transmitted},
        {6, "Aborted", "u", "image/urf", 150, 0, State::error}
    };
    auto states = [](Text which) {
        auto b = request(10);
        attr(b, 0x44, "which-jobs", which);
        attr(b, 0x44, "requested-attributes", "job-name");
        return response(b, 0);
    };
    auto queued = request(9, "job-uri", uri + "/2");
    assert(has(response(queued, 0), 0x23, "job-state", Text("\0\0\0\4",4)));
    queue.jobs[1].resolutionDpi = 600;
    queue.jobs[1].printQuality = 5;
    auto retained = response(queued,0);
    assert(has(retained,0x32,"printer-resolution",dpi600) && has(retained,0x23,"print-quality",high));
    queue.jobs[1].printQuality = 4;
    queue.jobs[1].photoOverride = true;
    queue.jobs[1].size = 32 * 1024 * 1024 + 1;
    queue.jobs[1].storedBytes = 1024 * 1024;
    queue.jobs[1].compactRaster = true;
    assert(has(response(queued,0),0x23,"print-quality",normal));
    assert(has(response(queued,0),0x21,"job-k-octets",Text("\0\0\x80\x01",4)));
    assert(has(response(queued,0),0x49,"document-format-supplied","image/urf"));
    auto held = states("pending-held");
    assert(contains(held, "Legacy") && contains(held, "Ready") && !contains(held, "Active"));
    queue.transportReady = true;
    assert(has(response(queued, 0), 0x23, "job-state", Text("\0\0\0\3",4)));
    assert(!contains(states("pending-held"), "Ready"));
    auto activePrinter = response(request(11), 0);
    assert(has(activePrinter, 0x23, "printer-state", Text("\0\0\0\4",4)));
    assert(has(activePrinter, 0x21, "queued-job-count", Text("\0\0\0\4",4)));
    auto checkJob = [](int id, char code, Text reason) {
        auto b = response(request(9, "job-uri", uri + "/" + std::to_string(id)), 0);
        const char number[]{0,0,0,code};
        assert(has(b, 0x23, "job-state", Text(number, 4)) && has(b, 0x44, "job-state-reasons", reason));
        assert(has(b, 0x12, "job-impressions-completed", {}));
    };
    checkJob(3, 5, "none");
    checkJob(4, 6, "waiting-for-user-action");
    checkJob(5, 9, "job-completed-successfully");
    assert(has(response(request(9, "job-uri", uri + "/5"), 0), 0x12, "time-at-completed", {}));
    queue.jobs[4].completedAt = 73;
    queue.jobs[4].completionOrder = 1;
    assert(has(response(request(9, "job-uri", uri + "/5"), 0), 0x21, "time-at-completed", Text("\0\0\0I", 4)));
    checkJob(6, 8, "aborted-by-system");
    queue.jobs.push_back({7, "Missing end", "bob", "image/pwg-raster", 30, 0, ipp::JobState::unconfirmed});
    queue.jobs.push_back({8, "Reviewed", "bob", "image/pwg-raster", 30, 0, ipp::JobState::reviewed});
    checkJob(7, 6, "waiting-for-user-action");
    checkJob(8, 9, "job-completed-with-warnings");
    auto finished = states("completed"), unfinished = states("not-completed");
    assert(contains(finished, "Forwarded") && contains(finished, "Aborted") && !contains(finished, "Suspended"));
    assert(contains(unfinished, "Suspended") && !contains(unfinished, "Forwarded") && !contains(unfinished, "Aborted"));
    queue.jobs.clear();
    assert(has(response(request(11), 0), 0x23, "printer-state", Text("\0\0\0\3",4)));
    queue.transportActive = true; // A raw job occupies the same output device.
    assert(has(response(request(11), 0), 0x23, "printer-state", Text("\0\0\0\4",4)));
    queue.paused = true;
    assert(contains(response(request(11), 0), "moving-to-paused"));
    queue.transportActive = false;
    assert(has(response(request(11), 0), 0x44, "printer-state-reasons", "paused"));
    assert(has(response(request(11), 0), 0x23, "printer-state", Text("\0\0\0\5",4)));

    auto body = request(2);
    body.push_back(3);
    auto size = body.size();
    body.resize(ipp::maxAttributes * 2, 0x03);
    cursor = 8;
    assert(ipp::findEnd(body.data(), body.size(), cursor) == ipp::Parse::complete && cursor == size);
}
