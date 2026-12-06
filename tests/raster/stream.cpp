// Feed arbitrary network fragments into the actual receiver.
#include "raster_stream.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <vector>

struct Output { FILE* file; size_t remaining; };
bool sink(void* ctx, const uint8_t* bytes, size_t count) {
    auto& out = *static_cast<Output*>(ctx);
    if (count > out.remaining) return false;
    out.remaining -= count;
    return fwrite(bytes,1,count,out.file) == count;
}

int main(int argc, char** argv) {
    if (argc != 7 && argc != 8) return 2;
    FILE* input = fopen(argv[1],"rb");
    Output output{fopen(argv[2],"wb"),strtoul(argv[5],nullptr,10)};
    if (!input || !output.file) return 2;
    std::vector<uint8_t> chunk(strtoul(argv[4],nullptr,10));
    if (chunk.empty()) return 2;
    u8Raster::Stream stream;
    // Model an IPP request whose retained attribute views end immediately before the workspace.
    uint8_t attributes[4098]{};
    attributes[0] = 0x5a;
    attributes[4097] = 0xa5;
    auto* tail = getenv("U8_TEST_BORROW") ? attributes + 1 : nullptr;
    auto status = stream.init(u8Raster::Quality(atoi(argv[3])),sink,&output,argv[6],argc == 8,tail,4096);
    while (status == u8Raster::Result::ok) {
        const auto count = fread(chunk.data(),1,chunk.size(),input);
        if (!count) break;
        status = stream.chunk(chunk.data(),count);
    }
    if (status == u8Raster::Result::ok) status = stream.finish();
    stream.reset();
    if (attributes[0] != 0x5a || attributes[4097] != 0xa5) return 3;
    fclose(input);
    fclose(output.file);
    printf("%u\n",unsigned(status));
}
