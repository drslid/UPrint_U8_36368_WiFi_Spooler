'use strict';
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const http = require('node:http');

// WebKit's intercepted requests omit file bodies. Read the actual multipart stream
// over loopback so Image decoding, FormData and the upload all use the browser stack.
async function photoServer() {
  const web = path.resolve(__dirname,'../../web');
  const assets = new Map([
    ['/assets/language.js',['../installer/assets/language.js','text/javascript']],
    ...['en','es','de','it','nl'].map(lang=>['/locales/'+lang+'.json',['../installer/locales/'+lang+'.json','application/json']]),
    ['/', ['index.html','text/html; charset=utf-8']],
    ['/assets/uprint-u8.webp',['assets/uprint-u8.webp','image/webp']],
    ['/assets/instrument-sans.woff2',['assets/instrument-sans.woff2','font/woff2']]
  ]);
  const api = {photos:[], unexpected:[]};
  const state = {mode:'hardware',network:{},printer:{},ipp:{accepting:true},storageReady:true,
    maxBytes:1048576,maxIppBytes:11534336,jobs:[],logs:[]};
  const server = http.createServer(async (req,res) => {
    const url = new URL(req.url,'http://127.0.0.1');
    const json = (status, obj) => res.writeHead(status,{'Content-Type':'application/json'}).end(JSON.stringify(obj));
    try {
      if (req.method === 'GET') {
        const asset = assets.get(url.pathname);
        if (asset) return res.writeHead(200,{'Content-Type':asset[1]}).end(fs.readFileSync(path.join(web,asset[0])));
        if (url.pathname === '/api/state') return json(200,state);
        if (url.pathname === '/favicon.ico') return res.writeHead(204).end();
      }
      if (req.method !== 'POST' || url.pathname !== '/api/photos') {
        api.unexpected.push(req.method+' '+req.url);
        return json(404,{});
      }
      const chunks = [];
      for await (const chunk of req) chunks.push(chunk);
      const body = await new Response(Buffer.concat(chunks),{headers:req.headers}).formData();
      assert.deepEqual([...body.keys()],['file']);
      const file = body.get('file'), quality = Number(url.searchParams.get('quality'));
      assert([4,5].includes(quality));
      api.photos.push({quality,name:file.name,type:file.type,bytes:Buffer.from(await file.arrayBuffer())});
      if (api.holdPhoto) await api.holdPhoto;
      if (api.photoError) return json(507,{error:'Espace insuffisant pour la photo.'});
      if (api.lostPhotoReply) {
        // Lose the answer after HTTP headers: a reset before all response bytes
        // can also exercise transport retries inside Chromium.
        res.writeHead(201,{'Content-Type':'application/json','Content-Length':32});
        res.write('{"id":', () => res.destroy());
        return;
      }
      const id = 100+api.photos.length;
      state.jobs.push({id,source:'ipp',name:file.name,size:file.size,status:'queued',format:'image/pwg-raster',printQuality:quality});
      json(201,{id});
    } catch (error) {
      api.unexpected.push(String(error));
      json(500,{error:'Corps de requête invalide.'});
    }
  });
  await new Promise(resolve => server.listen(0,'127.0.0.1',resolve));
  return {api,state,origin:'http://127.0.0.1:'+server.address().port,server};
}

async function orientedPhoto(page) {
  const data = await page.evaluate(() => {
    const c = document.createElement('canvas');
    c.width = 48; c.height = 24;
    const ctx = c.getContext('2d');
    ['black','#808080','white'].forEach((color, i) => {
      ctx.fillStyle = color; ctx.fillRect(i * 16, 0, 16, 24);
    });
    return c.toDataURL('image/jpeg', 1).split(',')[1];
  });
  const jpeg = Buffer.from(data, 'base64');
  // EXIF 6 rotates the black/gray/white stripes clockwise to top/middle/bottom.
  const exif = Buffer.from('ffe1002245786966000049492a0008000000010012010300010000000600000000000000','hex');
  return {name:'Été #1.jpg', mimeType:'image/jpeg',buffer:Buffer.concat([jpeg.subarray(0,2),exif,jpeg.subarray(2)])};
}

function checkPhotoPage(upload, quality, middle = 128) {
  const {bytes} = upload, h = bytes.subarray(4,1800);
  assert.equal(bytes.toString('ascii',0,4),'RaS2');
  assert.equal(h.toString('ascii',0,10),'PwgRaster\0');
  assert.equal(upload.type,'image/pwg-raster');
  assert.equal(upload.name,'Ete-1.pwg');
  assert.equal(upload.quality,quality);
  assert(bytes.length <= 550*1024);
  const width = h.readUInt32BE(372), height = h.readUInt32BE(376), stride = h.readUInt32BE(392);
  assert.deepEqual([width,height,stride],[1678,2374,210]);
  const fields = [276,280,384,388,396,400,420,452,484].map(offset => h.readUInt32BE(offset));
  assert.deepEqual(fields,[203,203,1,1,0,3,1,1,quality]);
  const pixels = Buffer.alloc(stride * height);
  let at = 1800, written = 0;
  while (written < pixels.length) {
    const repeats = bytes[at++] + 1, line = Buffer.alloc(stride);
    let col = 0;
    while (col < stride) {
      const code = bytes[at++];
      if (code === 128) break;
      const n = code < 128 ? code + 1 : 257 - code;
      assert(col+n <= stride);
      if (code < 128) line.fill(bytes[at++],col,col+n);
      else { bytes.copy(line,col,at,at+n); at += n; }
      col += n;
    }
    for (let i=0; i<repeats; i++) { line.copy(pixels,written); written += stride; }
  }
  assert.equal(at,bytes.length); assert.equal(written,pixels.length);
  const bit = (x,y) => Boolean(pixels[y*stride+(x>>3)] & (128 >> (x%8)));
  assert(bit(839,160)); assert(!bit(30,160)); assert(!bit(1648,160)); assert(!bit(839,2200));
  // Check every threshold position using the converter's exact pixel-center sampling.
  // A drift between the embedded JS tables and the firmware changes the rendered result.
  const source = fs.readFileSync(path.resolve(__dirname,'../../firmware/U8Spooler/raster_convert.cpp'),'utf8');
  const matrix = quality === 5 ? /photoScreen\[16\]\[16\] = \{([^;]*)\};/ : /bayer\[4\]\[4\] = \{([^;]*)\};/;
  const levels = source.match(matrix)[1].match(/\d+/g).map(Number);
  const n = Math.sqrt(levels.length), fitHeight = Math.floor(1616*height/width), top = (2328-fitHeight)>>1;
  for (let y=1152; y<1152+n; y++) for (let x=800; x<800+n; x++) {
    const sx = Math.floor((x+.5)*width/1616), sy = Math.floor((y-top+.5)*height/fitHeight);
    assert.equal(bit(sx,sy),middle < levels[(y%n)*n+x%n], 'Tramage natif du gris moyen corrigé');
  }
  return (x,y) => y >= top && y < top + fitHeight &&
    bit(Math.floor((x+.5)*width/1616),Math.floor((y-top+.5)*height/fitHeight));
}

async function exercisePhoto(browser, options, checkLayout) {
  const {api,origin,server} = await photoServer();
  const page = await browser.newPage({...options,locale:"fr-FR"});
  try {
    const errors = [];
    page.on('pageerror', error => errors.push(error.message));
    await page.addInitScript(() => {
      const decode = HTMLImageElement.prototype.decode;
      window.photoDecodeCount = 0;
      HTMLImageElement.prototype.decode = function() {
        if (this.src.startsWith('blob:')) window.photoDecodeCount++;
        return decode.call(this);
      };
    });
    await page.goto(origin); await page.getByText('Serveur en ligne',{exact:true}).waitFor();
    await page.getByText('Imprimer une photo',{exact:true}).click();
    const file = page.getByLabel('Photo à imprimer'), mode = page.getByLabel('Rendu de cette photo');
    const send = page.getByRole('button',{name:'Mettre la photo en file'});
    const ready = () => page.locator('#photo-notice').getByText(/Page A4 prête/).waitFor();
    assert.equal(await file.getAttribute('accept'),'image/*');
    assert.equal(await mode.inputValue(),'5'); assert(await send.isDisabled());
    await file.setInputFiles({name:'illisible.heic',mimeType:'image/heic',buffer:Buffer.from('invalid')});
    await page.getByText(/Impossible de lire cette image/).waitFor();
    assert(await send.isDisabled() && api.photos.length === 0);
    const fixturePhoto = await orientedPhoto(page);
    await file.setInputFiles(fixturePhoto); await ready(); await checkLayout(page);
    const sheet = page.locator('#photo-sheet');
    assert(await sheet.isVisible());
    if (process.env.BROWSER_SHOTS_DIR)
      await page.locator('#photo-panel').screenshot({path:path.join(process.env.BROWSER_SHOTS_DIR,'photo-'+options.viewport.width+'.png')});

    api.photoError = true;
    await send.click(); await page.getByText('Espace insuffisant pour la photo.').waitFor();
    checkPhotoPage(api.photos[0],5);
    assert(await sheet.isVisible());
    const decodeCount = await page.evaluate(() => window.photoDecodeCount);
    await page.getByRole('button',{name:'Loupe à 100 %'}).click();
    assert(await page.locator('#photo-detail').isVisible());
    const density = () => page.locator('#photo-detail').evaluate(canvas => {
      const {data} = canvas.getContext('2d').getImageData(0,0,canvas.width,canvas.height);
      let dots = 0;
      for (let i=0; i<data.length; i+=4) if (data[i] === 0) dots++;
      return dots;
    });
    const neutralDots = await density();
    await page.evaluate(() => {
      const level = (id, value) => {
        const el = document.getElementById('photo-'+id);
        el.value = value; el.dispatchEvent(new Event('input',{bubbles:true}));
      };
      // Change all three sliders while one stale version is actually being screened.
      const draw = window.drawPhotoSheet;
      window.drawPhotoSheet = (...args) => {
        window.drawPhotoSheet = draw;
        const pending = draw(...args);
        level('black',16); level('white',240); level('gamma',2);
        document.getElementById('photo-send').click();
        return pending;
      };
      level('gamma',0.5);
      if (!document.getElementById('photo-send').disabled) throw Error('Envoi ancien encore disponible');
      document.getElementById('photo-send').click();
    });
    await ready();
    assert.equal(await page.locator('#gamma-value').textContent(),'2,00');
    assert.equal(await page.locator('#black-value').textContent(),'16');
    assert.equal(await page.locator('#white-value').textContent(),'240');
    assert.equal(await page.locator('#photo-black').getAttribute('max'),'239');
    assert.equal(await page.locator('#photo-white').getAttribute('min'),'17');
    assert.equal(await page.evaluate(() => window.photoDecodeCount),decodeCount);
    assert.equal(api.photos.length,1,'Aucune modification de niveaux ne soumet la page');
    assert(await density() < neutralDots);
    await send.click(); await page.getByText('Espace insuffisant pour la photo.').waitFor();
    const nativeBit = checkPhotoPage(api.photos[1],5,Math.round(255*Math.sqrt((128-16)/(240-16))));
    const sampledTones = await sheet.evaluate(canvas => Array.from(
      canvas.getContext('2d').getImageData(98,145,12,1).data).filter((_,i)=>i%4 === 0));
    for (let x=98; x<110; x++) {
      let black = 0, count = 0;
      for (let y=Math.ceil(145*2328/297); y<Math.ceil(146*2328/297); y++)
        for (let dx=Math.ceil(x*1616/210); dx<Math.ceil((x+1)*1616/210); dx++) { black += nativeBit(dx,y); count++; }
      assert(Math.abs(sampledTones[x-98] - 255*(1-black/count)) <= .51, 'La miniature intègre chaque point');
    }
    const detail = await page.locator('#photo-detail').evaluate(canvas => {
      const pixels = canvas.getContext('2d').getImageData(0,0,canvas.width,canvas.height).data;
      return Array.from({length:canvas.width*canvas.height},(_,i) => pixels[i*4]===0 ? '1' : '0').join('');
    });
    const expected = [];
    for (let y=1164-80; y<1164+80; y++) for (let x=808-112; x<808+112; x++) expected.push(nativeBit(x,y) ? '1' : '0');
    assert.equal(detail,expected.join(''),'Loupe identique aux points natifs du PWG envoyé');
    const marker = page.locator('#photo-focus');
    const before = await marker.boundingBox();
    await page.locator('#photo-paper').press('ArrowDown');
    assert((await marker.boundingBox()).y > before.y);
    await page.getByRole('button',{name:'Réinitialiser les niveaux'}).click(); await ready();
    assert.deepEqual(await page.locator('#photo-levels input').evaluateAll(inputs=>inputs.map(input=>input.valueAsNumber)),[1,0,255]);
    assert.equal(await page.evaluate(() => window.photoDecodeCount),decodeCount);
    api.photoError = false;
    let release;
    api.holdPhoto = new Promise(resolve => { release = resolve; });
    await send.click(); await page.getByText('Envoi de la page à la carte…').waitFor();
    await send.evaluate(button => button.click());
    assert(await send.isDisabled() && await file.isDisabled());
    release(); await page.getByText('Photo enregistrée dans la file · travail n° 103.').waitFor();
    assert.deepEqual(api.photos[2].bytes,api.photos[0].bytes,'Remise à zéro strictement neutre');
    assert.equal(api.photos.length,3); assert(await send.isDisabled()); assert(await sheet.isHidden());
    await page.locator('#jobs').getByText('Ete-1.pwg').waitFor();
    await mode.selectOption('4');
    await file.setInputFiles(fixturePhoto); await ready();
    api.lostPhotoReply = true;
    await send.click(); await page.getByText(/Réponse inconnue. Vérifiez la file avant de sélectionner/).waitFor();
    assert(await send.isDisabled());
    checkPhotoPage(api.photos[3],4);
    assert(!api.photos[0].bytes.equals(api.photos[3].bytes));
    api.lostPhotoReply = false;
    // Optional real JPEG → exact PWG submitted by this page; no printer or firmware required.
    if (process.env.U8_PHOTO_SOURCE && process.env.U8_PHOTO_PWG && !options.isMobile) {
      await mode.selectOption('5'); await file.setInputFiles(process.env.U8_PHOTO_SOURCE); await ready();
      await send.click(); await page.getByText('Photo enregistrée dans la file · travail n° 105.').waitFor();
      fs.writeFileSync(process.env.U8_PHOTO_PWG,api.photos.at(-1).bytes);
    }
    assert.deepEqual(api.unexpected,[]); assert.deepEqual(errors,[]);
    console.log('OK · photo A4, EXIF, niveaux, loupe native, PWG et dépôt unique · '+options.viewport.width+' × '+options.viewport.height);
  } finally { await page.close(); server.closeAllConnections(); await new Promise(resolve => server.close(resolve)); }
}

module.exports = {exercisePhoto,photoServer};
