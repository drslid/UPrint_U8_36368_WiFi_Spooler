'use strict';
const assert = require('node:assert/strict');
const path = require('node:path');
const fs = require('node:fs/promises');
module.exports = async function dashboardLocales(browser) {
  const {photoServer} = require('./photo.cjs');
  const {server,state,origin} = await photoServer();
  const raw='En attente';
  state.network={ssid:raw};
  state.printer={ready:true,detail:'U8 connectée en BLE, prête à recevoir des pages.'};
  state.ipp.receivingBytes=3145728;
  state.jobs=[{id:2,name:raw,size:1,status:'queued'}];
  state.logs=[raw];
  try { for(const lang of ['fr','en','es','it','de','nl']) {
    const page=await browser.newPage({locale:lang,viewport:{width:320,height:740}});
    const d=lang==='fr'?{}:JSON.parse(await fs.readFile(path.resolve(__dirname,'../../installer/locales/'+lang+'.json'),'utf8'));
    const t=key=>d[key]??key;
    try {
      await page.goto(origin);
      await page.locator('#jobs li').first().waitFor();
      assert.equal(await page.locator('html').getAttribute('lang'),lang);
      assert.equal(await page.locator('#ssid').innerText(),raw);
      assert.equal(await page.locator('#logs li').textContent(),raw);
      assert.equal(await page.locator('#jobs strong').innerText(),raw);
      assert((await page.locator('#jobs small').innerText()).includes(t('En attente')));
      assert.equal(await page.locator('#detail').innerText(),t(state.printer.detail));
      assert((await page.locator('#receiving').innerText()).includes(t('Réception du document en cours ·')));
      await page.locator('#photo-panel summary').click();
      assert.equal(await page.locator('#photo-send').innerText(),t('Mettre la photo en file'));
      assert(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth),'Dashboard overflows in '+lang);
    } finally {await page.close();}
  }} finally {await new Promise(resolve=>server.close(resolve));}
  console.log('OK · suivi en six langues : file, réponses du firmware, photo, confidentialité et mobile');
};
