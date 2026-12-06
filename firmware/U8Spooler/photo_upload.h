#pragma once
#include "spooler.h"

namespace webPhoto {
// Multipart chunks may split any PWG header, control byte or literal run.
// Validate the single page during reception, before the queue can publish it.
class Upload {
public:
    static constexpr size_t limit = 550 * 1024;
    ippQueue::Result begin(std::string_view filename, uint8_t quality);
    ippQueue::Result append(const uint8_t* bytes, size_t count);
    ippQueue::Result finish(size_t multipartSize, uint32_t& id);
    void abort();
    bool active() const { return ownsWriter; }

private:
    enum class Phase { header, repeat, control, payload, done };
    bool check(const uint8_t* bytes, size_t count);
    void endPacket();
    uint8_t header[460]; // Prefix containing the magic and the required PWG fields.
    size_t received = 0;
    unsigned rowsLeft = 0, rowBytes = 0, payloadLeft = 0;
    Phase phase = Phase::header;
    bool ownsWriter = false;
};
}
