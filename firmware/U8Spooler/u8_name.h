#pragma once
#include <string_view>

namespace blePrinter {
// Validate a name supplied by the UI or stored in preferences.
inline std::string_view canonicalName(std::string_view name) {
    while (!name.empty() && name.back() == '\0') name.remove_suffix(1);
    if (name.size() != 10 || name.substr(0, 3) != "U8_" || name.substr(7) != "_LE") return {};
    for (char c : name.substr(3, 4))
        if (!(c >= '0' && c <= '9') && !(c >= 'A' && c <= 'F') && !(c >= 'a' && c <= 'f')) return {};
    return name;
}

// For discovery, accept the complete display name before the first C terminator.
// Record the full AD field length separately for diagnostics.
inline std::string_view advertisedName(std::string_view field) {
    return canonicalName(field.substr(0, field.find('\0')));
}
}
