#pragma once
#include <ArduinoJson.h>

namespace wiredWifi {
void begin();
void poll();
void describe(JsonObject network);
// Main-loop calls only. Returns an HTTP status; a 202 starts on a later poll.
int requestChange(JsonObjectConst body, const char*& code, const char*& message);
bool changing();
}
