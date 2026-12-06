// French is the source language. Catalogues are local files, including on the ESP32.
(() => {
  const names = {fr:'Français',en:'English',de:'Deutsch',es:'Español',it:'Italiano',nl:'Nederlands'};
  const supported = value => Object.hasOwn(names, value);
  const stored = (() => { try { return localStorage.getItem('uprint-language'); } catch { return ''; } })();
  const url = new URL(location.href), requested = url.searchParams.get('lang');
  const automatic = (navigator.languages || [navigator.language]).map(s=>s.toLowerCase().split('-')[0]).find(supported) || 'en';
  const pageLanguage = document.documentElement.dataset.pageLanguage;
  const lang = supported(pageLanguage) ? pageLanguage : supported(requested) ? requested : supported(stored) ? stored : automatic;
  const clean = s => s.replace(/\s+/gu,' ').trim();
  let dictionary = {};
  const t = source => {
    if (typeof source !== 'string') return source;
    const key = clean(source);
    if (!Object.hasOwn(dictionary,key)) return source;
    return source.replace(/^(\s*)[\s\S]*?(\s*)$/u,(_,start,end)=>start+dictionary[key]+end);
  };
  const ready = lang === 'fr' ? Promise.resolve() : window.U8Messages ? Promise.resolve().then(() => {
    dictionary = window.U8Messages[lang] || {};
  }) : fetch('locales/'+lang+'.json').then(async response => {
    if (!response.ok) throw Error();
    dictionary = await response.json();
  }).catch(() => { document.documentElement.lang = 'fr'; });
  document.documentElement.lang = lang;
  // Rich text uses only these presentation tags. Form controls, identifiers and
  // data received from hardware never go through the static text collector.
  const tags = new Set(['B','STRONG','CODE','EM','BR']);
  function collect(root) {
    const items = [];
    function walk(node) {
      if (node.nodeType === Node.TEXT_NODE) {
        if (clean(node.data)) items.push({key:clean(node.data),apply:()=>{ node.data=t(node.data); }});
        return;
      }
      if (node.nodeType !== Node.ELEMENT_NODE || node.matches('script,style,svg,[data-no-translate]')) return;
      for (const attr of ['aria-label','alt','placeholder','title']) {
        if (node.hasAttribute(attr)) {
          const value=node.getAttribute(attr); items.push({key:clean(value),apply:()=>node.setAttribute(attr,t(value))});
        }
      }
      const rich = node.matches('p,li,h1,h2,summary') && Array.from(node.querySelectorAll('*')).every(e=>tags.has(e.tagName) && !e.id);
      if (rich) {
        const key = clean(node.innerHTML.replace(/<br\s*\/?>/gi,'<br>').replace(/&nbsp;/g,' ').replace(/&amp;/g,'&'));
        if (key) items.push({key,apply:()=>{
          if (!Object.hasOwn(dictionary,key)) return;
          const fragment=document.createDocumentFragment(), stack=[fragment];
          for (const part of dictionary[key].split(/(<\/?(?:strong|b|em|code)>|<br>)/i)) {
            if (part.startsWith('</') && stack.length>1) stack.pop();
            else if (/^<(?:strong|b|em|code|br)>$/i.test(part)) {
              const el=document.createElement(part.slice(1,-1)); stack.at(-1).append(el);
              if (el.tagName!=='BR') stack.push(el);
            } else stack.at(-1).append(part);
          }
          node.replaceChildren(fragment);
        }});
      } else for (const child of node.childNodes) walk(child);
    }
    walk(root); return items;
  }
  async function start() {
    await ready;
    if (!supported(pageLanguage)) for (const item of collect(document.body)) item.apply();
    document.title=t(document.title);
    const meta=document.querySelector('meta[name=description]');
    if (meta) meta.content=t(meta.content);
    const picker=document.getElementById('language');
    picker.replaceChildren();
    picker.add(new Option(t('Langue du navigateur')+' · '+names[automatic],'auto'));
    for (const [value,name] of Object.entries(names)) picker.add(new Option(name,value));
    picker.value=supported(pageLanguage) || supported(requested) || supported(stored) ? document.documentElement.lang : 'auto';
    picker.onchange=() => {
      if (picker.disabled) return;
      const selected=picker.value;
      try { if (selected === 'auto') localStorage.removeItem('uprint-language'); else localStorage.setItem('uprint-language',selected); } catch { /* URL also works without storage */ }
      const chosen = selected === 'auto' ? automatic : selected;
      const link = document.querySelector('link[rel="alternate"][hreflang="'+chosen+'"]');
      if (supported(pageLanguage) && link) { location.assign(link.href); return; }
      if (selected === 'auto') url.searchParams.delete('lang'); else url.searchParams.set('lang',selected);
      location.assign(url.href);
    };
  }
  window.U8Locale={t, ready, start, collect};
})();
