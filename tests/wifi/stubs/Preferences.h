#pragma once
#include "Arduino.h"
#include <vector>

class Preferences {
public:
    static inline std::vector<char> profile;
    static inline int writes;
    static inline bool canOpen = true, canWrite = true;
    bool begin(const char*, bool) { return canOpen; }
    size_t getBytesLength(const char*) { return profile.size(); }
    size_t getBytes(const char*, void* dst, size_t length) {
        if (length != profile.size()) return 0;
        if (length) memcpy(dst, profile.data(), length);
        return length;
    }
    size_t putBytes(const char*, const void* src, size_t length) {
        ++writes;
        if (!canWrite) return 0;
        const char* data = static_cast<const char*>(src);
        profile.assign(data, data + length);
        return length;
    }
};
