#include "../../firmware/U8Spooler/u8_name.h"
#include <cassert>
#include <string_view>

using blePrinter::canonicalName;
using namespace std::string_view_literals;

int main() {
    constexpr char selected[] = "U8_1a2B_LE";
    assert(canonicalName("U8_1a2B_LE"sv) == selected);
    assert(canonicalName("U8_1a2B_LE\0"sv) == selected);
    assert(canonicalName("U8_1a2B_LE\0\0\0"sv) == selected);

    const auto other = canonicalName("U8_1a3B_LE\0"sv);
    assert(other == "U8_1a3B_LE"sv && other != selected);

    assert(canonicalName("U8_1a2B_LE\0X"sv).empty());
    assert(canonicalName("U8_1a2B_LE\0\0X\0"sv).empty());
    assert(canonicalName("U8_1a\0B_LE"sv).empty());
    assert(blePrinter::advertisedName("U8_1a2B_LE\0\xff"sv) == selected);
    assert(blePrinter::advertisedName("U8_1a2B_LEX\0"sv).empty());
    assert(blePrinter::advertisedName("U8_1a\0B_LE"sv).empty());
}
