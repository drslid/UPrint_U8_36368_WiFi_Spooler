import { ESPLoader, Transport, md5Hex } from './assets/esp-tools.js';

const sector = 4096;
const tableAddress = 0x8000;
const profiles = {
  c6: { chip: 'ESP32-C6', id: 13, mb: 16, sizeCode: 4, boot: 0, dir: 'firmware' },
  wroom32: { chip: 'ESP32', id: 0, mb: 4, sizeCode: 2, boot: 0x1000, dir: 'firmware/wroom32' }
};
const hex = (bytes) => Array.from(bytes, (b) => b.toString(16).padStart(2, '0')).join('');
const appPartition = (entry) => entry.type === 0 && entry.start === 0x10000;
const photoStore = (p) => p.name === 'ippstore' && p.type === 1 && p.subtype === 0x83 &&
  p.start === 0x400000 && p.size === 0xc00000 && p.flags === 0;
const protectedData = (entry) => entry.type === 1 && [2, 4, 0x81, 0x82, 0x83].includes(entry.subtype);

function partitions(bytes, flashBytes) {
  const result = [];
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  for (let i = 0; i + 32 <= Math.min(bytes.length, 0xc00); i += 32) {
    const magic = view.getUint16(i, true);
    if (magic === 0xffff) break;
    if (magic === 0xebeb) {
      if (md5Hex(bytes.subarray(0, i)) !== hex(bytes.subarray(i + 16, i + 32))) {
        throw new Error('Somme de contrôle de la table de partitions incorrecte.');
      }
      break;
    }
    if (magic !== 0x50aa) throw new Error('Table de partitions illisible. Installation arrêtée.');
    const start = view.getUint32(i + 4, true),
      size = view.getUint32(i + 8, true);
    if (!size || start < 0x9000 || start % sector || start + size > flashBytes) {
      throw new Error('Partition existante ou fournie hors limites.');
    }
    result.push({
      type: bytes[i + 2],
      subtype: bytes[i + 3],
      start,
      size,
      flags: view.getUint32(i + 28, true),
      name: new TextDecoder().decode(bytes.subarray(i + 12, i + 28)).split('\0')[0]
    });
  }
  if (!result.length) throw new Error('La table de partitions est vide.');
  return result;
}

async function local(path) {
  const response = await fetch(path, { cache: 'no-store', redirect: 'error' });
  if (!response.ok)
    throw new Error('Fichier du firmware manquant. Rouvrez l’installateur depuis le dossier complet.');
  return response;
}

export async function loadFirmware(profile = 'c6') {
  const board = profiles[profile];
  if (!Object.hasOwn(profiles, profile)) throw new Error('Modèle de carte inconnu.');
  const capacity = board.mb * 1024 * 1024;
  const manifest = await (await local(board.dir + '/manifest.json')).json();
  if (manifest.chip !== board.chip || !Array.isArray(manifest.parts) || manifest.parts.length !== 4) {
    throw new Error('Le manifeste doit contenir les quatre segments du firmware ' + board.chip + '.');
  }
  const files = [];
  for (const address of [board.boot, tableAddress, 0xe000, 0x10000]) {
    const part = manifest.parts.find((p) => p.offset === address);
    if (
      !part ||
      typeof part.path !== 'string' || !part.path.startsWith(board.dir + '/') ||
      !/^[A-Za-z0-9_-][A-Za-z0-9._-]*\.bin$/.test(part.path.slice(board.dir.length + 1)) ||
      !/^[a-f0-9]{64}$/i.test(part.sha256)
    ) {
      throw new Error('Segment absent, adresse ou empreinte incorrecte dans le manifeste.');
    }
    const data = new Uint8Array(await (await local(part.path)).arrayBuffer());
    if (
      !data.length ||
      hex(new Uint8Array(await crypto.subtle.digest('SHA-256', data))) !== part.sha256.toLowerCase()
    ) {
      throw new Error('Empreinte SHA-256 incorrecte pour ' + part.path + '.');
    }
    files.push({ address, data });
  }
  const target = partitions(files[1].data, capacity);
  const app = target.find(appPartition),
    ota = target.find((p) => p.type === 1 && p.subtype === 0 && p.start === 0xe000);
  if (
    !app ||
    !ota ||
    (profile === 'c6' && (!photoStore(target[target.length - 1]) ||
     target.slice(0, -1).some((p) => p.start + p.size > 0x400000))) ||
    !target.some((p) => p.type === 1 && p.subtype === 2) ||
    !target.some((p) => p.type === 1 && [0x82, 0x83].includes(p.subtype))
  ) {
    throw new Error('Disposition NVS, application ou système de fichiers incompatible.');
  }
  const limits = [tableAddress - board.boot, sector, Math.min(0x2000, ota.size), app.size];
  for (const [i, file] of files.entries()) {
    const length = Math.ceil(file.data.length / sector) * sector;
    if (length > limits[i] || target.filter(protectedData).some((p) => overlaps(file.address, length, p))) {
      throw new Error('Le segment recouvrirait une partition réservée.');
    }
  }
  for (const file of [files[0], files[3]]) {
    const image = file.data;
    if (image.length < 24 || image[0] !== 0xe9 || image[12] !== board.id || image[13] !== 0) {
      throw new Error('Image de démarrage ou application incompatible avec ' + board.chip + '.');
    }
  }
  if (files[0].data[3] >> 4 !== board.sizeCode)
    throw new Error('Le chargeur fourni doit être compilé pour ' + board.mb + ' Mo.');
  return { files, target, profile };
}

function overlaps(start, size, p) {
  return start < p.start + p.size && p.start < start + size;
}

// Espressif esptool v5.2 prepares these volatile C6 watchdogs when the ROM console is
// USB Serial/JTAG. Otherwise a watchdog left running by the ROM can reset the flasher.
async function prepareNativeUsb(loader) {
  const romConsole = 0x4087f580;
  if (
    loader.syncStubDetected ||
    !loader.isUsbJtagSerialPort() ||
    ((await loader.readReg(romConsole)) & 0xff) !== 3
  )
    return;
  const rtcConfig = 0x600b1c00,
    rtcProtect = rtcConfig + 0x18;
  const swdConfig = rtcConfig + 0x1c,
    swdProtect = rtcConfig + 0x20;
  const key = 0x50d83aa1;
  await loader.writeReg(rtcProtect, key);
  try {
    await loader.writeReg(rtcConfig, 0);
  } finally {
    await loader.writeReg(rtcProtect, 0);
  }
  await loader.writeReg(swdProtect, key);
  try {
    await loader.writeReg(swdConfig, (await loader.readReg(swdConfig)) | (1 << 18));
  } finally {
    await loader.writeReg(swdProtect, 0);
  }
}

export async function identify(port, firmware) {
  const board = profiles[firmware.profile];
  const classic = firmware.profile === 'wroom32';
  const transport = new Transport(port);
  const terminal = { clean() {}, write() {}, writeLine() {} };
  const loader = new ESPLoader({ transport, baudrate: 115200, romBaudrate: 115200, terminal });
  let detected = false;
  async function close() {
    let rebooted = false;
    try {
      if (detected) {
        // Release BOOT and pulse reset; native Serial/JTAG can briefly disappear here.
        await loader.after('custom_reset', false, 'D0|R1|W120|R0');
        rebooted = true;
      }
    } finally {
      if (port.readable || port.writable) await transport.disconnect();
    }
    return rebooted;
  }
  try {
    await loader.detectChip(classic ? 'default_reset' : 'usb_reset', 3);
    if (loader.chip?.CHIP_NAME !== board.chip)
      throw new Error('La puce sélectionnée n’est pas un ' + board.chip + '.');
    detected = true;
    let cryptCount, secureBoot;
    if (classic) {
      // The original ESP32 ROM uses block 0 eFuses for these read-only status checks.
      cryptCount = ((await loader.chip.readEfuse(loader, 0)) >>> 20) & 0x7f;
      secureBoot = ((await loader.chip.readEfuse(loader, 6)) & 0x30) !== 0;
    } else {
      const security = await loader.getSecurityInfo();
      cryptCount = security.flashCryptCnt;
      secureBoot = security.parsedFlags.SECURE_BOOT_EN || security.parsedFlags.SECURE_DOWNLOAD_ENABLE;
    }
    if (secureBoot || cryptCount.toString(2).replaceAll('0', '').length % 2 === 1) {
      throw new Error(
        'La carte utilise un démarrage ou une flash sécurisés. Ce firmware standard est incompatible.'
      );
    }
    if (!classic) await prepareNativeUsb(loader);
    await loader.runStub();
    if (!loader.IS_STUB) throw new Error('Le programme de flash en mémoire vive ne répond pas.');
    if ((await loader.detectFlashSize()) !== board.mb + 'MB')
      throw new Error('La flash détectée doit être de ' + board.mb + ' Mo pour cette carte.');
    const current = await loader.readFlash(tableAddress, sector);
    const checksum = await transport.read(8000);
    if (current.length !== sector || checksum.length !== 16 || hex(checksum) !== md5Hex(current)) {
      throw new Error('Lecture de la table de partitions non confirmée.');
    }
    const hasTable = !current.every((byte) => byte === 0xff);
    const installed = hasTable ? JSON.stringify(partitions(current, board.mb * 1024 * 1024)) : '';
    const addsPhotoStore = !classic && installed === JSON.stringify(firmware.target.slice(0, -1));
    const migration = hasTable && installed !== JSON.stringify(firmware.target) && !addsPhotoStore;
    const willErase = classic && migration;
    return {
      close,
      migration,
      willErase,
      addsPhotoStore,
      write(progress) {
        return loader.writeFlash({
          fileArray: firmware.files,
          flashSize: 'keep',
          flashMode: 'keep',
          flashFreq: 'keep',
          eraseAll: willErase,
          compress: true,
          calculateMD5Hash: md5Hex,
          reportProgress: (file, sent, total) => progress(file, sent, total)
        });
      }
    };
  } catch (error) {
    await close().catch(() => {});
    throw error;
  }
}
