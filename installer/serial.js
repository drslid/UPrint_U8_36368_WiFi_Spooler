const encoder = new TextEncoder();
export const usbFilter = { usbVendorId: 0x303a, usbProductId: 0x1001 };
export const usbProfiles = {
  c6:{filter:usbFilter,signature:'uprint-u8-c6'},
  wroom32:{filter:{usbVendorId:0x1a86,usbProductId:0x7523},signature:'uprint-u8-esp32'}
};

// Only these local messages can reach the UI. A serial console can echo either credential.
const advice = new Map([
  [
    'wifi_not_found',
    'Le réseau n’a pas été détecté. Vérifiez le nom du réseau, la portée et l’activation du Wi-Fi 2,4 GHz sur la box.'
  ],
  [
    'wifi_auth_failed',
    'L’authentification Wi-Fi a échoué. Vérifiez la clé saisie et le mode de sécurité du réseau sur la box.'
  ],
  [
    'wifi_dhcp_timeout',
    'La carte a rejoint le point d’accès, mais n’a pas reçu d’adresse IP à temps. Vérifiez que le serveur DHCP de la box est actif et dispose d’adresses libres.'
  ],
  [
    'wifi_assoc_timeout',
    'L’association au point d’accès a dépassé le délai. Vérifiez la portée et les réglages du Wi-Fi 2,4 GHz sur la box.'
  ],
  [
    'wifi_start_failed',
    'La carte n’a pas pu démarrer la connexion Wi-Fi. Redémarrez la carte puis réessayez.'
  ],
  [
    'storage_unavailable',
    'La carte ne peut pas utiliser son stockage de réglages Wi-Fi. Redémarrez-la puis réessayez.'
  ],
  [
    'save_failed',
    'La connexion Wi-Fi a abouti, mais l’enregistrement des réglages sur la carte a échoué. Vérifiez le stockage de la carte.'
  ],
  ['busy', 'Une configuration Wi-Fi est déjà en cours. Attendez la fin de la tentative avant de réessayer.'],
  ['invalid_ssid', 'Le nom du réseau a été refusé. Saisissez un nom de 1 à 32 octets.'],
  [
    'invalid_password',
    'Le format de la clé a été refusé. Saisissez 8 à 63 octets ou 64 caractères hexadécimaux. Un réseau ouvert utilise une clé vide.'
  ],
  ['invalid_request', 'La carte n’a pas pu lire la commande USB. Rebranchez-la puis relisez son état.'],
  [
    'unsupported_operation',
    'La carte ne reconnaît pas cette commande. Vérifiez que le firmware et l’installateur sont compatibles.'
  ]
]);
const legacyReasons = new Map([
  ['Trame série illisible.', advice.get('invalid_request')],
  ['Identifiant de requête invalide.', advice.get('invalid_request')],
  ['Opération inconnue.', advice.get('unsupported_operation')],
  ['Configuration Wi-Fi déjà en cours.', advice.get('busy')],
  ['Stockage des réglages Wi-Fi indisponible.', advice.get('storage_unavailable')],
  [
    'SSID ou mot de passe de longueur invalide.',
    'La longueur du nom de réseau ou de la clé a été refusée. Vérifiez les deux champs.'
  ],
  ['Mot de passe Wi-Fi invalide.', advice.get('invalid_password')],
  ['Impossible de lancer la connexion Wi-Fi.', advice.get('wifi_start_failed')],
  ['Impossible de mémoriser le réseau Wi-Fi.', advice.get('save_failed')],
  [
    'Connexion Wi-Fi impossible. Vérifiez le réseau 2,4 GHz et le mot de passe.',
    'La carte n’a pas confirmé la connexion dans le délai prévu. Ce firmware ne précise pas la cause. Vérifiez le Wi-Fi 2,4 GHz, la clé et le DHCP de la box.'
  ]
]);
function refusal(message) {
  const reason = advice.get(message.code) || legacyReasons.get(message.error);
  const error = new Error(reason || 'La carte a refusé la demande sans motif reconnu.');
  error.name = 'FirmwareRefusal';
  return error;
}

function requestId() {
  return Array.from(crypto.getRandomValues(new Uint8Array(8)), (b) => b.toString(16).padStart(2, '0')).join(
    ''
  );
}
export function validCredentials(ssid, password) {
  const length = encoder.encode(ssid).length;
  if (!length || length > 32 || /[\u0000-\u001f\u007f]/.test(ssid)) {
    throw new Error('Le nom du réseau doit contenir entre 1 et 32 octets, sans caractère de contrôle.');
  }
  const keyLength = encoder.encode(password).length;
  if (
    password &&
    (password.includes('\0') || !((keyLength >= 8 && keyLength <= 63) || /^[\da-f]{64}$/i.test(password)))
  ) {
    throw new Error(
      'Saisissez 8 à 63 octets ou une clé hexadécimale de 64 caractères. Pour un réseau ouvert, laissez le mot de passe vide.'
    );
  }
}
export function ipFrom(result) {
  if (result.connected !== true || typeof result.ip !== 'string') return '';
  const fields = result.ip.split('.');
  if (
    fields.length !== 4 ||
    fields.some((n) => !/^(?:0|[1-9]\d{0,2})$/.test(n) || Number(n) > 255) ||
    Number(fields[0]) === 0 ||
    Number(fields[0]) >= 224
  )
    return '';
  return result.ip;
}

export async function exchange(port, credentials, profile = 'c6') {
  const signature = usbProfiles[profile].signature;
  if (credentials) validCredentials(credentials.ssid, credentials.password);
  await port.open({ baudRate: 115200, flowControl: 'none' });
  let reader,
    writer,
    reading,
    pending,
    ended = false;
  const receive = (line) => {
    if (!pending || !line.startsWith('U8 ')) return;
    let message;
    try {
      message = JSON.parse(line.slice(3));
    } catch {
      return;
    }
    if (!message || message.id !== pending.id) return;
    if (message.device !== signature || typeof message.ok !== 'boolean') {
      pending.reject(
        new Error('Réponse non reconnue. Installez d’abord le firmware UPrint sur cette carte.')
      );
    } else if (!message.ok) {
      pending.reject(refusal(message));
    } else pending.resolve(message);
  };
  const pump = async () => {
    const decoder = new TextDecoder();
    let tail = '';
    try {
      for (;;) {
        const { done, value } = await reader.read();
        if (done) break;
        const lines = (tail + decoder.decode(value, { stream: true })).split('\n');
        tail = lines.pop().slice(-2048);
        for (const line of lines) if (line.length <= 2048) receive(line);
      }
    } catch {
      /* Disconnection also ends the current command. */
    }
    ended = true;
    pending?.reject(new Error('Liaison USB interrompue. Rebranchez la carte et choisissez son port.'));
  };
  async function send(op, data, timeout) {
    if (ended) throw new Error('Port USB fermé. Rebranchez la carte.');
    const id = requestId();
    let timer;
    try {
      return await new Promise((resolve, reject) => {
        pending = { id, resolve, reject };
        timer = setTimeout(
          () => reject(new DOMException('La carte ne répond pas.', 'TimeoutError')),
          timeout
        );
        writer
          .write(encoder.encode('U8 ' + JSON.stringify({ op, id, ...data }) + '\n'))
          .catch(() => reject(new Error('Écriture USB impossible. Rebranchez la carte.')));
      });
    } finally {
      clearTimeout(timer);
      pending = undefined;
    }
  }
  try {
    // Application mode. Do not run the DTR/RTS download sequence used by esptool.
    await port.setSignals({ dataTerminalReady: false, requestToSend: false });
    reader = port.readable.getReader();
    writer = port.writable.getWriter();
    reading = pump();
    for (let attempt = 0; attempt < 8; attempt++) {
      let status;
      try {
        status = await send('status', {}, 2600);
      } catch (error) {
        if (error.name !== 'TimeoutError') throw error;
        if (attempt === 7)
          throw new Error('Le firmware UPrint ne répond pas. Appuyez sur RST ou installez-le à l’étape 1.');
        continue;
      }
      if (!credentials) return status;
      // Only this signature + fresh transaction ID authorizes sending the form to this port.
      try {
        return await send('wifi', credentials, 32000);
      } catch (error) {
        if (error.name !== 'FirmwareRefusal' && error.name !== 'TimeoutError') throw error;
        const failure =
          error.name === 'FirmwareRefusal' ? error : new Error('La carte n’a pas confirmé la demande Wi-Fi.');
        // A rejected change may restore the old profile. Reading status does not start another association.
        failure.currentIp = '';
        try {
          failure.currentIp = ipFrom(await send('status', {}, 2600));
        } catch {
          /* Preserve the original diagnosis if the USB link has gone away. */
        }
        throw failure;
      }
    }
  } finally {
    if (reader) {
      await reader.cancel().catch(() => {});
      await reading;
      reader.releaseLock();
    }
    if (writer) {
      await writer.abort().catch(() => {});
      writer.releaseLock();
    }
    await port.close().catch(() => {});
  }
}
