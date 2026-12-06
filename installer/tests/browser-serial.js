// This serial port exists only in the Playwright browser context.
window.probe = {
  chip: 'ESP32-C6',
  capacity: '16MB',
  kind: 'ok',
  reads: [],
  writes: [],
  commands: [],
  signals: [],
  closes: 0
};
const probe = window.probe;
const encoder = new TextEncoder();
const port = {
  getInfo: () => ({ usbVendorId: 0x303a, usbProductId: 0x1001 }),
  async open(settings) {
    probe.settings = settings;
    let receiver;
    this.readable = new ReadableStream({
      start(controller) {
        receiver = controller;
      }
    });
    this.writable = new WritableStream({
      write(bytes) {
        const line = new TextDecoder().decode(bytes);
        if (!line.startsWith('U8 ') || !line.endsWith('\n')) throw Error('trame invalide');
        const command = JSON.parse(line.slice(3));
        probe.commands.push(command);
        const message = {
          device: probe.kind === 'other' ? 'autre-carte' : 'uprint-u8-c6',
          id: command.id,
          ok: true,
          connected: false,
          ssid: '',
          ip: ''
        };
        if (command.op === 'status') Object.assign(message, probe.saved);
        if (command.op === 'wifi') {
          if (probe.kind === 'reject') {
            message.ok = false;
            message.error = command.password;
            Object.assign(message, probe.refusal);
            if (probe.restored) probe.saved = probe.restored;
          } else
            Object.assign(message, {
              connected: true,
              ssid: command.ssid,
              ip: probe.kind === 'badip' ? 'bad.example/' : '192.168.10.8'
            });
        }
        receiver.enqueue(encoder.encode('Message de démarrage\nU8 {"id":"ancien","ok":true}\n'));
        const answer = encoder.encode('U8 ' + JSON.stringify(message) + '\n');
        receiver.enqueue(answer.subarray(0, 7));
        receiver.enqueue(answer.subarray(7));
      }
    });
  },
  async setSignals(s) {
    probe.signals.push(s);
  },
  async close() {
    this.readable = null;
    this.writable = null;
    probe.closes++;
  }
};
Object.defineProperty(navigator, 'serial', {
  value: {
    addEventListener() {},
    async requestPort(options) {
      probe.filters = options.filters;
      if (probe.kind === 'cancel') throw new DOMException('Cancel', 'NotFoundError');
      return port;
    }
  }
});
