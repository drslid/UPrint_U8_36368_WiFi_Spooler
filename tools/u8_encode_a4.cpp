// Convert a binary PBM page into the U8's A4 portrait print stream.
#include "../firmware/driver/u8_a4.h"
#include <cctype>
#include <cstdio>
#include <fstream>
#include <limits>
#include <string>

namespace {
std::string token(std::istream& input) {
    while (input >> std::ws && input.peek() == '#')
        input.ignore(std::numeric_limits<std::streamsize>::max(), '\n');
    std::string result;
    for (int c; (c = input.peek()) != EOF && c != '#' && !std::isspace(c); ) {
        if (result.size() >= 16) return {};
        result.push_back(static_cast<char>(input.get()));
    }
    return result;
}
}

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fputs("Usage: u8_encode_a4 page.pbm page.prn\n", stderr);
        return 2;
    }
    std::ifstream input(argv[1], std::ios::binary);
    if (token(input) != "P4" || token(input) != std::to_string(u8::width) ||
        token(input) != std::to_string(u8::height)) {
        std::fputs("Expected a P4 monochrome PBM, 1616 by 2328 pixels.\n", stderr);
        return 1;
    }
    if (input.peek() == '#') {
        while (input && input.peek() != '\r' && input.peek() != '\n') input.get();
    }
    const int separator = input.get();
    if (separator == EOF || !std::isspace(separator)) return 1;
    auto raster = input.tellg();
    const bool possibleCRLF = separator == '\r' && input.peek() == '\n';
    input.seekg(0, std::ios::end);
    const std::streamoff pageSize = u8::rowBytes * u8::height;
    if (possibleCRLF && input.tellg() - raster == pageSize + 1) raster += 1;
    if (!input || input.tellg() - raster != pageSize) {
        std::fputs("Expected exactly one complete raster.\n", stderr);
        return 1;
    }
    std::FILE* output = std::fopen(argv[2], "wbx");
    if (!output) {
        std::perror("Cannot create new PRN file");
        return 1;
    }
    auto readRow = [&](unsigned y, uint8_t* row) {
        input.seekg(raster + static_cast<std::streamoff>(y * u8::rowBytes));
        return bool(input.read(reinterpret_cast<char*>(row), u8::rowBytes));
    };
    auto write = [&](const uint8_t* data, size_t count) {
        return std::fwrite(data, 1, count, output) == count;
    };
    const bool encoded = u8::writeA4Page(readRow, write);
    if (std::fclose(output) || !encoded) {
        std::remove(argv[2]);
        std::fputs("Incomplete PRN output.\n", stderr);
        return 1;
    }
    return 0;
}
