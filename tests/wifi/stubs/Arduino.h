#pragma once
#define ARDUINOJSON_ENABLE_ARDUINO_STRING 1
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>

class String : public std::string {
public:
    using std::string::string;
    String(const std::string& value) : std::string(value) {}
    String& operator=(const char* value) { assign(value ? value : ""); return *this; }
    bool isEmpty() const { return empty(); }
    bool concat(const char* data) { append(data); return true; }
};
inline String operator+(const std::string& text, int value) { return text + std::to_string(value); }

inline unsigned long clockMs;
inline unsigned long millis() { return clockMs; }

inline size_t testStrlcpy(char* dst, const char* src, size_t capacity) {
    size_t length = strlen(src);
    if (capacity) {
        size_t count = std::min(length, capacity - 1);
        memcpy(dst, src, count);
        dst[count] = 0;
    }
    return length;
}
#define strlcpy testStrlcpy

struct FakeSerial {
    std::string input, output;
    bool available() { return !input.empty(); }
    int read() {
        unsigned char ch = input.front();
        input.erase(0, 1);
        return ch;
    }
    void print(const String& text) { output += text; }
    void write(char ch) { output += ch; }
};
inline FakeSerial Serial;
