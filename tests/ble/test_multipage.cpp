// Linux, use the test_stop.cpp compiler flags with -Wl,--wrap=fopen,--wrap=fwrite,--wrap=unlink.
#include "Arduino.h"
#include "NimBLEDevice.h"
#include "ble_printer.h"
#include "raster_convert.h"
#include <sys/stat.h>
#include <unistd.h>

namespace {
constexpr uint32_t page = u8Raster::nativePageBytes;
const char* scratch;
std::string mode;
FILE* rendering = nullptr;
unsigned renders = 0;
bool stoppedInSecondRender = false;
struct Done {};
} // namespace
extern "C" FILE* __real_fopen(const char*, const char*);
extern "C" size_t __real_fwrite(const void*, size_t, size_t, FILE*);
extern "C" int __real_unlink(const char*);
extern "C" int __wrap_unlink(const char* name) {
    if (strcmp(name, "/littlefs/u8-render.tmp"))
        return __real_unlink(name);
    assert(blePrinter::renderGeneration() % 2 == 1);
    return __real_unlink(scratch);
}
extern "C" FILE* __wrap_fopen(const char* name, const char* access) {
    if (strcmp(name, "/littlefs/u8-render.tmp"))
        return __real_fopen(name, access);
    if (access[0] == 'w')
        assert(::access(scratch, F_OK) == -1 && errno == ENOENT);
    FILE* file = __real_fopen(scratch, access);
    if (file && access[0] == 'w') {
        ++renders;
        rendering = file;
    }
    return file;
}
extern "C" size_t __wrap_fwrite(const void* data, size_t size, size_t count, FILE* file) {
    if (file == rendering && renders == 2 && mode == "disk") {
        errno = ENOSPC;
        return 0;
    }
    if (file == rendering && renders == 2 && mode == "stop-render" && !stoppedInSecondRender)
        stoppedInSecondRender = blePrinter::requestStop(51);
    return __real_fwrite(data, size, count, file);
}

int main(int argc, char** argv) {
    using namespace blePrinter;
    assert(argc == 2 || argc == 4);
    mode = argv[1];
    const bool real = argc == 4 && mode == "original";
    assert(real || mode == "three" || mode == "disk" || mode == "stop" || mode == "stop-render" ||
           mode == "bad-tail" || mode == "no-aa");
    char sourcePath[] = "/tmp/u8-raster-source-XXXXXX", rendered[] = "/tmp/u8-rendered-XXXXXX";
    FILE* src = fdopen(mkstemp(sourcePath), "wb+");
    close(mkstemp(rendered));
    unlink(rendered);
    scratch = rendered;
    // An IPP record prefix, followed by three A4 W8 URF pages at 72 DPI.
    const uint8_t header[] = {'i', 'p', 'p', 'U', 'N', 'I', 'R', 'A', 'S', 'T', 0, 0, 0, 0, 3};
    fwrite(header, 1, real ? 3 : sizeof(header), src);
    if (real) {
        FILE* captured = fopen(argv[2], "rb");
        assert(captured);
        uint8_t bytes[8192];
        while (size_t count = fread(bytes, 1, sizeof(bytes), captured))
            assert(fwrite(bytes, 1, count, src) == count);
        assert(!ferror(captured));
        fclose(captured);
    }
    for (unsigned p = 0; !real && p < 3; ++p) {
        uint8_t h[32]{};
        h[0] = 8;
        h[14] = 2;
        h[15] = 83;
        h[18] = 3;
        h[19] = 74;
        h[23] = 72;
        fwrite(h, 1, sizeof(h), src);
        for (unsigned row = 0; row < 842;) {
            const unsigned run = std::min(256u, 842 - row);
            fputc(run - 1, src);
            for (unsigned x = 0; x < 595;) {
                const unsigned n = std::min(128u, 595 - x);
                fputc(n - 1, src);
                fputc(p * 118 + (x + row) % 16, src);
                x += n;
            }
            row += run;
        }
    }
    const uint32_t size = ftell(src) - 3;
    FILE* reference = real ? fopen(argv[3], "rb") : tmpfile();
    assert(reference);
    if (!real) {
        unsigned pages = 0;
        assert(u8Raster::convert(src, 3, size, reference, 3 * page, pages) == u8Raster::Result::ok &&
               pages == 3);
    }
    rewind(reference);
    std::vector<uint8_t> expected(3 * page);
    assert(fread(expected.data(), 1, expected.size(), reference) == expected.size());
    assert(fgetc(reference) == EOF);
    fclose(reference);
    fclose(src);
    bool started = false, stopCalled = false;
    unsigned waits = 0;
    commandProperty = real;
    sendAA = mode != "no-aa" && mode != "stop";
    idle = [&] {
        if (!started) {
            if (real) {
                uint8_t limit[] = {2, 100, 0}, grant[] = {1, 8};
                ff03.callback(&ff03, limit, 3, true);
                ff03.callback(&ff03, grant, 2, true);
            }
            Work work{51, 3, size - uint32_t(mode == "bad-tail"), page, true, {}};
            strlcpy(work.path, sourcePath, sizeof(work.path));
            assert(start(work));
            started = true;
            return;
        }
        Completion done{};
        assert(take(done));
        const uint32_t count = real || mode == "three" ? 3 * page : mode == "bad-tail" ? 0 : page;
        assert(done.outcome == (real || mode == "three" ? Outcome::transmitted
                                : mode == "bad-tail"    ? Outcome::error
                                                        : Outcome::interrupted));
        assert(attBytes.size() == count && bytesSubmitted() == count && bytesSent() == (real ? 0 : count));
        assert(std::equal(attBytes.begin(), attBytes.end(), expected.begin()));
        assert(mode != "three" || renders == 3);
        assert(mode != "disk" || renders == 2);
        assert(mode != "stop" || stopCalled);
        assert(mode != "stop-render" || (renders == 2 && stoppedInSecondRender));
        if (count)
            assert(bytesTotal() == 3 * page);
        assert(renderGeneration() % 2 == 0);
        assert(access(scratch, F_OK) == -1 && errno == ENOENT);
        throw Done{};
    };
    observeWrite = [&](size_t, bool response) {
        assert(response == !real && bytesSubmitted() == attBytes.size() && bytesTotal() == 3 * page);
        if (real && writes % 8 == 7) {
            uint8_t grant[] = {1, 8};
            ff03.callback(&ff03, grant, 2, true);
        }
        struct stat st {};
        assert(!stat(scratch, &st) && st.st_size == page);
        assert(renders == 1 + attBytes.size() / page);
    };
    delayHook = [&](unsigned t) {
        if (mode == "stop" && t == 20 && ++waits == 1)
            stopCalled = requestStop(51);
    };
    begin();
    try {
        runWorker(nullptr);
        assert(false);
    } catch (const Done&) {
    }
    unlink(sourcePath);
    unlink(rendered);
    puts(argv[1]);
}
