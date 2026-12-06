'use strict';
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { chromium, webkit, devices } = require('playwright-core');
const { exercisePhoto } = require('./photo.cjs');

const origin = 'http://passerelle.test';
const web = path.resolve(__dirname, '../../web');
const assets = new Map([
    ['/assets/language.js',['../installer/assets/language.js','text/javascript']],
    ...['en','es','de','it','nl'].map(lang=>['/locales/'+lang+'.json',['../installer/locales/'+lang+'.json','application/json']]),
  ['/', ['index.html', 'text/html; charset=utf-8']],
  ['/assets/instrument-sans.woff2', ['assets/instrument-sans.woff2', 'font/woff2']],
  ['/assets/uprint-u8.webp', ['assets/uprint-u8.webp', 'image/webp']]
]);
const payload = Buffer.from([0x00, 0x55, 0xaa, 0xff]);
const filename = 'essai accentué.raw';

function nativeTestPage() {
  const stride = 202, rows = Buffer.alloc(stride * 2328);
  for (let y = 360; y < 800; y++) {
    const start = y * stride;
    if (y < 380 || y >= 780) rows.fill(0xff, start + 35, start + 90);
    else { rows[start + 35] = rows[start + 89] = 0xff; }
    rows.fill(0xff, start + 122, start + 161);
  }
  rows.fill(0xff, 1128 * stride + 30, 1128 * stride + 168);
  return Buffer.concat([Buffer.from('P4\n1616 2328\n'), rows]);
}

// All traffic terminates inside Playwright. Mutations are recorded before the UI is asserted.
async function fixture(page) {
  const state = {
    mode: 'hardware', network: { ssid: 'Maison', ip: '192.0.2.10' },
    ipp: { uri: 'ipp://192.0.2.10:631/ipp/print', advertised: true, accepting: true },
    printer: { connected: false, ready: false, detail: 'Recherche de la U8 en Bluetooth.', selected: '', candidates: [], bytesSent: 0, bytesTotal: 0 },
    jobs: [], logs: ['Démarrage du serveur.'], storageReady: true, maxBytes: 1048576, maxIppBytes: 1048576
  };
  const api = { state, writes: [], previews: [], unexpected: [], online: true, uploads: [],
    inventory:{devices:[],total:0,ageMs:null,pending:false,scanning:false,status:'idle',limit:32,truncated:false},
    deviceReads:0,wifiRequests:[] };
  const loading = new Promise(resolve => { api.releaseState = resolve; });
  await page.route('**/*', async route => {
    const request = route.request();
    const url = new URL(request.url());
    const file = assets.get(url.pathname);
    if (url.origin === origin && file && request.method() === 'GET') {
      return route.fulfill({ contentType: file[1], body: fs.readFileSync(path.join(web, file[0])) });
    }
    if (url.origin === origin && url.pathname === '/api/state' && request.method() === 'GET') {
      await loading;
      if (api.holdNextState) {
        const hold = api.holdNextState;
        api.holdNextState = null;
        const snapshot = structuredClone(state);
        hold.started();
        await hold.release;
        return route.fulfill({ json: snapshot, headers: { 'x-fixture-delayed': 'yes' } });
      }
      if (!api.online) return route.abort('connectionrefused');
      return route.fulfill({ json: state });
    }
    const action = request.method() + ' ' + url.pathname;
    if (url.origin === origin && action === 'GET /api/ble/devices') {
      api.deviceReads++;
      return route.fulfill({ json:api.inventory });
    }
    if (url.origin === origin && action === 'GET /api/jobs/84/preview') {
      const pageNo = Number(url.searchParams.get('page'));
      api.previews.push(pageNo);
      if (state.printer.activeJob || api.previewError)
        return route.fulfill({ status:409, json:{error:'Aperçu indisponible pendant un envoi.'} });
      if (api.corruptPreview)
        return route.fulfill({ contentType:'image/x-portable-bitmap', body:Buffer.from('P4\n4097 8\n') });
      assert([1, 2].includes(pageNo));
      const body = pageNo === 1
        ? Buffer.concat([Buffer.from('P4\n# test de rangées\n9 2\r\n'), Buffer.from([0x20,0x80,0x80,0x00])])
        : nativeTestPage();
      return route.fulfill({ contentType:'image/x-portable-bitmap', headers:{'X-Preview-Pages':'2'}, body });
    }
    api.writes.push(action);
    if (url.origin === origin && action === 'POST /api/ble/scan') {
      if (api.scanBusy) return route.fulfill({status:409,json:{error:'Bluetooth occupé.'}});
      api.inventory.pending = true; api.inventory.status = 'requested';
      return route.fulfill({status:202,json:{ok:true}});
    } else if (url.origin === origin && action === 'POST /api/wifi') {
      assert.equal(url.search,'');
      assert.equal(request.headers()['content-type'],'application/json');
      api.wifiRequests.push(request.postDataJSON());
      if (api.wifiReject) return route.fulfill({status:api.wifiReject,json:{code:'unknown',error:'fixture-value-to-never-display'}});
      if (api.unchanged) return route.fulfill({status:200,json:{ok:true}});
      state.network.changeState = 'pending';
      return route.fulfill({status:202,json:{ok:true}});
    } else if (url.origin === origin && action === 'POST /api/quality') {
      const body = new URLSearchParams(request.postData());
      assert.equal(body.size,1);
      if (api.qualityReject) return route.fulfill({status:507,json:{error:'Enregistrement impossible.'}});
      if (body.has('forcePhoto')) {
        assert.equal(typeof state.ipp.forcePhoto, 'boolean');
        assert(['1','0'].includes(body.get('forcePhoto')));
        state.ipp.forcePhoto = body.get('forcePhoto') === '1';
      } else {
        assert(['photo','normal'].includes(body.get('mode')));
        state.ipp.photoDefault = body.get('mode') === 'photo';
      }
      return route.fulfill({json:{}});
    } else if (url.origin === origin && action === 'POST /api/queue/pause') {
      state.queue.manualPause = state.queue.paused = true;
    } else if (url.origin === origin && action === 'POST /api/queue/resume') {
      assert(state.queue.manualPause && !state.queue.blockedByJob && !state.queue.stopRequested);
      state.queue.manualPause = state.queue.paused = false;
    } else if (url.origin === origin && action === 'POST /api/jobs/84/stop') {
      assert.equal(state.printer.activeJob, 84);
      assert(!state.queue.stopRequested);
      state.queue.stopRequested = state.queue.manualPause = state.queue.paused = true;
    } else if (url.origin === origin && action === 'POST /api/jobs/84/ack') {
      const job = state.jobs.find(job => job.id === 84);
      assert(['unconfirmed','interrupted'].includes(job.status));
      job.status = 'reviewed';
      state.queue.blockedByJob = 0;
      state.queue.paused = state.queue.manualPause = true;
    } else if (url.origin === origin && action === 'POST /api/jobs') {
      const body = await new Response(request.postDataBuffer(), { headers: request.headers() }).formData();
      const file = body.get('file');
      api.uploads.push({ name: url.searchParams.get('name'), file: file.name, bytes: Buffer.from(await file.arrayBuffer()) });
      if (api.uploadError) return route.fulfill({ status: 507, json: { error: 'Espace insuffisant.' } });
      state.jobs.push({ id: 21, size: file.size, name: file.name, status: 'queued' });
    } else if (url.origin === origin && ['DELETE /api/jobs/21','DELETE /api/jobs/55'].includes(action)) {
      state.jobs = state.jobs.filter(job => String(job.id) !== url.pathname.split('/').pop());
    } else if (url.origin === origin && ['POST /api/jobs/42/retry','POST /api/jobs/56/retry','POST /api/jobs/84/retry'].includes(action)) {
      state.jobs.find(job => String(job.id) === url.pathname.split('/')[3]).status = 'queued';
      if (state.queue) {
        if (state.queue.blockedByJob) state.queue.manualPause = true;
        state.queue.blockedByJob = 0;
        state.queue.paused = state.queue.manualPause;
      }
    } else if (url.origin === origin && action === 'POST /api/printer') {
      assert.deepEqual([...url.searchParams], [['name','U8_3b2E_LE']]);
      state.printer.selected = url.searchParams.get('name');
    } else {
      api.unexpected.push(request.method() + ' ' + url.href);
      return route.fulfill({ status: 404, json: { error: 'Route inconnue.' } });
    }
    return route.fulfill({ json: { ok: true } });
  });
  return api;
}

async function checkLayout(page) {
  await page.evaluate(async () => {
    await document.fonts.ready;
    await document.querySelector('.identity img').decode();
  });
  assert(await page.evaluate(() => Array.from(document.fonts).some(font => font.status === 'loaded')));
  assert(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth), 'Débordement horizontal');
  for (const control of await page.locator('input:visible, button:visible').all()) {
    const box = await control.boundingBox();
    assert(box && box.x >= 0 && box.x + box.width <= page.viewportSize().width, 'Commande hors du viewport');
  }
}

async function exercise(browser, options) {
  const page = await browser.newPage({...options,locale:"fr-FR"});
  try {
    page.setDefaultTimeout(5000);
    const errors = [];
    page.on('pageerror', e => errors.push(e.message));
    const api = await fixture(page);
    const { state } = api;
    await page.clock.install({ time: new Date('2026-01-01T10:00:00Z') });
    await page.clock.pauseAt(new Date('2026-01-01T10:01:00Z'));
    const poll = () => page.clock.runFor(2100);
    const shown = (selector, text) => page.locator(selector).getByText(text, { exact: true }).waitFor();
    const submit = page.getByRole('button', { name: 'Mettre en file' });
    const select = (name, buffer = payload) => page.getByLabel('Fichier de commandes U8').setInputFiles({
      name, mimeType: 'application/octet-stream', buffer
    });

    await page.goto(origin);
    await shown('header', 'Connexion…');
    assert(await submit.isDisabled());
    await page.getByText('Lecture de l’état de la carte…').waitFor();
    api.releaseState();
    await shown('header', 'Serveur en ligne');
    await shown('.stats', 'Maison');
    await shown('.stats', '192.0.2.10');
    await shown('.stats', 'Indisponible');
    await shown('.identity', '36368');
    assert.match(await page.locator('.identity').innerText(), /3584770741655/);
    assert.equal(await page.title(), 'UPrint U8 · Suivi des impressions Wi-Fi sur ESP32');
    await shown('.brand', 'Passerelle Wi-Fi');
    await page.getByText('Les fichiers déposés ici sont conservés sur la carte.').waitFor();
    await shown('.ipp', 'ipp://192.0.2.10:631/ipp/print');
    await shown('.ipp', 'La carte annonce le service IPP sur le réseau Wi-Fi.');
    assert.match(await page.locator('#reception').innerText(), /URF ou PWG Raster.*Imprimer dans votre application.*anciens PDF déjà stockés.*1024 Kio/);
    assert.match(await page.locator('#limits').innerText(), /1024 Kio/);
    state.ipp.advertised = false;
    await poll();
    await shown('.ipp', 'La carte n’annonce pas de service de découverte IPP.');
    await page.getByText('La file est vide.').waitFor();

    for (const [name, bytes, error] of [
      ['page.pdf', payload, 'Choisissez un fichier .raw, .bin ou .prn.'],
      ['vide.bin', Buffer.alloc(0), 'La taille du fichier est hors limite.'],
      ['gros.prn', Buffer.alloc(state.maxBytes + 1), 'La taille du fichier est hors limite.'],
      ['é'.repeat(47) + '.raw', payload, 'Le nom du fichier dépasse 96 octets.']
    ]) {
      await select(name, bytes);
      await page.getByText(error, { exact: true }).waitFor();
      assert(await submit.isDisabled());
    }
    state.storageReady = false;
    await poll();
    await page.getByText('Stockage indisponible sur la carte.').waitFor();
    await select(filename);
    assert(await submit.isDisabled());
    state.storageReady = true;
    state.logs.push('Stockage disponible.');
    await poll();
    await shown('#logs', 'Stockage disponible.');
    assert.equal(await page.locator('#logs li').first().textContent(), 'Stockage disponible.');
    const exportLog = page.getByRole('link', { name: 'Télécharger le journal' });
    assert.equal(await exportLog.getAttribute('href'), '/api/debug/log');
    assert.equal(await exportLog.getAttribute('download'), 'uprint-u8-diagnostic.txt');
    assert(await submit.isEnabled());

    api.uploadError = true;
    await submit.click();
    await page.getByText('Espace insuffisant.').waitFor();
    assert.equal(await page.locator('#file').evaluate(el => el.files.length), 1);
    // The next poll starts before the upload but its reply arrives after the committed job.
    let releasePoll;
    const pollStarted = new Promise(started => {
      api.holdNextState = { started, release: new Promise(resolve => { releasePoll = resolve; }) };
    });
    await poll();
    await pollStarted;
    api.uploadError = false;
    await submit.click();
    await shown('#jobs', filename);
    await shown('#jobs', '4 octets · En attente');
    const latePoll = page.waitForResponse(response => response.headers()['x-fixture-delayed'] === 'yes');
    releasePoll();
    await (await latePoll).finished();
    await page.clock.runFor(40);
    assert.equal(await page.locator('#jobs li').count(), 1, 'Une ancienne réponse ne doit pas annuler un dépôt confirmé');
    const uploaded = { name: filename, file: filename, bytes: payload };
    assert.deepEqual(api.uploads, [uploaded, uploaded]);
    assert(await submit.isDisabled());
    await page.getByRole('button', { name: 'Supprimer' }).click();
    await page.getByText('La file est vide.').waitFor();
    assert.deepEqual(api.writes, ['POST /api/jobs', 'POST /api/jobs', 'DELETE /api/jobs/21']);

    state.printer.connected = true;
    state.printer.detail = 'Imprimante Bluetooth détectée.';
    await poll();
    await shown('.stats', 'Détectée');
    state.printer.ready = true;
    state.printer.detail = 'Envoi sur la liaison BLE.';
    state.printer.bytesSent = 10;
    state.printer.bytesTotal = 23;
    state.jobs = [{ id: 42, name: 'a'.repeat(92) + '.prn', size: 23, status: 'sending' }];
    state.network.ssid = 'R'.repeat(32);
    state.logs.push('Envoi du travail sur la liaison BLE.');
    await poll();
    await shown('#jobs', '23 octets · En cours');
    await page.getByText('Envoi Bluetooth · 10 / 23 octets', { exact: true }).waitFor();
    await shown('.stats', 'Prête');
    assert.equal(await page.locator('#jobs button').count(), 0);
    await checkLayout(page);
    if (process.env.BROWSER_SHOTS_DIR) {
      fs.mkdirSync(process.env.BROWSER_SHOTS_DIR, { recursive: true });
      await page.screenshot({ path: path.join(process.env.BROWSER_SHOTS_DIR, `suivi-${options.viewport.width}.png`), fullPage: true });
    }
    state.jobs[0].status = 'interrupted';
    state.logs.push('Liaison interrompue.');
    await poll();
    await shown('#jobs', '23 octets · Interrompu');
    const retry = page.getByRole('button', { name: 'Relancer' });
    await select(filename);
    api.online = false;
    await poll();
    await shown('header', 'Serveur hors ligne');
    await shown('.ipp', 'État du service IPP inconnu.');
    assert.equal(await page.locator('#ipp-uri').innerText(), '—');
    await shown('.stats', 'État inconnu');
    assert(await retry.isDisabled());
    assert(await submit.isDisabled());
    await shown('#jobs', '23 octets · Interrompu');
    await page.getByText(/travaux affichés proviennent du dernier relevé/).waitFor();
    api.online = true;
    await poll();
    await shown('header', 'Serveur en ligne');
    assert(await retry.isEnabled());
    assert.equal(api.writes.length, 3, 'La reconnexion ne doit pas renvoyer le travail');
    page.once('dialog', async dialog => { assert.match(dialog.message(), /papier/); await dialog.dismiss(); });
    await retry.click();
    await shown('#jobs', '23 octets · Interrompu');
    assert.equal(api.writes.length, 3, 'La relance annulée ne doit rien transmettre');
    page.once('dialog', dialog => dialog.accept());
    await retry.click();
    await shown('#jobs', '23 octets · En attente');
    assert.deepEqual(api.writes.slice(3), ['POST /api/jobs/42/retry']);
    state.jobs[0].status = 'transmitted';
    await poll();
    await page.locator('#empty').waitFor();
    assert.equal(await page.locator('#jobs li').count(), 0);
    assert(await page.locator('#progress').isHidden());
    state.ipp.accepting = false; state.ipp.receivingBytes = 0;
    await poll(); await shown('#receiving','Réception du document en cours · 0 octet reçu');
    assert(await page.locator('#empty').isHidden());
    assert(!/indisponible/.test(await page.locator('#reception').innerText()));
    state.ipp.receivingBytes = 2 * 1024**2;
    await poll(); await shown('#receiving','Réception du document en cours · 2 Mio reçus');
    delete state.ipp.receivingBytes;
    state.jobs.unshift({ id: 55, source: 'ipp', name: 'Fiche atelier', format: 'application/pdf', size: 301, status: 'pending-held' });
    state.ipp.accepting = false;
    await poll();
    await shown('#jobs', 'IPP n° 55 · PDF · 301 octets · Retenu sur la carte');
    assert(await page.locator('#receiving').isHidden());
    await shown('.ipp', 'La réception de nouveaux documents IPP est momentanément indisponible.');
    const networkJob = page.locator('#jobs li').last();
    assert.equal(await networkJob.locator('strong').innerText(), 'Fiche atelier');
    assert.equal(await networkJob.getByRole('button', { name: 'Relancer' }).count(), 0);
    await networkJob.getByRole('button', { name: 'Annuler' }).click();
    await networkJob.getByText('Fiche atelier').waitFor({ state: 'hidden' });
    assert.equal(api.writes.at(-1), 'DELETE /api/jobs/55');
    state.jobs.push({ id: 56, source: 'ipp', name: 'Essai A4', format: 'image/urf', size: 1024, status: 'held' });
    state.printer.selected = '';
    state.printer.candidates = ['U8_A019_LE','U8_3b2E_LE'];
    await poll();
    const held = page.locator('#jobs li').filter({ hasText: 'Essai A4' });
    assert(await held.getByRole('button', { name:'Annuler' }).isEnabled());
    page.once('dialog', async dialog => { assert.match(dialog.message(), /Essai A4/); await dialog.accept(); });
    await held.getByRole('button', { name:'Relancer' }).click();
    await shown('#jobs', 'IPP n° 56 · URF · 1024 octets · En attente');
    assert.equal(api.writes.at(-1), 'POST /api/jobs/56/retry');
    assert(await page.locator('#target').evaluate(el => el.open));
    const input = page.getByLabel('Nom Bluetooth exact de l’imprimante');
    const choose = page.getByRole('button', { name:'Utiliser cette U8' });
    assert.deepEqual(await page.locator('#candidates option').evaluateAll(options => options.map(opt => opt.value)), state.printer.candidates);
    await input.fill('U8_XX99_LE');
    assert(await choose.isDisabled());
    await input.fill('U8_3b2E_LE');
    assert(await choose.isEnabled());
    await poll();
    assert.equal(await input.inputValue(), 'U8_3b2E_LE');
    await choose.click();
    await page.getByText('U8 choisie · U8_3b2E_LE', { exact:true }).waitFor();
    assert.equal(api.writes.at(-1), 'POST /api/printer');
    state.ipp.accepting = true; state.maxIppBytes = 11 * 1024**2; state.maxIppSourceBytes = 128 * 1024**2;
    state.jobs = [
      {id:65,name:'Photo iPhone',source:'ipp',format:'image/urf',storedFormat:'image/pwg-raster',
        size:15484363,storedBytes:507462,printQuality:5,status:'queued'},
      {id:66,name:'Photo Safari',source:'ipp',format:'image/pwg-raster',storedFormat:'image/pwg-raster',
        size:507462,storedBytes:507462,printQuality:4,status:'queued'},
      {id:67,name:'Flux brut.prn',source:'raw',size:470291,status:'queued'}
    ];
    await poll();
    await page.locator('#reception').getByText(/128 Mio reçus par le réseau et 11 Mio conservés sur la carte/).waitFor();
    const compact = page.locator('#jobs li').filter({hasText:'Photo iPhone'});
    await compact.getByText('IPP n° 65 · URF · Photo · En attente').waitFor();
    await compact.getByText('14,77 Mio reçus · 495,57 Kio conservés en PWG Raster').waitFor();
    await page.locator('#jobs li').filter({hasText:'Photo Safari'}).getByText('495,57 Kio reçus et conservés').waitFor();
    await page.locator('#jobs li').filter({hasText:'Flux brut.prn'}).getByText('470291 octets · En attente').waitFor();
    await checkLayout(page);
    assert.deepEqual(api.unexpected, []);
    assert.deepEqual(errors, []);
    console.log(`OK · suivi BLE, choix de la U8, fichiers et coupure · ${options.viewport.width} × ${options.viewport.height}`);
  } finally {
    await page.close();
  }
}

async function exerciseQueue(browser, options) {
  const page = await browser.newPage({...options,locale:"fr-FR"});
  try {
    page.setDefaultTimeout(5000);
    const errors = [];
    page.on('pageerror', error => errors.push(error.message));
    const api = await fixture(page), { state } = api;
    state.queue = { paused:false, manualPause:false, blockedByJob:0, stopRequested:false };
    const job = {id:84, source:'ipp', name:'Plan de montage', size:900, status:'processing', format:'image/urf'};
    state.jobs = [job, {id:85, source:'ipp', name:'Autre document', size:800, status:'queued', format:'image/pwg-raster'}];
    state.printer.activeJob = 84;
    await page.clock.install({ time:new Date('2026-01-01T10:00:00Z') });
    await page.clock.pauseAt(new Date('2026-01-01T10:01:00Z'));
    const poll = () => page.clock.runFor(2100);
    const button = name => page.getByRole('button', {name, exact:true});
    const work = page.locator('#jobs li').filter({hasText:job.name});
    const workButton = name => work.getByRole('button', {name, exact:true});
    api.releaseState();
    await page.goto(origin);
    await page.getByText('Serveur en ligne', {exact:true}).waitFor();
    // Rendering has begun, but there are no BLE bytes yet: the job must still be stoppable.
    assert(await workButton('Arrêter l’envoi').isEnabled());
    assert(await workButton('Aperçu').isDisabled());
    assert.equal(await page.locator('#jobs').getByRole('button', {name:'Arrêter l’envoi'}).count(), 1);
    assert(await page.locator('#progress').isHidden());
    await button('Mettre en pause').click();
    await page.getByText('File en pause. Le travail en cours continue.').waitFor();
    assert.deepEqual(api.writes, ['POST /api/queue/pause']);
    await workButton('Arrêter l’envoi').click();
    await page.getByText('Arrêt demandé. La U8 peut encore imprimer les données déjà reçues.').waitFor();
    assert(await workButton('Arrêt demandé').isDisabled());
    assert(await button('Reprendre la file').isDisabled());
    assert.deepEqual(api.writes, ['POST /api/queue/pause','POST /api/jobs/84/stop']);
    await poll();
    assert.equal(api.writes.length, 2);

    job.status = 'unconfirmed';
    state.printer.activeJob = 0;
    state.queue.stopRequested = false;
    state.queue.blockedByJob = 84;
    await poll();
    await work.getByText(/Fin de page non confirmée/).waitFor();
    await work.getByText(/confirmation de fin de page/).waitFor();
    assert(await button('Reprendre la file').isDisabled());
    assert(await workButton('Aperçu').isEnabled());
    assert(await workButton('Relancer').isEnabled());
    await checkLayout(page);
    if (process.env.BROWSER_SHOTS_DIR)
      await page.screenshot({path:path.join(process.env.BROWSER_SHOTS_DIR, 'file-' + options.viewport.width + '.png'), fullPage:true});

    await workButton('Aperçu').click();
    const dialog = page.getByRole('dialog', {name:'Aperçu · Plan de montage'});
    await dialog.getByText('Page 1 sur 2').waitFor();
    assert(await button('Précédente').isDisabled());
    const canvas = dialog.getByRole('img');
    const shades = await canvas.evaluate(el => {
      const {data} = el.getContext('2d').getImageData(0,0,9,2);
      return Array.from({length:18}, (_, i) => data[4*i]);
    });
    assert.deepEqual(shades, [255,255,0,255,255,255,255,255,0, 0,255,255,255,255,255,255,255,255]);
    await button('Suivante').click();
    await dialog.getByText('Page 2 du fichier enregistré.').waitFor();
    assert.deepEqual(await canvas.evaluate(el => [el.width,el.height]), [1616,2328]);
    assert(await button('Suivante').isDisabled());
    await checkLayout(page);
    if (process.env.BROWSER_SHOTS_DIR)
      await page.screenshot({path:path.join(process.env.BROWSER_SHOTS_DIR, 'apercu-' + options.viewport.width + '.png')});
    await button('Précédente').click();
    await dialog.getByText('Page 1 du fichier enregistré.').waitFor();
    await button('Fermer').click();
    assert.deepEqual(api.previews, [1,2,1]);
    assert.equal(api.writes.length, 2, 'Un aperçu ne doit jamais relancer de travail');

    for (const [flag, expected] of [['previewError','Aperçu indisponible pendant un envoi.'],['corruptPreview','Dimensions ou données de l’aperçu invalides.']]) {
      api[flag] = true;
      await workButton('Aperçu').click();
      await dialog.getByText(expected).waitFor();
      assert(await page.locator('#preview-image').isHidden());
      await button('Fermer').click();
      api[flag] = false;
    }
    page.once('dialog', d => d.dismiss());
    await workButton('Clore sans réimprimer').click();
    assert.equal(api.writes.length, 2);
    page.once('dialog', async d => { assert.match(d.message(), /sans le renvoyer/); await d.accept(); });
    await workButton('Clore sans réimprimer').click();
    await work.waitFor({state:'hidden'});
    assert.equal(api.writes.at(-1), 'POST /api/jobs/84/ack');
    assert(await button('Reprendre la file').isEnabled());
    assert.equal(await page.locator('#jobs li').count(),1);
    await page.getByText('Autre document',{exact:true}).waitFor();
    assert(await page.locator('#empty').isHidden());
    await poll();
    assert.equal(api.writes.length, 3);
    await button('Reprendre la file').click();
    await button('Mettre en pause').waitFor();
    assert.equal(api.writes.at(-1), 'POST /api/queue/resume');

    job.status = 'interrupted';
    state.queue.blockedByJob = 84; state.queue.paused = true;
    await poll();
    await work.getByText(/Interrompu/).waitFor();
    assert(await workButton('Clore sans réimprimer').isEnabled());
    page.once('dialog', d => d.accept());
    await workButton('Relancer').click();
    await work.getByText(/En attente/).waitFor();
    assert.deepEqual(api.writes, ['POST /api/queue/pause','POST /api/jobs/84/stop','POST /api/jobs/84/ack',
      'POST /api/queue/resume','POST /api/jobs/84/retry']);
    assert(await button('Reprendre la file').isEnabled());
    await poll();
    assert.equal(api.writes.length, 5);
    assert.deepEqual(api.unexpected, []);
    assert.deepEqual(errors, []);
    console.log('OK · pause, arrêt, incident, reprise et aperçu multipage · ' + options.viewport.width + ' × ' + options.viewport.height);
  } finally { await page.close(); }
}

async function exerciseNetwork(browser, options) {
  const page = await browser.newPage({...options,locale:"fr-FR"});
  try {
    page.setDefaultTimeout(5000);
    const errors = [], urls = [], consoleLines = [];
    page.on('pageerror', e => errors.push(e.message));
    page.on('request', r => urls.push(r.url()));
    page.on('console', m => consoleLines.push(m.text()));
    const api = await fixture(page), {state,inventory} = api, net = state.network;
    const privateValue = 'fixture-value-to-never-display', newKey = 'fixture-new-key!';
    Object.assign(net, {configured:true,savedSsid:'Maison',savedProtected:true,connected:true,currentSsid:'Maison',
      channel:6,rssi:-52,changeState:'idle',changeError:'',password:privateValue});
    state.ipp.localHostname = 'uprint-u8-1234.local';
    await page.clock.install({ time:new Date('2026-01-01T10:00:00Z') });
    await page.clock.pauseAt(new Date('2026-01-01T10:01:00Z'));
    const poll = () => page.clock.runFor(2100);
    api.releaseState();
    await page.goto(origin);
    await page.getByText('Serveur en ligne', {exact:true}).waitFor();
    assert.equal(api.deviceReads,0);
    await page.getByText('Appareils Bluetooth à proximité', {exact:true}).click();
    await page.getByText('Aucun relevé terminé.').waitFor();
    const scan = page.getByRole('button',{name:'Rechercher les appareils'});
    api.scanBusy = true; await scan.click();
    await page.getByText('Bluetooth occupé. Attendez la fin de l’opération en cours.').waitFor();
    api.scanBusy = false; await scan.click();
    await page.getByText('Recherche demandée.',{exact:true}).waitFor();
    assert(await scan.isDisabled());
    inventory.pending = false; inventory.scanning = true;
    await poll(); await page.getByText('Recherche Bluetooth en cours…').waitFor();
    Object.assign(inventory, {pending:false,scanning:false,status:'complete',ageMs:12400,limit:2,total:5,truncated:true,
      devices:[
        {name:'U8_ABCD_LE',address:'12:34:56:78:9A:BC',addressType:'public',rssi:-43,connectable:true,isU8:true,selected:true},
        {name:'',address:'C0:01:02:03:04:05',addressType:'random',rssi:-84,connectable:false,isU8:false,selected:false}
      ]});
    await poll();
    await page.locator('#ble-last').getByText(/12 s.*2 affichés sur 5.*limitée à 2/).waitFor();
    const devices = page.locator('#ble-devices');
    await devices.getByText('U8 sélectionnée').waitFor();
    await devices.getByText('Appareil sans nom').waitFor();
    assert.match(await devices.innerText(),/12:34:56:78:9A:BC · Adresse publique · -43 dBm · Connectable/);
    assert.match(await devices.innerText(),/C0:01:02:03:04:05 · Adresse aléatoire · -84 dBm · Non connectable/);
    assert.deepEqual(api.writes,['POST /api/ble/scan','POST /api/ble/scan']);
    await page.getByText('Réglages Wi-Fi de la carte',{exact:true}).click();
    const ssid = page.getByLabel('Nom du réseau (SSID)'), mode = page.getByLabel('Sécurité du réseau');
    const key = page.getByLabel('Nouvelle clé Wi-Fi'), apply = page.getByRole('button',{name:'Appliquer les réglages Wi-Fi'});
    assert.equal(await ssid.inputValue(),'Maison');
    assert.equal(await mode.inputValue(),'keep');
    assert.equal(await key.inputValue(),'');
    assert(await key.isHidden());
    await page.getByText('Canal 6 · -52 dBm').waitFor();
    await page.getByText('Protégé par une clé').waitFor();
    assert.equal(await page.locator('#wifi-local').getAttribute('href'),'http://uprint-u8-1234.local/');
    assert(await apply.isEnabled());
    state.printer.activeJob = 91; await poll();
    await page.getByText(/appliquer ces réglages après le travail en cours/).waitFor();
    assert(await apply.isDisabled()); assert(await scan.isDisabled());
    state.printer.activeJob = 0; await poll();
    await page.getByText('La carte réutilisera ses réglages pour ce réseau.', {exact:true}).waitFor();
    api.unchanged = true;
    await apply.click(); await page.getByText('Ces réglages sont déjà actifs.').waitFor();
    assert.deepEqual(api.wifiRequests,[{ssid:'Maison',mode:'keep'}]);
    api.unchanged = false;
    await mode.selectOption('replace'); await key.fill(newKey);
    await poll();
    assert.equal(await key.inputValue(),newKey);
    await apply.click();
    await page.getByText('Modification en attente sur la carte.').waitFor();
    assert.deepEqual(api.wifiRequests.at(-1),{ssid:'Maison',mode:'replace',password:newKey});
    assert.equal(await key.inputValue(),'');
    assert(await apply.isDisabled());
    net.changeState = 'connecting'; net.connected = false; net.ip = '';
    await poll(); await page.getByText('Connexion au réseau demandé en cours…').waitFor();
    await page.getByText('En attente d’adresse',{exact:true}).waitFor();
    api.online = false;
    await poll(); await page.getByText('Serveur hors ligne').waitFor();
    await page.getByText(/La carte a quitté cette adresse/).waitFor();
    assert(await apply.isDisabled());
    api.online = true;
    Object.assign(net,{changeState:'failed',changeError:'wifi_auth_failed',changeMessage:privateValue,connected:true,ip:'192.0.2.10'});
    await poll();
    await page.getByText(/Authentification refusée.*réglages précédents sont conservés/).waitFor();
    assert.equal(await key.inputValue(),'');
    assert.equal(await ssid.inputValue(),'Maison');
    await ssid.fill('é'.repeat(17)); await key.fill(newKey);
    assert(await apply.isDisabled());
    await page.getByText('Le SSID doit contenir de 1 à 32 octets.').waitFor();
    await ssid.fill('Atelier'); await key.fill('court');
    assert(await apply.isDisabled()); assert(await mode.locator('option[value=keep]').isDisabled());
    await key.fill(newKey);
    api.wifiReject = 409; await apply.click(); await page.getByText('Carte occupée. Attendez la fin de l’opération en cours.').waitFor();
    assert.equal(await key.inputValue(),'');
    api.wifiReject = false;
    await key.fill(newKey); await mode.selectOption('open');
    assert.equal(await key.inputValue(),'');
    await poll();
    assert.equal(await ssid.inputValue(),'Atelier'); assert.equal(await mode.inputValue(),'open');
    await apply.click(); await page.getByText('Modification en attente sur la carte.').waitFor();
    assert.deepEqual(api.wifiRequests.at(-1),{ssid:'Atelier',mode:'open'});
    Object.assign(net, {savedSsid:'Atelier',currentSsid:'Atelier',ssid:'Atelier',savedProtected:false,
      ip:'192.0.2.99',changeState:'saved',changeError:'',channel:11,rssi:-60});
    await poll(); await page.getByText('Connexion confirmée et réglages enregistrés.').waitFor();
    assert.equal(await page.locator('#wifi-ip').innerText(),'192.0.2.99');
    assert.equal(await page.locator('#wifi-security').innerText(),'Réseau ouvert');
    assert.equal(await mode.inputValue(),'keep');
    assert.equal(await key.inputValue(),'');
    await checkLayout(page);
    if (process.env.BROWSER_SHOTS_DIR)
      await page.screenshot({path:path.join(process.env.BROWSER_SHOTS_DIR,'reseaux-' + options.viewport.width + '.png'),fullPage:true});
    // A forged mDNS hostname must never become an external link.
    state.ipp.localHostname = 'uprint-u8.local@other.example';
    net.changeState = 'failed'; net.changeError = privateValue;
    await poll();
    await page.locator('#wifi-mdns').waitFor({state:'hidden'});
    assert.equal(await page.locator('#wifi-local').getAttribute('href'),null);
    const publicContent = await page.evaluate(() => JSON.stringify([document.documentElement.outerHTML,
      document.body.innerText, Object.keys(localStorage),Object.keys(sessionStorage),Object.values(localStorage),Object.values(sessionStorage)]));
    for (const secret of [privateValue,newKey])
      assert(![publicContent,...consoleLines,...urls].some(item => item.includes(secret)), 'Clé divulguée');
    state.ipp.photoDefault = false;
    await poll();
    await page.getByText('Qualité d’impression', {exact:true}).click();
    const quality = page.getByLabel('Rendu par défaut');
    const force = page.getByLabel('Toujours utiliser le mode Photo');
    assert(await force.isHidden(), 'Ancien firmware : conserver les commandes compatibles');
    assert.equal(await quality.inputValue(), 'normal');
    await quality.selectOption('photo');
    await page.getByText('Rendu par défaut enregistré sur la carte.').waitFor();
    assert.equal(state.ipp.photoDefault, true);
    api.qualityReject = true;
    await quality.selectOption('normal');
    await page.getByText('Enregistrement impossible.').waitFor();
    await page.waitForFunction(() => document.getElementById('quality-mode').value === 'photo');
    api.qualityReject = false;
    state.ipp.forcePhoto = false;
    state.jobs = [{id:10,name:'Document déjà reçu',source:'ipp',format:'image/urf',status:'queued',size:42,printQuality:4},
      {id:11,name:'Page du pilote.prn',status:'queued',size:80}];
    const savedJobs = structuredClone(state.jobs), writesBefore = api.writes.length;
    await poll(); await force.waitFor();
    assert(!await force.isChecked());
    await force.check();
    await page.getByText('Mode Photo imposé pour les prochains documents réseau.').waitFor();
    await quality.waitFor({state:'hidden'});
    assert(state.ipp.forcePhoto && state.ipp.photoDefault);
    await page.getByText('La carte appliquera le tramage Photo aux prochains documents réseau, même si l’application demande la qualité normale.', {exact:true}).waitFor();
    await page.locator('#jobs').getByText(/Document · 42 octets/).waitFor();
    const raw = page.locator('#jobs li').filter({hasText:'Page du pilote.prn'});
    assert.match(await raw.innerText(), /80 octets · En attente/);
    assert(!/Photo|Document/.test(await raw.innerText()));
    assert.deepEqual(state.jobs, savedJobs);
    await checkLayout(page);
    if (process.env.BROWSER_SHOTS_DIR)
      await page.locator('#quality-panel').screenshot({path:path.join(process.env.BROWSER_SHOTS_DIR,'qualite-' + options.viewport.width + '.png')});
    await page.reload(); await page.getByText('Serveur en ligne',{exact:true}).waitFor();
    await page.getByText('Qualité d’impression',{exact:true}).click();
    assert(await force.isChecked() && await quality.isHidden());
    api.qualityReject = true;
    await force.uncheck();
    await page.getByText('Enregistrement impossible.').waitFor();
    await page.waitForFunction(() => document.getElementById('quality-force').checked);
    api.qualityReject = false;
    await force.uncheck();
    await page.getByText('Le choix de l’application est rétabli.').waitFor();
    await quality.waitFor();
    assert.equal(await quality.inputValue(),'photo');
    assert.equal(state.ipp.forcePhoto,false);
    await quality.selectOption('normal');
    await page.getByText('Rendu par défaut enregistré sur la carte.').waitFor();
    assert(!state.ipp.photoDefault);
    await force.check(); await quality.waitFor({state:'hidden'});
    assert(state.ipp.forcePhoto && !state.ipp.photoDefault);
    await force.uncheck(); await quality.waitFor();
    assert.equal(await quality.inputValue(),'normal');
    assert.deepEqual(api.writes.slice(writesBefore),Array(6).fill('POST /api/quality'));
    assert.deepEqual(state.jobs,savedJobs);
    assert.deepEqual(api.unexpected,[]); assert.deepEqual(errors,[]);
    console.log('OK · inventaire BLE, Wi-Fi, confidentialité et priorité Photo AirPrint · ' + options.viewport.width + ' × ' + options.viewport.height);
  } finally { await page.close(); }
}

async function main() {
  const browser = await chromium.launch({ channel: process.env.CHROME_CHANNEL || 'chrome', headless: true });
  try {
    await require('./locales.cjs')(browser);
    for (const options of [{ viewport:{width:1280,height:850} }, { viewport:{width:320,height:740}, isMobile:true, hasTouch:true }]) {
      await exercise(browser, options);
      await exerciseQueue(browser, options);
      await exerciseNetwork(browser, options);
      await exercisePhoto(browser, options, checkLayout);
    }
  } finally {
    await browser.close();
  }
  if (process.env.PHOTO_WEBKIT_PATH) {
    const safari = await webkit.launch({headless:true,executablePath:process.env.PHOTO_WEBKIT_PATH});
    try { await exercisePhoto(safari, devices['iPhone 13'], checkLayout); }
    finally { await safari.close(); }
  }
}
main().catch(error => { console.error(error); process.exitCode = 1; });
