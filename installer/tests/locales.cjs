'use strict';
const assert = require('node:assert/strict');
const fs = require('node:fs/promises');
const path = require('node:path');
const locales = ['fr','en','es','de','it','nl'];
const root = path.resolve(__dirname,'..');

module.exports = async function checkLocales(browser,url) {
  const reference = JSON.parse(await fs.readFile(path.join(root,'locales/en.json'),'utf8'));
  const keys = Object.keys(reference).sort();
  const labels = new Map([['fr',{}]]);
  const tags = text => (text.match(/<[^>]+>/g)||[]).sort();
  for(const lang of locales.filter(code=>code!=='fr')) {
    const data=JSON.parse(await fs.readFile(path.join(root,'locales/'+lang+'.json'),'utf8'));
    assert.deepEqual(Object.keys(data).sort(),keys,lang+' has missing or extra keys');
    for(const [key,value] of Object.entries(data)) {
      assert(typeof value==='string' && value.trim(),lang+' empty '+key);
      assert.deepEqual(tags(value),tags(key),lang+' markup '+key);
    }
    labels.set(lang,data);
  }
  for(const lang of locales) {
    const page=await browser.newPage({locale:lang,viewport:{width:320,height:740}});
    const d=labels.get(lang), t=key=>d[key]??key;
    try {
      await page.goto(url);
      await page.waitForFunction(()=>document.querySelector('#language').options.length===7);
      assert.equal(await page.locator('html').getAttribute('lang'),lang);
      assert.equal(await page.locator('#language').inputValue(),'auto');
      assert.equal(await page.locator('#pick-flash').textContent(),t('Choisir le port USB'));
      assert.equal(await page.locator('#gallery-title').textContent(),t('Le suivi depuis un téléphone ou un PC'));
      assert.equal(await page.locator('#queue-example').getAttribute('href'),'assets/dashboard-queue-'+lang+'.webp');
      await page.locator('#board-profile').selectOption('wroom32');
      assert(await page.locator('.instructions[data-board=wroom32]').isVisible());
      assert.equal(await page.locator('.instructions[data-board=c6]').isVisible(),false);
      await page.locator('#wifi-tab').click();
      assert.equal(await page.locator('#wifi-status').innerText(),t('Choisissez une carte pour lire sa configuration.'));
      assert(await page.evaluate(()=>document.documentElement.scrollWidth <= innerWidth),lang+' installer overflow');
      const target=lang==='fr'?'nl':'fr';
      await Promise.all([page.waitForURL('**/*lang='+target), page.locator('#language').selectOption(target)]);
      await page.waitForFunction(()=>document.querySelector('#language').options.length===7);
      assert.equal(await page.locator('html').getAttribute('lang'),target);
      await page.goto(url); await page.waitForFunction(()=>document.querySelector('#language').options.length===7);
      assert.equal(await page.locator('#language').inputValue(),target);
    } finally {await page.close();}
  }
  console.log('OK · six catalogues, détection et choix de langue, aide des deux cartes à 320 px');
};
