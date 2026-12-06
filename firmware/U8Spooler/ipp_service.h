#pragma once
#include <ArduinoJson.h>

namespace ippService {
void poll(bool changingNetwork = false, bool photoDefault = false, bool forcePhoto = false);
void describe(JsonObject state);
}
