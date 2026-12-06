# Profil ESP32-DevKitC WROOM-32, flash 4 Mio

Le profil `wroom32` cible le processeur Xtensa ESP32 classique, une flash DIO à 40 MHz et une carte sans PSRAM. Le port série passe par le pont USB-UART. Le protocole de configuration Wi-Fi accepte les mêmes commandes que le C6 à 115200 bauds et répond avec `device=uprint-u8-esp32`. L'adresse mDNS et l'UUID IPP proviennent de l'identité matérielle de la carte. Sur le WROOM-32 équipé du pont CH340, une photo A4 envoyée depuis Windows en IPP a été confirmée sur papier. [Mesures des essais](../../docs/PROTOCOL.md#wroom-ipp).

## Préserver l'installation actuelle

Choisir exclusivement le port du CH340 identifié sur la seconde carte. Les commandes suivantes supposent esptool 5 et COM11. Dans PowerShell, définir `$tool` avec le chemin de `esptool.exe`.

```powershell
& $tool --chip esp32 --port COM11 flash-id
& $tool --chip esp32 --port COM11 get-security-info
& $tool --chip esp32 --port COM11 read-flash 0 0x400000 original-4M.bin
& $tool --chip esp32 --port COM11 verify-flash 0 original-4M.bin
Get-FileHash original-4M.bin -Algorithm SHA256
```

Le fichier de sauvegarde intégrale doit faire 4 194 304 octets. Il peut contenir des identifiants Wi-Fi et reste privé. Conserver son empreinte et la sortie réussie de la vérification. Pour un ESP32 classique dont la ROM ne supporte pas `get-security-info`, vérifier les eFuses en lecture seule avec `espefuse --chip esp32 --port COM11 summary`. Un démarrage sécurisé, une flash chiffrée, une taille différente ou une identification incertaine requièrent un plan propre à cette carte.

Examiner la table d'origine à l'offset `0x8000` avant tout remplacement. La table fournie est identique à la table Arduino no_ota 4M du SDK. La NVS est à `0x9000` sur `0x5000` octets, otadata à `0xe000` sur `0x2000`, app0 à `0x10000` sur `0x200000`, LittleFS à `0x210000` sur `0x1e0000`, coredump à `0x3f0000` sur `0x10000`. Si l'ancien agencement diffère, les emplacements du programme peuvent recouvrir d'anciennes données. Une sauvegarde complète permet un retour à l'ancienne installation. Les données applicatives de l'ancien système nécessitent leur propre migration.

## Écriture par segments

Depuis le répertoire du bundle et après vérification des empreintes du manifeste, l'installation complète écrit le chargeur, la table, la sélection de démarrage et le programme. Elle laisse les plages de la nouvelle NVS et du nouveau LittleFS hors de ces écritures.

```powershell
& $tool --chip esp32 --port COM11 --baud 460800 write-flash --flash-mode dio --flash-freq 40m --flash-size 4MB 0x1000 U8Spooler.ino.bootloader.bin 0x8000 U8Spooler.ino.partitions.bin 0xe000 boot_app0.bin 0x10000 U8Spooler.ino.bin
```

Pour mettre à jour une carte qui possède déjà ce chargeur compatible, cette même table et ce même slot actif, l'application seule suffit.

```powershell
& $tool --chip esp32 --port COM11 --baud 460800 write-flash 0x10000 U8Spooler.ino.bin
```

Le binaire fusionné généré par Arduino couvre 4 Mio et contient du remplissage. Le bundle distribue uniquement les segments utiles. Le firmware peut initialiser un LittleFS vierge rempli de `0xff`. Un volume existant illisible suspend l'accès à la file et exige une décision de récupération ou de migration. La restauration intégrale de la sauvegarde remplace toutes les données depuis sa création.

## Capacité du profil

Le service IPP accepte jusqu'à 128 Mio de source et reçoit les rasters progressivement. Une page photo A4 dense est réduite pendant la réception en un PWG à 203 ppp. Les points natifs de l'aperçu et du papier gardent les mêmes niveaux et le même tramage. La limite du document conservé est de 1 Mio sur le volume de 1,875 Mio, avec un budget séparé pour le rendu de 470 291 octets et sa marge. Les documents courts peuvent conserver leurs gris. Les dépôts simultanés partagent la capacité de stockage. Un document multipage peut dépasser la limite de stockage même si sa source respecte la limite de réception.

Pour reproduire la compilation sans écrire sur une carte puis générer le bundle :

```powershell
python firmware/build.py --target wroom32 --cli $arduinoCli --build-dir .build-wroom
python firmware/package_installer.py --target wroom32 --build-dir .build-wroom --esptool-dir wroom32-release
```
