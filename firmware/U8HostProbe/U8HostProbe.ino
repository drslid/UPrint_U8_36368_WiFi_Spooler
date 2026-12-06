// Optional MAX3421E bench test. The network firmware is a separate sketch.
#include <Adafruit_TinyUSB.h>
#include <SPI.h>
#include <u8_a4.h>
#include "u8_endpoints.h"

#ifndef U8_MAX3421_IRQ
#define U8_MAX3421_IRQ 22
#endif

#if !CFG_TUH_API_EDPT_XFER
#error "Enable CFG_TUH_API_EDPT_XFER for the Adafruit TinyUSB library (build_opt.h)."
#endif

Adafruit_USBH_Host host(&SPI, SCK, MOSI, MISO, SS, U8_MAX3421_IRQ);
tusb_desc_endpoint_t endpointOut{}, endpointIn{};
uint8_t candidate = 0, mounted = 0;
uint32_t generation = 0;
bool hostStarted = false, reconnectRequired = false;

// Host callbacks execute in host.task(). Buffers stay valid even after an abort.
uint8_t bulk[1024];
uint32_t transferToken = 0, actualBytes = 0;
bool completed = false, transferOK = false;
constexpr uint32_t transferTimeoutMs = 5000, pageTimeoutMs = 180000;
size_t commandLength = 0;

void discardCommands() {
    commandLength = 0;
    for (int n = Serial.available(); n > 0; --n) Serial.read();
}

extern "C" bool tuh_enum_descriptor_configuration_cb(uint8_t address, uint8_t,
                                                      const tusb_desc_configuration_t* config) {
    uint16_t vid, pid;
    if (!tuh_vid_pid_get(address, &vid, &pid) || vid != 0x5958 || pid != 0x0800 ||
        tuh_speed_get(address) != TUSB_SPEED_FULL) return false;
    const uint8_t* data = reinterpret_cast<const uint8_t*>(config);
    uint16_t total = uint16_t(data[2]) | (uint16_t(data[3]) << 8);
    U8Endpoints eps;
    if (total > CFG_TUH_ENUMERATION_BUFSIZE || !findU8Endpoints(data, total, eps)) {
        Serial.println("U8 detectee, configuration USB inattendue.");
        return false;
    }
    memcpy(&endpointOut, data + eps.out, sizeof(endpointOut));
    memcpy(&endpointIn, data + eps.in, sizeof(endpointIn));
    candidate = address;
    return true;
}

extern "C" void tuh_mount_cb(uint8_t address) {
    if (address != candidate) return;
    if (!tuh_edpt_open(address, &endpointOut)) {
        Serial.println("Echec d'ouverture Bulk OUT.");
        return;
    }
    if (!tuh_edpt_open(address, &endpointIn)) {
        tuh_edpt_close(address, endpointOut.bEndpointAddress);
        Serial.println("Echec d'ouverture Bulk IN.");
        return;
    }
    ++generation;
    mounted = address;
    reconnectRequired = false;
    discardCommands();
    Serial.println("U8 5958:0800, interface 07/01/02, Bulk OUT 01 et IN 81, 64 octets.");
    Serial.println("Charger une feuille A4 puis saisir TEST et Entree pour une page.");
}

extern "C" void tuh_umount_cb(uint8_t address) {
    if (address != candidate) return;
    ++generation;
    candidate = mounted = 0;
    Serial.println("U8 deconnectee.");
}

void transferDone(tuh_xfer_t* xfer) {
    if (xfer->user_data == transferToken) {
        completed = true;
        transferOK = xfer->result == XFER_RESULT_SUCCESS;
        actualBytes = xfer->actual_len;
    }
}

// One transfer at a time, never retry a prefix after a short write or timeout.
bool transfer(size_t length, uint32_t pageStart, uint32_t pageGeneration) {
    if (generation != pageGeneration || !mounted || !tuh_ready(mounted) ||
        (millis() - pageStart) >= pageTimeoutMs) return false;
    completed = false;
    tuh_xfer_t xfer{};
    xfer.daddr = mounted;
    xfer.ep_addr = endpointOut.bEndpointAddress;
    xfer.buffer = bulk;
    xfer.buflen = length;
    xfer.user_data = ++transferToken;
    xfer.complete_cb = transferDone;
    const uint32_t start = millis();
    if (!tuh_edpt_xfer(&xfer)) return false;
    for (;;) {
        host.task(0);
        if (generation != pageGeneration || !mounted) return false;
        if (millis() - start >= transferTimeoutMs || millis() - pageStart >= pageTimeoutMs ||
            !tuh_ready(mounted)) {
            ++transferToken;
            tuh_edpt_abort_xfer(mounted, xfer.ep_addr);
            return false;
        }
        if (completed) return transferOK && actualBytes == length;
        delay(1);
    }
}

bool readMotifA(unsigned y, uint8_t* row) {
    memset(row, 0, u8::rowBytes);
    // Measured printable-canvas coordinates of the three byte-aligned black rectangles.
    if (y >= 240 && y < 248) memset(row + 25, 0xff, 20);
    if (y >= 288 && y < 304) {
        memset(row + 25, 0xff, 2);
        memset(row + 31, 0xff, 2);
    }
    return true;
}

void printTestPage() {
    if (!mounted || !tuh_ready(mounted) || reconnectRequired) {
        Serial.println("TEST indisponible. Verifier ou reconnecter la U8.");
        return;
    }
    const uint32_t start = millis(), pageGeneration = generation;
    size_t used = 0, confirmed = 0;
    auto flushBlock = [&] {
        if (!used) return true;
        if (!transfer(used, start, pageGeneration)) return false;
        confirmed += used;
        used = 0;
        return true;
    };
    auto write = [&](const uint8_t* data, size_t count) {
        while (count) {
            const size_t n = std::min(count, sizeof(bulk) - used);
            memcpy(bulk + used, data, n);
            used += n;
            data += n;
            count -= n;
            if (used == sizeof(bulk) && !flushBlock()) return false;
        }
        return true;
    };
    if (u8::writeA4Page(readMotifA, write) && flushBlock()) {
        Serial.printf("Motif A transmis (%u octets). Verifier le papier.\n", unsigned(confirmed));
    } else {
        if (generation == pageGeneration) reconnectRequired = true;
        Serial.printf("Transfert interrompu (%u octets par blocs confirmes). Verifier le papier et reconnecter.\n",
                      unsigned(confirmed));
    }
}

void setup() {
    Serial.begin(115200);
    hostStarted = host.begin(1);
    Serial.println(hostStarted ? "Sonde MAX3421E en attente de la U8." : "Initialisation MAX3421E en echec.");
}

void loop() {
    if (hostStarted) host.task(0);
    constexpr char command[] = "TEST";
    for (int n = Serial.available(); n > 0; --n) {
        const int c = Serial.read();
        if (c == '\n' || c == '\r') {
            if (commandLength == sizeof(command) - 1) {
                printTestPage();
                discardCommands();
                break;
            }
            commandLength = 0;
        } else if (commandLength < sizeof(command) - 1 && c == command[commandLength]) {
            ++commandLength;
        } else {
            commandLength = sizeof(command);  // Ignore this entire line.
        }
    }
    delay(1);
}
