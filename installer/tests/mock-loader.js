import { md5Hex } from './esp-tools.js?original';
export { md5Hex };
const probe = window.probe;
export class Transport {
  constructor(port) {
    this.port = port;
  }
  async read() {
    return Uint8Array.from(md5Hex(this.table).match(/../g), (b) => parseInt(b, 16));
  }
  async disconnect() {
    await this.port.close();
  }
}
export class ESPLoader {
  constructor({ transport }) {
    this.transport = transport;
    this.chip = {
      CHIP_NAME: probe.chip,
      async readEfuse(_, word) {
        (probe.efuseReads ??= []).push(word);
        if (word === 0) return (probe.cryptCount || 0) << 20;
        if (word === 6) return probe.secureBoot || 0;
        throw Error('Mot eFuse inattendu');
      }
    };
  }
  async detectChip(mode) {
    probe.resetMode = mode;
    await this.transport.port.open({ baudRate: 115200 });
  }
  async getSecurityInfo() {
    return { parsedFlags: {}, flashCryptCnt: 0 };
  }
  async runStub() {
    probe.stubRuns = (probe.stubRuns || 0) + 1;
    this.IS_STUB = true;
  }
  isUsbJtagSerialPort() {
    return true;
  }
  get syncStubDetected() {
    return probe.kind === 'stub';
  }
  async readReg(address) {
    if (address === 0x4087f580) return probe.kind === 'uart' ? 0 : 3;
    if (address === 0x600b1c1c) return 7;
    throw Error('Lecture inattendue');
  }
  async writeReg(address, value) {
    (probe.registers ??= []).push([address, value]);
  }
  async detectFlashSize() {
    return probe.capacity;
  }
  async readFlash(start, size) {
    probe.reads.push([start, size]);
    const table = new Uint8Array(size).fill(255);
    if (probe.kind === 'same' || probe.kind === 'previous-n16') {
      const directory = probe.chip === 'ESP32' ? 'firmware/wroom32' : 'firmware';
      const manifest = await (await fetch(directory + '/manifest.json')).json();
      const part = manifest.parts.find((p) => p.offset === 0x8000);
      table.set(new Uint8Array(await (await fetch(part.path)).arrayBuffer()));
      if (probe.kind === 'previous-n16') {
        const view = new DataView(table.buffer);
        const offset = 5 * 32;
        if (view.getUint32(offset + 4, true) !== 0x400000) throw Error('Partition photo attendue');
        table.fill(255, offset);
        table[offset] = table[offset + 1] = 0xeb;
        const previousMd5 = md5Hex(table.subarray(0, offset));
        table.set(previousMd5.match(/../g).map((byte) => parseInt(byte, 16)), offset + 16);
      }
    } else if (probe.kind === 'original-wroom') {
      // Only partition metadata from the observed 4 MiB factory layout.
      const metadata = [
        [1, 2, 0x9000, 0x6000, 'nvs'], [1, 1, 0xf000, 0x1000, 'phy_init'],
        [0, 0, 0x10000, 0x1f0000, 'factory'], [1, 0x81, 0x200000, 0x200000, 'vfs']
      ];
      const view = new DataView(table.buffer);
      metadata.forEach(([type, subtype, start, length, label], index) => {
        const i = index * 32;
        table.fill(0, i, i + 32);
        view.setUint16(i, 0x50aa, true);
        table[i + 2] = type;
        table[i + 3] = subtype;
        view.setUint32(i + 4, start, true);
        view.setUint32(i + 8, length, true);
        table.set(new TextEncoder().encode(label), i + 12);
      });
      const i = metadata.length * 32;
      table[i] = table[i + 1] = 0xeb;
      table.set(md5Hex(table.subarray(0, i)).match(/../g).map(b => parseInt(b, 16)), i + 16);
    } else if (['layout', 'app-layout'].includes(probe.kind)) {
      const view = new DataView(table.buffer);
      view.setUint16(0, 0x50aa, true);
      table[2] = probe.kind === 'app-layout' ? 0 : 1;
      table[3] = 0x82;
      view.setUint32(4, 0x910000, true);
      view.setUint32(8, 0x100000, true);
      table.fill(0, 12, 32);
      table.set(new TextEncoder().encode('spiffs'), 12);
    } else if (probe.kind === 'broken') table[0] = 0;
    this.transport.table = table;
    return table;
  }
  async writeFlash(options) {
    probe.writes.push({
      addresses: options.fileArray.map((f) => f.address),
      typed: options.fileArray.every((f) => f.data instanceof Uint8Array),
      eraseAll: options.eraseAll,
      flashSize: options.flashSize,
      verify: typeof options.calculateMD5Hash === 'function'
    });
    if (probe.kind === 'failure') throw Error('Échec de la vérification.');
    options.fileArray.forEach((f, i) => options.reportProgress(i, f.data.length, f.data.length));
  }
  async after(mode, usesUsbOtg, sequence) {
    probe.after = mode;
    probe.resetArgs = [mode, usesUsbOtg, sequence];
  }
}
