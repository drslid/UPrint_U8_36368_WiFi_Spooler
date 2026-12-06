'use strict';
const fs = require('node:fs/promises');
const path = require('node:path');
const assert = require('node:assert/strict');

module.exports = async function checkPages(browser,root,publicRoot,languages,output,expected) {
  const mock=await fs.readFile(path.join(__dirname,'mock-loader.js'),'utf8');
  for(const [index,lang] of languages.entries()) {
    const next=languages[(index+1)%languages.length];
    const page=await browser.newPage({locale:next,viewport:{width:index%2?320:1280,height:850}});
    page.setDefaultTimeout(7500);
    const errors=[],bad=[];
    page.on('pageerror',err=>errors.push(err.message));
    page.on('response',resp=>{if(resp.status()>=400)bad.push(resp.url());});
    await page.route('**/*',route=>{
      if(!route.request().url().startsWith(root)) {
        bad.push(route.request().url()); return route.abort();
      }
      return route.continue();
    });
    try {
      await page.addInitScript({path:path.join(__dirname,'browser-serial.js')});
      await page.route('**/assets/esp-tools.js',route=>route.fulfill({contentType:'text/javascript',body:mock}));
      const initialized=()=>page.evaluate(()=>import(new URL('app.js',document.baseURI)).then(()=>true));
      await page.goto(root+lang+'/'); await initialized();
      const values=await page.evaluate(async()=>{
        await document.fonts.ready;
        return {lang:document.documentElement.lang, title:document.title,
          texts:U8Locale.collect(document.body).map(i=>i.key).filter(key=>key!==document.querySelector('#language option[value=auto]').textContent), language:document.querySelector('#language').value,
          fonts:[...document.fonts].some(font=>font.status==='loaded'),
          canonical:document.querySelector('link[rel=canonical]').href, alternates:document.querySelectorAll('link[hreflang]').length,
          titleOg:document.querySelector('meta[property="og:title"]').content, sitemap:document.querySelector('link[rel=sitemap]').href,
          description:document.querySelector('meta[name=description]').content,descOg:document.querySelector('meta[property="og:description"]').content,
          anchors:[...document.querySelectorAll('a[href*="#"],use[href*="#"]')].map(el=>{
            const url=new URL(el.getAttribute('href'),document.baseURI);return url.href.split('#')[0]===location.href && !!document.getElementById(url.hash.slice(1));
          })};
      });
      assert.equal(values.language,lang); assert.equal(values.lang,lang);
      assert.deepEqual(values.texts,expected.get(lang),lang+' source text diverged after prerender');
      assert.equal(values.titleOg,values.title); assert.equal(values.description,values.descOg);
      assert.equal(values.alternates,7);assert.equal(values.sitemap,publicRoot+'sitemap.xml');
      assert.equal(values.canonical,publicRoot+lang+'/'); assert(values.fonts);
      assert(values.anchors.length && values.anchors.every(Boolean),'local symbols and help anchors '+lang);
      for(const board of ['c6','wroom32']) {
        await page.locator('#board-profile').selectOption(board);
        const info=page.locator('.instructions[data-board="'+board+'"]');
        assert(await info.isVisible());
        await page.locator('#wifi-tab').click(); await page.locator('#flash-tab').click();
        await page.evaluate(async()=>{
          await Promise.all([...document.images].filter(el=>el.currentSrc && !el.closest('[hidden]')).map(el=>el.decode()));
        });
        assert(await page.evaluate(()=>document.documentElement.scrollWidth <= innerWidth));
        const cfg=board==='c6'?{chip:'ESP32-C6',capacity:'16MB'}:{chip:'ESP32',capacity:'4MB'};
        await page.evaluate(cfg=>Object.assign(window.probe,cfg,{kind:'same'}),cfg);
        await page.locator('#pick-flash').click();
        await page.waitForFunction(()=>!document.querySelector('#install').disabled);
        assert.equal(await page.evaluate(()=>window.probe.writes.length),board==='c6'?0:1);
        await page.locator('#install').click();
        assert(await page.locator('#confirm').isVisible());
        await page.locator('#confirm-write').click();
        await page.waitForFunction(()=>!document.querySelector('#next').hidden && !document.querySelector('#pick-flash').disabled);
        const last=await page.evaluate(()=>window.probe.writes.at(-1));
        assert.deepEqual(last.addresses,[board==='c6'?0:0x1000,0x8000,0xe000,0x10000]);
        assert.equal(last.eraseAll,false);
      }
      await page.locator('#language').selectOption(next);
      await page.waitForURL(root+next+'/'); await initialized();
      assert.equal(await page.locator('html').getAttribute('lang'),next);
      assert.deepEqual(await page.evaluate(()=>U8Locale.collect(document.body).map(i=>i.key).filter(key=>key!==document.querySelector('#language option[value=auto]').textContent)),expected.get(next));
      assert.deepEqual(errors,[]); assert.deepEqual(bad,[]);
    } finally {await page.close();}
  }
  // With JS disabled, every language has real content and crawlable alternate links.
  const crawler=await browser.newPage({javaScriptEnabled:false});
  try { for(const lang of ['',...languages]) {
    const route=lang?lang+'/':'';
    await crawler.goto(root+route);
    assert.equal(await crawler.locator('html').getAttribute('lang'),lang||'fr');
    assert(await crawler.locator('h1').innerText());
    assert.equal(await crawler.locator('noscript a[hreflang]').count(),6);
    assert.equal(await crawler.locator('link[rel=canonical]').getAttribute('href'),publicRoot+route);
    assert.equal(await crawler.locator('meta[property="og:url"]').getAttribute('content'),publicRoot+route);
    assert.equal(await crawler.locator('link[rel=sitemap]').getAttribute('href'),publicRoot+'sitemap.xml');
    assert.equal(await crawler.locator('link[hreflang="de"]').getAttribute('href'),publicRoot+'de/');
  }} finally {await crawler.close();}
  const fallback=await browser.newPage({locale:'de-CH'});
  try {
    await fallback.goto(root+'#help'); await fallback.waitForURL(root+'de/#help');
    await fallback.goto(root+'?lang=es#help'); await fallback.waitForURL(root+'es/#help');
    await fallback.route('**/locales/it.json',route=>route.fulfill({status:404}));
    await fallback.goto(root+'it/#help'); await fallback.waitForURL(root+'fr/#help');
    assert.equal(await fallback.locator('html').getAttribute('lang'),'fr');
  } finally {await fallback.close();}
  const xml=await fs.readFile(path.join(output,'sitemap.xml'),'utf8');
  for(const route of ['',...languages.map(lang=>lang+'/')]) assert(xml.includes('<loc>'+publicRoot+route+'</loc>'));
  console.log('Verified six static languages under the project prefix, local assets, fallback, and twelve simulated flashes');
};
