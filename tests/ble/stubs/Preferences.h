#pragma once
#include "Arduino.h"
#include <map>
#include <vector>
struct Preferences {
    std::map<std::string, std::vector<uint8_t>> values;
    bool remove(const char* key) { return values.erase(key) != 0; }
    bool begin(const char*, bool) { return true; }
    String getString(const char*, const char* v) { return v; }
    bool putString(const char*, const char*) { return true; }
    size_t getBytesLength(const char* key) {
        auto item = values.find(key);
        return item == values.end() ? 0 : item->second.size();
    }
    size_t getBytes(const char* key, void* out, size_t size) {
        const auto item = values.find(key);
        if (item == values.end() || item->second.size() > size)
            return 0;
        std::memcpy(out, item->second.data(), item->second.size());
        return item->second.size();
    }
    size_t putBytes(const char* key, const void* bytes, size_t size) {
        const auto* data = static_cast<const uint8_t*>(bytes);
        values[key] = {data, data + size};
        return size;
    }
};
