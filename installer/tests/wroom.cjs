'use strict';
const assert = require('node:assert/strict');
const fs = require('node:fs/promises');
const path = require('node:path');
const {createHash} = require('node:crypto');
const offsets = [0x1000, 0x8000, 0xe000, 0x10000];

module.exports = async function wroomTest(browser, url, engineOnly = false) {
  const page = await browser.newPage({locale: 'fr-FR'});
  try {
    await page.addInitScript({path: path.join(__dirname, 'browser-serial.js')});
    const mock = await fs.readFile(path.join(__dirname, 'mock-loader.js'), 'utf8');
    await page.route('**/assets/esp-tools.js', route => route.fulfill({ contentType:'text/javascript',body:mock }));
    await page.goto(url);
    const set = values => page.evaluate(values => Object.assign(window.probe, values), values);
    const probe = () => page.evaluate(() => window.probe);
    await page.evaluate(async () => {
      const {loadFirmware, identify} = await import('./flash.js');
      window.wroomFirmware = await loadFirmware('wroom32');
      window.identifyWroom = async () => {
        const port = await navigator.serial.requestPort({filters:[]});
        const board = await identify(port, window.wroomFirmware);
        const result = {migration:board.migration, willErase:board.willErase, adds:board.addsPhotoStore};
        await board.close();
        return result;
      };
    });
    const actualOffsets = await page.evaluate(() => window.wroomFirmware.files.map(f => f.address));
    assert.deepEqual(actualOffsets, offsets);
    // Rewrite the test manifest SHA to exercise image validation independently of integrity validation.
    const directory = path.resolve(__dirname, '../firmware/wroom32');
    const manifest = JSON.parse(await fs.readFile(path.join(directory, 'manifest.json')));
    for (const [partIndex, byte, replacement, match] of [
      [0, 3, 0x40, /4 Mo/], [3, 12, 13, /incompatible avec ESP32/]
    ]) {
      const copy = structuredClone(manifest);
      const part = copy.parts[partIndex];
      const body = await fs.readFile(path.join(directory, path.basename(part.path)));
      body[byte] = replacement;
      part.sha256 = createHash('sha256').update(body).digest('hex');
      const manifestRoute = '**/firmware/wroom32/manifest.json', partRoute = '**/' + part.path;
      await page.route(manifestRoute, route => route.fulfill({json:copy}));
      await page.route(partRoute, route => route.fulfill({body}));
      await assert.rejects(() => page.evaluate(async () => (await import('./flash.js')).loadFirmware('wroom32')), match);
      await page.unroute(partRoute);
      await page.unroute(manifestRoute);
    }

    await set({chip:'ESP32',capacity:'4MB',kind:'same',registers:[],efuseReads:[]});
    for (const [changes, refusal] of [
      [{chip:'ESP32-C6'}, /pas un ESP32/],
      [{capacity:'8MB'}, /4 Mo/],
      [{cryptCount:0x07}, /sécurisés/], // Odd popcount enables flash encryption.
      [{secureBoot:0x10}, /sécurisés/], [{secureBoot:0x20}, /sécurisés/],
      [{kind:'broken'}, /illisible/]
    ]) {
      await set({chip:'ESP32',capacity:'4MB',kind:'same',cryptCount:0,secureBoot:0,
                 efuseReads:[],stubRuns:0,reads:[],...changes});
      await assert.rejects(() => page.evaluate(() => window.identifyWroom()), refusal);
      const p = await probe();
      assert.deepEqual(p.writes, []);
      assert.deepEqual(p.efuseReads, changes.chip ? [] : [0, 6]);
      if (changes.cryptCount || changes.secureBoot) {
        assert.equal(p.stubRuns,0);
        assert.deepEqual(p.reads, []);
      }
    }
    for (const [kind, erase] of [['original-wroom',true],['same',false],['blank',false]]) {
      await set({chip:'ESP32',capacity:'4MB',kind,cryptCount:3,secureBoot:0,reads:[]});
      const result = await page.evaluate(() => window.identifyWroom());
      assert.deepEqual(result, {migration:erase,willErase:erase,adds:false});
      const p = await probe();
      assert.deepEqual(p.reads, [[0x8000,4096]]);
      assert.equal(p.resetMode, 'default_reset');
      assert.deepEqual(p.resetArgs, ['custom_reset',false,'D0|R1|W120|R0']);
      assert.deepEqual(p.registers, []); // No C6 USB-JTAG watchdog access on UART.
      assert.deepEqual(p.writes, []);
    }
    console.log('OK · WROOM : segments réels, puce et capacité, eFuses, reset UART, ancienne table et table cible');
    if (engineOnly) return;

    await page.locator('#board-profile').selectOption('wroom32');
    const click = id => page.locator('#' + id).click();
    for (const [kind, erase] of [['original-wroom',true],['same',false]]) {
      await set({kind, writes:[],cryptCount:0});
      await click('pick-flash');
      await click('install');
      assert.equal(await page.locator('#confirm-write').isDisabled(),erase);
      assert.equal(await page.locator('#migration').isVisible(),erase);
      if (erase) {
        assert.match(await page.locator('#data-message').innerText(),/effacera|effacement|effacer/i);
        await click('cancel');
        assert.deepEqual((await probe()).writes, []);
        await click('install');
        assert(await page.locator('#confirm-write').isDisabled());
        await page.locator('#agree').check();
      }
      await click('confirm-write');
      await page.locator('#flash-status').filter({hasText:'Installation vérifiée'}).waitFor();
      const p = await probe();
      assert.deepEqual(p.writes,[{addresses:offsets,typed:true,eraseAll:erase,flashSize:'keep',verify:true}]);
    }
    console.log('OK · WROOM : annulation sans écriture, migration avec consentement, mise à jour sans effacement');
  } finally {
    await page.close();
  }
};
