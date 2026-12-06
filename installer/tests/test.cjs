'use strict';
const { chromium } = require('playwright-core');
const fs = require('node:fs/promises'),
  http = require('node:http'),
  path = require('node:path');
const assert = require('node:assert/strict');
const root = path.resolve(__dirname, '..');
const mime = {
  '.html': 'text/html; charset=utf-8',
  '.js': 'text/javascript',
  '.css': 'text/css',
  '.woff2': 'font/woff2',
  '.webp': 'image/webp',
  '.svg': 'image/svg+xml',
  '.json': 'application/json',
  '.bin': 'application/octet-stream'
};
const server = http.createServer(async (req, res) => {
  try {
    const name = decodeURIComponent(new URL(req.url, 'http://localhost').pathname);
    const file = path.resolve(root, '.' + (name === '/' ? '/index.html' : name));
    if (!file.startsWith(root + path.sep)) return res.writeHead(404).end();
    const data = await fs.readFile(file);
    res.writeHead(200, { 'Content-Type': mime[path.extname(file)] || 'text/plain' }).end(data);
  } catch {
    res.writeHead(404).end();
  }
});
const click = (p, id) => p.locator('#' + id).click();
const waitText = (p, id, text) =>
  p
    .locator('#' + id)
    .filter({ hasText: text })
    .waitFor();
async function main() {
  await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));
  const url = 'http://127.0.0.1:' + server.address().port + '/';
  let browser;
  try {
    browser = await chromium.launch({ channel: process.env.CHROME_CHANNEL || 'chrome', headless: true });
    await require('./wroom.cjs')(browser, url, process.argv.includes('--wroom-engine'));
    if (process.argv.includes('--wroom-only') || process.argv.includes('--wroom-engine')) return;
    await require('./locales.cjs')(browser,url);
    for (const [width, height] of [
      [1280, 850],
      [390, 844],
      [320, 640]
    ]) {
      const p = await browser.newPage({ locale:'fr-FR', viewport: { width, height } });
      const errors = [],
        remote = [];
      p.on('pageerror', (err) => errors.push(err.message));
      p.on('request', (req) => {
        if (/^https?:/.test(req.url()) && new URL(req.url()).origin !== new URL(url).origin)
          remote.push(req.url());
      });
      await p.goto(url);
      await p.evaluate(async () => {
        await document.fonts.ready;
        await Promise.all([...document.images].filter(img=>img.currentSrc && !img.closest("[hidden]")).map((img) => img.decode()));
      });
      assert(
        await p.evaluate(() =>
          [...document.fonts].some((f) => f.status === 'loaded' && f.family.includes('Instrument Sans'))
        )
      );
      const buttons = p.locator('#flash-panel li:visible').filter({ hasText: 'mode flash' });
      assert(await buttons.isVisible());
      assert.match(await buttons.innerText(), /BOOT.*RST.*relâchez ensuite BOOT/is);
      const guide = p.locator('#flash-panel figure:visible');
      const printer = p.locator('.hardware .printer');
      assert(await printer.getByRole('img', {name: /UPrint U8/}).isVisible());
      assert.match(await printer.innerText(), /A4 blanche.*36368.*3584770741655/s);
      assert.equal(await printer.locator('small b').count(), 2);
      assert.match(await guide.getByRole('img').getAttribute('alt'), /MuseLab.*BOOT.*gauche.*RST.*droite/i);
      assert.match(await guide.innerText(), /Elecrow.*REST.*gauche.*BOOT.*droite/is);
      if (width === 1280) {
        const offsets = await p.evaluate(async () =>
          (await (await import('./flash.js')).loadFirmware()).files.map((x) => x.address)
        );
        assert.deepEqual(offsets, [0, 0x8000, 0xe000, 0x10000]);
      }
      if (width === 1280 && process.env.SAVE_SCREENSHOT)
        await p.screenshot({ path: path.resolve(root, '../docs/interface.png'), fullPage: true });
      if (process.env.REVIEW_DIR)
        await p.screenshot({
          path: path.join(process.env.REVIEW_DIR, 'installer-' + width + '.png'),
          fullPage: true
        });
      for (const id of ['wifi-tab', 'flash-tab']) {
        await click(p, id);
        assert(await p.evaluate(() => document.documentElement.scrollWidth === innerWidth));
      }
      assert(await p.locator('#branchement').isVisible());
      const wiringImage = p.locator('#branchement').getByRole('img', { name: /Alimentation USB 5 V.*CH343.*pointillé.*Bluetooth BLE.*propre chargeur/ });
      assert(await wiringImage.isVisible());
      const compact = width <= 700;
      assert.equal(await wiringImage.evaluate(img => new URL(img.currentSrc).hash), compact ? '#mobile' : '');
      const wiringBox = await wiringImage.boundingBox();
      assert(Math.abs(wiringBox.width / wiringBox.height - (compact ? 320 / 327 : 880 / 290)) < 0.02);
      assert.match(await p.locator('.wiring-steps:visible').innerText(), /CH343[\s\S]+propre chargeur USB[\s\S]+Bluetooth BLE/);
      assert.match(await p.locator('.wiring-steps:visible').innerText(), /Choisir la U8/);
      const pdf = p.locator('details').filter({ has: p.getByText('Comment imprimer un PDF ?', {exact:true}) });
      await pdf.locator('summary').click();
      assert.match(await pdf.innerText(), /Imprimer.*UPrint U8.*A4.*URF ou PWG Raster.*anciens PDF.*dépôt direct au format PDF est refusé/);
      assert.deepEqual(errors, []);
      assert.deepEqual(remote, []);
      await p.close();
    }
    console.log('OK · rendu 1280, 390 et 320 px ; assets locaux et quatre segments livrés');
    const p = await browser.newPage({locale:'fr-FR'});
    await p.addInitScript({ path: path.join(__dirname, 'browser-serial.js') });
    const mock = await fs.readFile(path.join(__dirname, 'mock-loader.js'), 'utf8');
    await p.route('**/assets/esp-tools.js', (route) =>
      route.fulfill({ contentType: 'text/javascript', body: mock })
    );
    await p.goto(url);
    const set = (values) => p.evaluate((values) => Object.assign(window.probe, values), values);
    const trace = (key) => p.evaluate((key) => window.probe[key], key);
    await set({ kind: 'cancel' });
    await click(p, 'pick-flash');
    await waitText(p, 'flash-status', 'Aucun port');
    await set({ chip: 'ESP32-S3', kind: 'ok' });
    await click(p, 'pick-flash');
    await waitText(p, 'flash-status', 'n’est pas un ESP32-C6');
    await set({ chip: 'ESP32-C6', capacity: '4MB' });
    await click(p, 'pick-flash');
    await waitText(p, 'flash-status', 'doit être de 16 Mo');
    await set({ capacity: '16MB', kind: 'broken', registers: [] });
    await click(p, 'pick-flash');
    await waitText(p, 'flash-status', 'illisible');
    assert.deepEqual(await trace('registers'), [
      [0x600b1c18, 0x50d83aa1],
      [0x600b1c00, 0],
      [0x600b1c18, 0],
      [0x600b1c20, 0x50d83aa1],
      [0x600b1c1c, 0x40007],
      [0x600b1c20, 0]
    ]);
    for (const kind of ['stub', 'uart']) {
      await set({ kind, registers: [] });
      await click(p, 'pick-flash');
      await waitText(p, 'flash-status', 'ESP32-C6 identifié');
      await click(p, 'release');
      await waitText(p, 'flash-status', 'Port libéré');
      assert.deepEqual(await trace('registers'), []);
    }
    assert.deepEqual(await trace('writes'), []);
    const manifest = JSON.parse(await fs.readFile(path.join(root, 'firmware/manifest.json')));
    const badRoute = '**/' + manifest.parts[0].path;
    await p.route(badRoute, (route) => route.fulfill({ body: Buffer.from('corruption') }));
    await click(p, 'pick-flash');
    await waitText(p, 'flash-status', 'SHA-256 incorrecte');
    await p.unroute(badRoute);
    for (const [kind, migration] of [
      ['same', false],
      ['previous-n16', false],
      ['app-layout', true]
    ]) {
      await set({ kind });
      await click(p, 'pick-flash');
      await click(p, 'install');
      assert.equal(await p.locator('#confirm-write').isDisabled(), migration);
      assert.equal(await p.locator('#migration').isVisible(), migration);
      if (kind === 'previous-n16') await waitText(p, 'data-message', 'ajoute 12 Mio');
      await click(p, 'cancel');
      await click(p, 'release');
      await waitText(p, 'flash-status', 'Port libéré');
    }
    await set({ kind: 'layout' });
    await click(p, 'pick-flash');
    await click(p, 'install');
    assert(await p.locator('#confirm-write').isDisabled());
    await click(p, 'cancel');
    assert.deepEqual(await trace('writes'), []);
    await click(p, 'install');
    await p.locator('#agree').check();
    await click(p, 'confirm-write');
    await waitText(p, 'flash-status', 'Installation vérifiée');
    assert.match(await p.locator('#flash-status').innerText(), /débranchez puis rebranchez.*sans appuyer sur BOOT/i);
    await click(p, 'next');
    assert(await p.locator('#wifi-panel').isVisible());
    assert(await p.locator('#wifi-panel strong').filter({ hasText: 'débranchez puis rebranchez' }).isVisible());
    assert(await p.locator('#pick-wifi').isEnabled());
    assert(await p.locator('#save').isDisabled());
    await click(p, 'flash-tab');
    assert.deepEqual(await trace('writes'), [
      {
        addresses: [0, 0x8000, 0xe000, 0x10000],
        typed: true,
        eraseAll: false,
        flashSize: 'keep',
        verify: true
      }
    ]);
    assert.deepEqual(await trace('filters'), [{ usbVendorId: 0x303a, usbProductId: 0x1001 }]);
    await set({ kind: 'failure' });
    await click(p, 'pick-flash');
    await click(p, 'install');
    await click(p, 'confirm-write');
    await waitText(p, 'flash-status', 'Échec de la vérification');
    assert(await p.locator('#next').isHidden());
    await click(p, 'wifi-tab');
    await set({ kind: 'other' });
    await click(p, 'pick-wifi');
    await waitText(p, 'wifi-status', 'Réponse non reconnue');
    assert.deepEqual(
      (await trace('commands')).map((c) => c.op),
      ['status']
    );
    await set({ kind: 'ok' });
    await click(p, 'pick-wifi');
    await waitText(p, 'wifi-status', 'Firmware UPrint identifié');
    const ssid = 'Réseau test',
      password = 'Exemple-123';
    await p.locator('#ssid').fill(ssid);
    for (const [kind, text] of [
      ['other', 'Réponse non reconnue'],
      ['reject', 'a refusé'],
      ['badip', 'IPv4 valide'],
      ['ok', 'Connexion confirmée']
    ]) {
      await set({ kind });
      await p.locator('#password').fill(password);
      await click(p, 'save');
      await waitText(p, 'wifi-status', text);
      assert.equal(await p.locator('#password').inputValue(), '');
      assert(!(await p.locator('body').innerText()).includes(password));
      if (kind !== 'ok') assert(await p.locator('#open').isHidden());
    }
    const commands = await trace('commands');
    assert.equal(commands.filter((c) => c.op === 'wifi').length, 3);
    for (const [i, c] of commands.entries()) {
      if (c.op === 'wifi') {
        assert.equal(commands[i - 1].op, 'status');
        assert.equal(c.ssid, ssid);
        assert.equal(c.password, password);
      }
      assert.match(c.id, /^[a-f0-9]{16}$/);
    }
    assert.equal(new Set(commands.map((c) => c.id)).size, commands.length);
    assert.equal(await p.locator('#open').getAttribute('href'), 'http://192.168.10.8/');
    const saved = { connected: true, ssid, ip: '192.168.10.16' };
    await set({ commands: [], saved });
    await click(p, 'pick-wifi');
    await p.getByText('sans ressaisir', { exact: false }).waitFor({ timeout: 5000 });
    assert.equal(await p.locator('#open').getAttribute('href'), 'http://192.168.10.16/');
    assert(await p.locator('#password').isHidden());
    await click(p, 'read-wifi');
    assert.deepEqual((await trace('commands')).map(c => c.op), ['status', 'status']);
    await p.locator('#network-settings summary').click();
    assert.equal(await p.locator('#ssid').inputValue(), ssid);
    for (const [refusal, expected] of [
      [{ error: 'Configuration Wi-Fi déjà en cours.' }, 'déjà en cours'],
      [{ error: 'Stockage des réglages Wi-Fi indisponible.' }, 'stockage'],
      [{ error: 'Impossible de mémoriser le réseau Wi-Fi.' }, 'enregistrement'],
      [{ error: 'Impossible de lancer la connexion Wi-Fi.' }, 'démarrer'],
      [{ error: 'Connexion Wi-Fi impossible. Vérifiez le réseau 2,4 GHz et le mot de passe.' }, 'DHCP'],
      [{ code: 'wifi_auth_failed', error: password }, 'authentification'],
      [{ code: 'wifi_not_found', error: password }, 'détecté'],
      [{ code: 'wifi_dhcp_timeout', error: password }, 'adresse IP'],
      [{ code: 'wifi_assoc_timeout', error: password }, 'association'],
      [{ code: 'wifi_start_failed', error: password }, 'démarrer'],
      [{ code: 'save_failed', error: password }, 'enregistrement'],
      [{ code: 'storage_unavailable', error: password }, 'stockage'],
      [{ code: 'invalid_password', error: password }, 'format de la clé'],
      [{ code: 'invalid_ssid', error: password }, 'nom de 1 à 32 octets'],
      [{ code: 'invalid_request', error: password }, 'lire la commande'],
      [{ code: 'unsupported_operation', error: password }, 'cette commande'],
      [{ code: 'unknown', error: 'Impossible de mémoriser le réseau Wi-Fi.' }, 'enregistrement'],
      [{ code: 'wifi_not_found', error: 'Configuration Wi-Fi déjà en cours.' }, 'détecté'],
      [{ code: '__proto__', error: ssid + password }, 'motif reconnu']
    ]) {
      await set({ kind: 'reject', refusal, commands: [], restored: saved });
      await p.locator('#password').fill(password + '-nouvelle');
      await click(p, 'save');
      await waitText(p, 'wifi-status', expected);
      assert(await p.locator('#wifi-status.error').isVisible());
      assert.equal(await p.locator('#open').getAttribute('href'), 'http://192.168.10.16/');
      assert.equal(await p.locator('#password').inputValue(), '');
      const visible = await p.locator('body').innerText();
      assert(!visible.includes(ssid) && !visible.includes(password));
      const tx = await trace('commands');
      assert.deepEqual(tx.map(c => c.op), ['status', 'wifi', 'status']);
      assert.equal(tx[1].ssid, ssid);
      assert.equal(tx[1].password, password + '-nouvelle');
    }
    // The existing profile can still be joining at the time of the readback.
    await set({ commands: [], restored: { connected: false }, refusal: { code: 'busy' } });
    await p.locator('#password').fill(password);
    await click(p, 'save');
    await waitText(p, 'wifi-status', 'Relire l’état');
    assert(await p.locator('#open').isHidden());
    assert.equal((await trace('commands')).filter(c => c.op === 'wifi').length, 1);
    await set({ saved, commands: [] });
    await click(p, 'read-wifi');
    await p.locator('#open:not([hidden])').waitFor();
    assert.deepEqual((await trace('commands')).map(c => c.op), ['status']);
    await p.locator('#network-settings summary').click();
    await p.locator('#ssid').fill('Réseau ouvert de test');
    await set({ commands: [], kind: 'ok' });
    await click(p, 'save');
    await waitText(p, 'wifi-status', 'Connexion confirmée');
    const openNetwork = await trace('commands');
    assert.deepEqual(openNetwork.map(c => c.op), ['status', 'wifi']);
    assert.equal(openNetwork[1].password, '');
    const wiring = p.locator('#wifi-panel a[href="#branchement"]');
    assert(await wiring.isVisible());
    await wiring.click();
    assert.equal(new URL(p.url()).hash, '#branchement');
    assert(await p.locator('#branchement h2').isVisible());
    assert(await p.evaluate(() => localStorage.length === 0 && sessionStorage.length === 0));
    await p.close();
    console.log(
      'OK · port simulé : identification, intégrité, migration, annulation, écriture, échec et Wi-Fi'
    );
    console.log('OK · Wi-Fi : refus anciens et codes actuels, suivi déjà en ligne, relecture seule, clé modifiée, réseau ouvert et confidentialité');
  } finally {
    if (browser) await browser.close();
    await new Promise((resolve) => server.close(resolve));
  }
}
main().catch((error) => {
  console.error(error);
  process.exitCode = 1;
});
