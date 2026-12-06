'use strict';
// Prerender the offline installer. Each language shares the same signed-off images and assets.
const fs = require('node:fs/promises');
const path = require('node:path');
const http = require('node:http');
const { chromium } = require('../installer/tests/node_modules/playwright-core');
const source = path.resolve(__dirname, '../installer');
const languages = ['fr', 'en', 'es', 'it', 'de', 'nl'];
const publicRoot = 'https://drslid.github.io/UPrint_U8_36368_WiFi_Spooler/';
const mount = new URL(publicRoot).pathname;
const resources = ['assets', 'firmware', 'locales', 'licenses', 'app.js', 'flash.js', 'serial.js', 'style.css'];
const mime = { '.js':'text/javascript', '.css':'text/css', '.html':'text/html; charset=utf-8', '.json':'application/json', '.svg':'image/svg+xml', '.png':'image/png', '.webp':'image/webp', '.woff2':'font/woff2', '.xml':'application/xml' };

// Absolute URLs stay in the published HTML for crawlers. A local preview or fork
// uses the very same language selector without navigating to the production site.
function pageNavigation() {
  const links = Array.from(document.querySelectorAll('link[rel=alternate][hreflang]'));
  const entry = links.find(link=>link.hreflang==='x-default');
  if (entry.href !== document.baseURI) {
    for (const link of links) link.href = new URL(link.hreflang==='x-default' ? './' : link.hreflang+'/',document.baseURI);
  }
  const jump = code => {
    const link = links.find(it=>it.hreflang===code);
    if (!link || link===entry) return;
    const url = new URL(link.href);
    url.search = location.search;
    url.searchParams.delete('lang');
    url.hash = location.hash;
    location.replace(url.href);
  };
  if (document.documentElement.hasAttribute('data-entry-root')) {
    jump(document.documentElement.lang);
  } else {
    // When a catalogue fails to load, its statically translated controls and
    // French dynamic messages would disagree. The French page needs no catalogue.
    U8Locale.ready.then(()=>{
      if (document.documentElement.lang !== document.documentElement.dataset.pageLanguage) jump('fr');
    });
  }
}

async function serve(output) {
  const server = http.createServer(async (req, res) => {
    try {
      const pathname = new URL(req.url, 'http://localhost').pathname;
      if (!pathname.startsWith(mount)) return res.writeHead(404).end();
      const rel = decodeURIComponent(pathname.slice(mount.length));
      const file = path.resolve(output, rel + (pathname.endsWith('/') ? 'index.html' : ''));
      if (!file.startsWith(output + path.sep)) return res.writeHead(404).end();
      const bytes = await fs.readFile(file);
      res.writeHead(200, {'content-type':mime[path.extname(file)] || 'application/octet-stream'}).end(bytes);
    } catch { res.writeHead(404).end(); }
  });
  await new Promise(resolve=>server.listen(0,'127.0.0.1',resolve));
  return {server,root:'http://127.0.0.1:'+server.address().port+mount};
}

async function build(output) {
  await fs.mkdir(output, {recursive:true});
  for (const resource of [...resources,'index.html']) {
    await fs.cp(path.join(source, resource), path.join(output, resource), {recursive:true});
  }
  const {server,root} = await serve(output);
  let browser;
  try {
    browser = await chromium.launch(process.platform === 'win32' ? {channel:'chrome'} : {});
    let index;
    const expected=new Map();
    for (const lang of languages) {
      const page = await browser.newPage({locale:lang});
      try {
        await page.goto(root+'?lang='+lang);
        await page.evaluate(()=>import(new URL('app.js',document.baseURI)));
        const entries=await page.evaluate(({lang, languages, publicRoot, navigation})=>{
          if (document.documentElement.lang!==lang || document.querySelector('#language').value!==lang) {
            throw Error('Catalogue unavailable: '+lang);
          }
          function serialize(isIndex) {
            const doc = document.documentElement.cloneNode(true), head = doc.querySelector('head');
            if (isIndex) doc.dataset.entryRoot=''; else doc.dataset.pageLanguage=lang;
            const base = document.createElement('base');
            base.setAttribute('href',isIndex?'./':'../'); head.prepend(base);
            function link(rel,href,attrs={}) {
              const el=document.createElement('link'); el.rel=rel; el.href=href;
              for(const [name,value] of Object.entries(attrs)) el.setAttribute(name,value);
              head.append(el);
            }
            const url=publicRoot+(isIndex?'':lang+'/');
            link('canonical',url);
            for (const code of languages) link('alternate',publicRoot+code+'/',{hreflang:code});
            link('alternate',publicRoot,{hreflang:'x-default'});
            link('sitemap',publicRoot+'sitemap.xml',{type:'application/xml'});
            const og={
              type:'website', title:doc.querySelector('title').textContent, description:doc.querySelector('meta[name=description]').content,
              url, image:publicRoot+'assets/uprint-u8.webp', 'image:alt':doc.querySelector('.product.printer img').alt,
              locale:{fr:'fr_FR',en:'en_US',es:'es_ES',it:'it_IT',de:'de_DE',nl:'nl_NL'}[lang]
            };
            for(const [property,content] of Object.entries(og)) {
              const el=document.createElement('meta'); el.setAttribute('property','og:'+property);
              el.content=content; head.append(el);
            }
            doc.querySelector('#language').replaceChildren();
            if (!isIndex) {
              for (const el of doc.querySelectorAll('[href^="#"]')) el.setAttribute('href',lang+'/'+el.getAttribute('href'));
            }
            const script=document.createElement('script'); script.textContent=navigation;
            head.append(script);
            // Without JavaScript the board cannot be flashed. The localized
            // instructions and alternate entry pages are still readable.
            const noscript=document.createElement('noscript');
            noscript.setAttribute('data-no-translate','');
            const names={fr:'Français',en:'English',es:'Español',it:'Italiano',de:'Deutsch',nl:'Nederlands'};
            for(const code of languages) {
              const a=document.createElement('a'); a.href=code+'/'; a.hreflang=code; a.lang=code; a.textContent=names[code];
              noscript.append(a,' ');
            }
            doc.querySelector('.mast-links').append(noscript);
            return '<!doctype html>\n'+doc.outerHTML+'\n';
          }
          return {texts:U8Locale.collect(document.body).map(i=>i.key).filter(key=>key!==document.querySelector('#language option[value=auto]').textContent),local:serialize(false),index:lang==='fr'?serialize(true):null};
        },{lang,languages,publicRoot,navigation:'('+pageNavigation.toString()+')();'});
        const dir=path.join(output,lang);
        await fs.mkdir(dir,{recursive:true});
        await fs.writeFile(path.join(dir,'index.html'),entries.local);
        expected.set(lang,entries.texts);
        if(entries.index) index=entries.index;
      } finally {await page.close();}
    }
    await fs.writeFile(path.join(output,'index.html'),index);
    const urls = ['', ...languages.map(lang => lang+'/')];
    const xml = urls.map(suffix=>'  <url><loc>'+publicRoot+suffix+'</loc></url>').join('\n');
    await fs.writeFile(path.join(output,'sitemap.xml'),'<?xml version="1.0" encoding="UTF-8"?>\n<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">\n'+xml+'\n</urlset>\n');
    await fs.writeFile(path.join(output,'.nojekyll'),'');
    await require('../installer/tests/pages.cjs')(browser,root,publicRoot,languages,output,expected);
    console.log('Built and checked '+urls.length+' installer entry pages in '+output);
  } finally { if(browser) await browser.close(); await new Promise(resolve=>server.close(resolve)); }
}
if(!process.argv[2]) throw Error('Usage: node tools/build_pages.cjs OUTPUT_DIRECTORY');
build(path.resolve(process.argv[2])).catch(e=>{console.error(e);process.exitCode=1;});
