#include "../../firmware/U8HostProbe/u8_endpoints.h"

#include <algorithm>
#include <cassert>
#include <cstdio>
#include <vector>

using Bytes = std::vector<uint8_t>;

static void setLength(Bytes& bytes) {
    bytes[2] = static_cast<uint8_t>(bytes.size());
    bytes[3] = static_cast<uint8_t>(bytes.size() >> 8);
}

int main() {
    Bytes u8{
        9, 2, 32, 0, 1, 1, 0, 0xc0, 50,
        9, 4, 0, 0, 2, 7, 1, 2, 0,
        7, 5, 0x01, 2, 64, 0, 0,
        7, 5, 0x81, 2, 64, 0, 0
    };
    U8Endpoints eps;
    assert(findU8Endpoints(u8.data(), u8.size(), eps));
    assert(eps.out == 18 && eps.in == 25);
    auto reversed = u8;
    std::swap(reversed[20], reversed[27]);
    assert(findU8Endpoints(reversed.data(), reversed.size(), eps));
    assert(eps.out == 25 && eps.in == 18);

    for (size_t n = 0; n < u8.size(); ++n) {
        assert(!findU8Endpoints(u8.data(), n, eps));
    }

    for (auto mutation : std::vector<std::pair<size_t, uint8_t>>{
             {5, 2}, {11, 1}, {12, 1}, {13, 1}, {14, 8}, {15, 2},
             {16, 1}, {18, 1}, {18, 32}, {21, 3}, {22, 32}, {23, 1},
             {27, 0x01}, {27, 0x82}}) {
        auto different = u8;
        different[mutation.first] = mutation.second;
        assert(!findU8Endpoints(different.data(), different.size(), eps));
    }

    Bytes split = u8;
    split.insert(split.begin() + 25, {9, 4, 0, 1, 1, 7, 1, 2, 0});
    setLength(split);
    assert(!findU8Endpoints(split.data(), split.size(), eps));

    auto extra = u8;
    extra.insert(extra.end(), u8.begin() + 18, u8.begin() + 25);
    setLength(extra);
    assert(!findU8Endpoints(extra.data(), extra.size(), eps));
    std::puts("Descripteurs U8 : ordre et identite, 32 troncatures, 14 mutations et limites d'interface verifies.");
}
