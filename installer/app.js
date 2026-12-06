import { identify, loadFirmware } from './flash.js';
import { exchange, ipFrom, usbProfiles, validCredentials } from './serial.js';

await U8Locale.start();
const t = U8Locale.t;
const $ = (id) => document.getElementById(id);
for (const kind of ['queue','photo']) {
  const url = 'assets/dashboard-' + kind + '-' + document.documentElement.lang + '.webp';
  $(kind+'-example').href = $(kind+'-screen').src = url;
}
const supported = window.isSecureContext && !!navigator.serial && !!crypto.subtle;
let flashSession,
  wifiPort,
  busy = false;
function status(stage, text, failed = false) {
  const box = $(stage + '-status');
  box.textContent = text;
  box.classList.toggle('error', failed);
}
function controls() {
  $('language').disabled = busy || !!flashSession;
  $('board-profile').disabled = busy || !!flashSession || $('confirm').open;
  $('unsupported').hidden = supported;
  $('pick-flash').disabled = !supported || busy || !!flashSession;
  $('install').disabled = !flashSession || busy;
  $('release').hidden = !flashSession;
  $('release').disabled = busy;
  $('pick-wifi').disabled = !supported || busy;
  $('read-wifi').hidden = $('network-settings').hidden = !wifiPort;
  $('read-wifi').disabled = busy || !wifiPort;
  $('save').disabled = busy || !wifiPort;
  $('ssid').disabled = $('password').disabled = busy || !wifiPort;
  $('flash-tab').disabled = $('wifi-tab').disabled = $('next').disabled = busy;
}
function reason(error) {
  if (error.name === 'NotFoundError') return t('Aucun port USB sélectionné.');
  if (error.name === 'NetworkError' || error.name === 'InvalidStateError') {
    return t('Port USB inaccessible. Fermez le moniteur série, rebranchez la carte et réessayez.');
  }
  if (error.name === 'SecurityError')
    return t('Accès série refusé. Ouvrez la page depuis le lanceur local dans Chrome ou Edge.');
  const checksumPrefix = 'Empreinte SHA-256 incorrecte pour ';
  if (error.message?.startsWith(checksumPrefix)) return t(checksumPrefix) + error.message.slice(checksumPrefix.length);
  return t(error.message || 'Échec de la liaison USB. Vérifiez le câble et le port choisi.');
}
async function operation(stage, fn) {
  if (busy) return;
  busy = true;
  controls();
  try {
    await fn();
  } catch (error) {
    status(stage, reason(error), true);
  } finally {
    busy = false;
    controls();
  }
}
function choosePort() {
  // Keep the chooser inside the click's user activation, before any async I/O.
  return navigator.serial.requestPort({ filters: [usbProfiles[profile()].filter] });
}
const profile = () => $('board-profile').value;
const available = await fetch('firmware/wroom32/manifest.json').then(response => response.ok ? response.json() : null).catch(() => null);
$('board-settings').hidden = !(available?.chip === 'ESP32' && available.parts?.length === 4);
function selectProfile() {
  if (busy || flashSession) return;
  for (const section of document.querySelectorAll('[data-board]')) {
    section.hidden = section.dataset.board !== profile();
    if (!section.hidden) {
      for (const source of section.querySelectorAll('[data-srcset]')) source.srcset = source.dataset.srcset;
      for (const image of section.querySelectorAll('[data-src]')) image.src = image.dataset.src;
    }
  }
  wifiPort = undefined; link(); $('password').value = $('ssid').value = '';
  $('progress').hidden = $('next').hidden = true;
  status('flash',t('Prêt à identifier la carte.'));
  status('wifi',t('Choisissez une carte pour lire sa configuration.'));
  controls();
}
$('board-profile').onchange = selectProfile;
async function release() {
  const session = flashSession;
  flashSession = undefined;
  if (!session) return true;
  try {
    return await session.close();
  } catch {
    return false;
  }
}
function showTab(name) {
  for (const stage of ['flash', 'wifi']) {
    const active = name === stage;
    $(stage + '-tab').setAttribute('aria-selected', String(active));
    $(stage + '-tab').tabIndex = active ? 0 : -1;
    $(stage + '-panel').hidden = !active;
  }
}
async function changeTab(stage) {
  if (busy) return;
  if (flashSession && stage === 'wifi') {
    await operation('flash', async () => {
      const restarted = await release();
      status(
        'flash',
        restarted ? t('Port libéré. Carte redémarrée.') : t('Port libéré. Appuyez sur RST pour démarrer la carte.')
      );
    });
  }
  if (stage === 'flash') {
    $('password').value = '';
  }
  showTab(stage);
}
for (const stage of ['flash', 'wifi']) {
  $(stage + '-tab').onclick = () => changeTab(stage);
  $(stage + '-tab').onkeydown = (event) => {
    const other = stage === 'flash' ? 'wifi' : 'flash';
    const target = { ArrowLeft: other, ArrowRight: other, Home: 'flash', End: 'wifi' }[event.key];
    if (!target) return;
    event.preventDefault();
    changeTab(target).then(() => $(target + '-tab').focus());
  };
}
$('pick-flash').onclick = () =>
  operation('flash', async () => {
    const port = await choosePort();
    wifiPort = undefined;
    $('password').value = '';
    $('open').hidden = $('next').hidden = $('progress').hidden = true;
    status('flash', t('Vérification des fichiers et identification de la carte…'));
    flashSession = await identify(port, await loadFirmware(profile()));
    status('flash', profile() === 'c6' ? t('ESP32-C6 identifié · flash de 16 Mo. Le firmware est prêt à être installé.')
      : t('ESP32 identifié · flash de 4 Mo. Le firmware est prêt à être installé.'));
  });
$('release').onclick = () =>
  operation('flash', async () => {
    const restarted = await release();
    status(
      'flash',
      restarted ? t('Port libéré. Carte redémarrée.') : t('Port libéré. Appuyez sur RST pour démarrer la carte.')
    );
  });
$('install').onclick = () => {
  if (!flashSession || busy) return;
  const migration = flashSession.migration || flashSession.willErase;
  $('migration').hidden = !migration;
  $('agree').checked = false;
  $('confirm-write').disabled = migration;
  $('data-message').textContent = flashSession.willErase
    ? t('L’ancien partitionnement doit être remplacé. L’installation effacera le contenu de cette carte. Sauvegardez votre ancien projet avant de continuer.')
    : migration
    ? t('Première installation sur un partitionnement différent. Les données existantes de la carte peuvent devenir inaccessibles. Sauvegardez-les avant de poursuivre.')
    : flashSession.addsPhotoStore ? t('La mise à jour conserve votre Wi-Fi et votre file, et ajoute 12 Mio pour recevoir les photos et documents.')
    : t('Les secteurs NVS et LittleFS sont conservés par cette écriture.');
  $('confirm').showModal();
};
$('agree').onchange = () => {
  $('confirm-write').disabled = !$('agree').checked;
};
$('cancel').onclick = () => $('confirm').close();
$('confirm-write').onclick = () => {
  if (!flashSession || busy || (flashSession.migration && !$('agree').checked)) return;
  $('confirm').close();
  operation('flash', async () => {
    const progress = $('progress');
    progress.value = 0;
    progress.hidden = false;
    try {
      await flashSession.write((file, sent, total) => {
        progress.value = Math.round(25 * (file + (total ? sent / total : 0)));
        status('flash', t('Écriture et vérification du segment ') + (file + 1) + t(' sur 4…'));
      });
    } finally {
      await release();
    }
    progress.value = 100;
    $('next').hidden = false;
    status(
      'flash',
      t('Installation vérifiée. Débranchez puis rebranchez la carte au PC sur la même prise USB-C, sans appuyer sur BOOT. Vous pouvez ensuite configurer le Wi-Fi.')
    );
  });
};
$('next').onclick = () => {
  changeTab('wifi');
  $('wifi-tab').focus();
};
function link(ip = '') {
  $('open').hidden = !ip;
  if (!ip) {
    $('open').removeAttribute('href');
    return;
  }
  $('open').href = 'http://' + ip + '/';
  $('open').textContent = t('Ouvrir le suivi · ') + ip;
}
function showNetwork(result) {
  const ip = ipFrom(result);
  link(ip);
  $('network-settings').open = !ip;
  if (typeof result.ssid === 'string') $('ssid').value = result.ssid;
  status(
    'wifi',
    ip
      ? t('La carte est déjà connectée. Ouvrez le suivi sans ressaisir la clé Wi-Fi.')
      : t('Firmware UPrint identifié. La carte ne signale aucune adresse IP. Relisez son état après quelques secondes ou configurez le Wi-Fi.')
  );
}
$('pick-wifi').onclick = () =>
  operation('wifi', async () => {
    wifiPort = undefined;
    link();
    $('password').value = $('ssid').value = '';
    const port = await choosePort();
    status('wifi', t('Lecture de l’état du firmware UPrint…'));
    const result = await exchange(port, undefined, profile());
    wifiPort = port;
    showNetwork(result);
  });
$('read-wifi').onclick = () =>
  operation('wifi', async () => {
    link();
    $('password').value = '';
    status('wifi', t('Lecture de l’état du réseau…'));
    showNetwork(await exchange(wifiPort, undefined, profile()));
  });
$('network').onsubmit = (event) => {
  event.preventDefault();
  if (!wifiPort || busy) return;
  operation('wifi', async () => {
    const ssid = $('ssid').value;
    let password = $('password').value;
    $('password').value = '';
    try {
      validCredentials(ssid, password);
      link();
      status('wifi', t('Association au Wi-Fi et attribution de l’adresse IP…'));
      const result = await exchange(wifiPort, { ssid, password }, profile());
      const ip = ipFrom(result);
      if (result.ssid !== ssid || !ip)
        throw new Error(
          t('La carte n’a pas confirmé le réseau et une adresse IPv4 valide. Relisez son état par USB.')
        );
      link(ip);
      $('network-settings').open = false;
      status('wifi', t('Connexion confirmée par la carte. Notez son adresse IP, puis suivez le schéma de branchement.'));
    } catch (error) {
      if (!Object.hasOwn(error, 'currentIp')) throw error;
      link(error.currentIp);
      const current = error.currentIp
        ? t('Le suivi est accessible avec la connexion actuelle de la carte.')
        : t('Pour vérifier si la carte a rejoint le réseau enregistré, utilisez « Relire l’état ».');
      status('wifi', t(error.message) + ' ' + current, true);
    } finally {
      password = '';
    }
  });
};
navigator.serial?.addEventListener('disconnect', (event) => {
  if (event.target === wifiPort) {
    wifiPort = undefined;
    $('password').value = '';
    controls();
  }
});
controls();
