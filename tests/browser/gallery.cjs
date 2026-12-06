'use strict';
// Capture the dashboard itself with public product imagery and synthetic jobs.
// Run from tests/browser after npm ci: node gallery.cjs
const {chromium} = require('playwright-core');
const fs = require('node:fs/promises');
const path = require('node:path');
const repo = path.resolve(__dirname,'../..');
const installer = path.join(repo,'installer');
const web = path.join(repo,'web');
const langs = ['fr','en','es','de','it','nl'];
const state = {
  mode:'hardware', network:{}, storageReady:true, maxBytes:1048576,
  maxIppBytes:1048576, maxIppSourceBytes:134217728, queue:{},
  printer:{ready:true, connected:true, detail:'U8 connectée en BLE, prête à recevoir des pages.'},
  ipp:{advertised:true,receivingBytes:3145728}, logs:[],
  jobs:[{id:2,source:'ipp',name:'A4-01',format:'image/urf',storedFormat:'image/pwg-raster',
    size:1572864,storedBytes:469024,printQuality:4,status:'queued'},
    {id:3,source:'ipp',name:'A4-02',format:'image/pwg-raster',size:507462,
      storedFormat:'image/pwg-raster',storedBytes:507462,printQuality:5,status:'queued'}]
};
async function capture(browser,lang) {
  state.ipp.accepting=false; state.ipp.receivingBytes=3145728;
  const page = await browser.newPage({locale:lang,viewport:{width:720,height:1400},deviceScaleFactor:1});
  try {
    await page.route('**/*',async route=>{
      const u = new URL(route.request().url()), asset = u.pathname;
      if(u.origin!=='http://gateway.test' || route.request().method()!=='GET') throw Error('Unexpected request '+asset);
      if(asset==='/api/state') return route.fulfill({json:state});
      const files = {
        '/':[web,'index.html','text/html'], '/assets/language.js':[installer,'assets/language.js','text/javascript'],
        '/assets/uprint-u8.webp':[web,'assets/uprint-u8.webp','image/webp'],
        '/assets/instrument-sans.woff2':[web,'assets/instrument-sans.woff2','font/woff2'],
        ['/locales/'+lang+'.json']:[installer,'locales/'+lang+'.json','application/json']
      };
      if(!files[asset]) return route.abort();
      const [dir,file,contentType] = files[asset];
      return route.fulfill({contentType, body:await fs.readFile(path.join(dir,file))});
    });
    await page.goto('http://gateway.test/?lang='+lang);
    await page.locator('#jobs li').first().waitFor();
    await page.evaluate(()=>document.fonts.ready);
    async function save(kind,png) {
      // Chrome encodes a lossless-source screenshot into a compact browser image.
      const content = await page.evaluate(async data=>{
        const img=new Image(); img.src='data:image/png;base64,'+data; await img.decode();
        const canvas=document.createElement('canvas'); canvas.width=img.width; canvas.height=img.height;
        canvas.getContext('2d').drawImage(img,0,0);
        return canvas.toDataURL('image/webp',.94).split(',')[1];
      },png.toString('base64'));
      await fs.writeFile(path.join(installer,'assets','dashboard-'+kind+'-'+lang+'.webp'),Buffer.from(content,'base64'));
    }
    await save('queue',await page.locator('section.card').filter({has:page.locator('#jobs')}).screenshot());
    state.ipp.accepting=true; delete state.ipp.receivingBytes;
    await page.locator('#photo-panel summary').click();
    await page.locator('#photo-file').setInputFiles(path.join(web,'assets','uprint-u8.webp'));
    await page.waitForFunction(()=>!document.getElementById('photo-send').disabled);
    await page.locator('#photo-zoom').click();
    const clip = await page.evaluate(()=>{
      const top=document.querySelector('#photo-levels').getBoundingClientRect();
      const bottom=document.querySelector('#photo-preview').getBoundingClientRect();
      return {x:Math.floor(top.left)-5, y:Math.floor(top.top+scrollY)-5,
        width:Math.ceil(top.width)+10, height:Math.ceil(bottom.bottom-top.top)+10};
    });
    await save('photo',await page.screenshot({clip}));
  } finally {await page.close();}
}
(async()=>{
  const browser=await chromium.launch({channel:process.env.CHROME_CHANNEL||'chrome',headless:true});
  try { for(const lang of langs) { await capture(browser,lang); console.log('Gallery: '+lang); } }
  finally {await browser.close();}
})().catch(err=>{console.error(err);process.exitCode=1;});
