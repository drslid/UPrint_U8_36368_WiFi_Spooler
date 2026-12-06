# UPrint U8 36368 · Relevés USB et BLE

La passerelle reçoit les documents par IPP sur le Wi-Fi de la maison, convertit leurs pages raster en commandes U8 et les transmet par BLE. Le motif A a été vérifié sur papier en USB puis en BLE avec le PC comme émetteur. Après un premier essai C6 au dessin incorrect, des photos A4 ont été confirmées sur papier avec le C6 puis avec le WROOM-32.

## Liaison BLE utilisée par la passerelle

Le 6 décembre 2026, un PC Windows a détecté à proximité une seule annonce nommée `U8_…_LE`, s’y est connecté et a découvert les services GATT suivants. Le nom figurait dans l’annonce, qui n’énumérait aucun UUID de service. Les propriétés ci-dessous proviennent de la connexion à la U8.

| Service | Écriture avec ou sans réponse | Notifications |
|---|---|---|
| `18F0` | `2AF1` | `2AF0` |
| `FF00` | `FF02` | `FF01`, `FF03` |
| `e7810a71-73ae-499d-8c15-faa9aef0c3f2` | `bef8d6c9-9c21-4c9e-b632-bd58c1009f9f` | Même caractéristique |
| `49535343-fe7d-4ae5-8fa9-9fafd205e455` | `49535343-8841-43f4-a8d4-ecbe34729bb3` (les deux modes) et `49535343-aca3-481c-91ec-d85e28a60318` (avec réponse) | `49535343-1e4d-4bd9-ba61-23c647249616` et `49535343-aca3-481c-91ec-d85e28a60318` |

Dans l’APK officiel FlashToy 1.1.8, les profils U8 sélectionnent le langage YPL et le service Feasycom `49535343…`. L’examen statique explique comment l’application prépare ses pages. Une deuxième voie d’impression sur cet exemplaire a été établie sur papier en utilisant le format du pilote Windows. [Analyse de FlashToy](FLASHTOY-BLE.md)

**Essai du motif A par BLE seul.** Depuis le PC, le client s’est connecté à la U8 identifiée par son nom d’annonce, s’est abonné à `FF01` et `FF03`, puis a envoyé les 470 291 octets du motif sur `FF02` en écritures GATT avec réponse. L’essai utilisait des blocs de 180 octets, une pause de 4 ms entre écritures et un MTU négocié de 500. Le transfert a duré 109,1 secondes. La U8 a notifié notamment `01 08` et `02 64 00` sur `FF03`, puis `4F 4B` (« OK ») et `AA` sur `FF01`. L’utilisateur a confirmé le trait et les deux carrés sur la feuille. L’empreinte SHA-256 du flux est `febdd96a6495dc11156735f63d4ea22dea2382b8abcccecd8bcd42a45037ec7f`.

Le firmware des deux cartes utilise le service FF00, avec des blocs limités par le MTU négocié. Il journalise la fin du transfert, attend la confirmation de la U8 avant de passer à la page suivante et demande une relance explicite après une interruption. Pour reproduire le test depuis le réseau, ouvrir le motif A, sélectionner une page A4 dans le menu **Imprimer**, observer les octets dans le suivi de la carte, puis vérifier le papier. [Motif A](windows/motif-a.pdf) · [Coexistence Wi-Fi et BLE sur ESP32-C6](https://docs.espressif.com/projects/esp-idf/en/stable/esp32c6/api-guides/coexist.html)

**Vérification du firmware sur banc.** Deux soumissions IPP du motif A produites avec CUPS 2.4.1 ont traversé le serveur, la file persistante restaurée après réouverture et le convertisseur du firmware. Le PWG était envoyé en HTTP avec longueur fixe, l’URF en transfert par blocs. Les données remises à la sortie GATT simulée étaient identiques, octet pour octet, au flux validé sur papier. À MTU 247 le banc a compté 2 613 écritures, à MTU 23 il en a compté 23 515. Une perte d’acquittement au deuxième bloc a laissé le travail interrompu avec 180 octets confirmés. Un autre essai a vérifié qu’une ancienne notification de fin ne suffit pas à lancer la page suivante.

### Diagnostic de la connexion GATT sur le C6

**Travail Windows nº 3 du 6 décembre 2026.** La U8 a répondu à la tentative de connexion en 595 ms après son redémarrage. Le C6 a reçu un PWG de 2 505 octets et converti une page. Les 470 291 octets envoyés sur `FF02` ont tous été acquittés en 104,252 s. Le firmware installé (`1384b8b`) a attendu 2,519 s après le dernier bloc sans observer la notification finale `AA`. L’utilisateur a vu la feuille avancer et reculer et de nombreux petits carrés apparaître.

Le document enregistré en LittleFS a ensuite été lu sans impression. Son SHA-256 est `e68588c716cfc2db3364d1b9c594a640da0f522b83d63502b81359a6697dc38b`. La reconstruction avec cette version du convertisseur donne un flux natif de SHA-256 `6b32f7acb52d162a29189983ac649876c6ee76eeb7cddff8c349be3912537c20`. Après lecture indépendante avec libcups et mise à l’échelle dans la géométrie native, les 1 616 × 2 328 pixels correspondent exactement à cette reconstruction.

| Forme | Travail nº 3, x/y et dimensions en pixels | Témoin imprimé depuis le PC |
|---|---|---|
| Trait | (193, 252), 154 × 8 | (200, 240), 160 × 8 |
| Carré gauche | (193, 299), 15 × 15 | (200, 288), 16 × 16 |
| Carré droit | (239, 299), 15 × 15 | (248, 288), 16 × 16 |

Ce sont les trois seules formes noires du document converti. Les écarts de placement et de taille n’expliquent pas les marques répétées sur la feuille. Les acquittements GATT établissent la réception des blocs. Le comportement de la U8 pendant leur interprétation reste à caractériser.

**Vérification du firmware de contrôle, sans impression.** Sur la carte mise à jour, la file est restée en pause après redémarrage. Le document nº 3 est resté dans l’historique. La page d’aperçu servie par le C6 reproduit les 1 682 pixels noirs du rendu reconstruit avec l’ancienne version. Les cas d’arrêt avant le premier bloc, pendant une écriture et entre deux pages ont été exercés avec le worker BLE réel relié à un périphérique simulé.

Avec le premier firmware BLE, la carte a détecté la U8 sur batterie et a ouvert la connexion. Le message répété « Service BLE FF00 de la U8 indisponible » couvrait aussi les échecs de recherche des descripteurs et d’activation des notifications. Le relevé Windows de cette U8 affichait les caractéristiques dans l’ordre `FF01`, `FF02`, `FF03`. L’ancien firmware les recherchait individuellement dans l’ordre `FF01`, `FF03`, `FF02`.

NimBLE-Arduino 2.3.7 utilise la caractéristique suivante dans son cache pour borner la recherche de chaque descripteur. Un essai avec les fonctions de cette version et un périphérique simulé a reproduit la plage inversée pour le descripteur de `FF03`. Le firmware découvre désormais tout le service dans l’ordre des handles avant d’activer les notifications. En cas d’échec, le journal indique l’étape atteinte. Le champ `printer.lastGatt` de `/api/state` conserve le résultat de la dernière découverte, le nombre de services et les handles de `FF01`, `FF02` et `FF03`. Un handle à zéro indique une caractéristique qui n’a pas été découverte.

**Contrôle sur le C6 et la U8 sur batterie.** Après installation du correctif GATT, le C6 a établi la liaison en 4,074 secondes. Son journal a confirmé cinq services et trois caractéristiques sous `FF00`, avec les handles `0010` pour `FF01`, `0013` pour `FF02` et `0015` pour `FF03` (hexadécimal). Les deux abonnements ont abouti.

Après débranchement du C6, le nom sélectionné et la candidate détectée étaient identiques à l’écran, mais l’ancienne comparaison utilisait tous les octets de l’annonce pour retrouver le nom enregistré. La découverte reconnaît le nom complet avant un éventuel terminateur nul. Le champ `printer.matchedNameBytes` indique la longueur du champ reçu pour une candidate correspondante.

Après validation du canal d’impression, le C6 mémorise l’adresse BLE stable de la U8 et son type. Au prochain démarrage il tente de joindre cette adresse directement. Si elle ne répond pas, la recherche par nom reprend. Dans `/api/state`, `printer.connectionSource` et `printer.lastAddressResult` permettent de suivre la tentative directe. `printer.scan` décrit la dernière fenêtre de recherche et indique combien d’appareils et de noms commençant par U8 ont été vus.

Pour migrer une carte qui avait uniquement mémorisé le nom, on peut lui fournir une fois l’adresse déjà mesurée sur **son propre exemplaire**. Le suivi accepte un `POST /api/printer` avec les paramètres `name`, `address` (six octets hexadécimaux séparés par des deux-points) et `addressType` (`public` ou `static`). Le choix explicite survit au redémarrage. Le firmware enregistre séparément le dernier pair dont il a vérifié le service et les deux abonnements. Le suffixe du nom Bluetooth ne suffit pas à reconstruire cette adresse.

**Relevé de la panne intermittente sur matériel.** Sept tentatives vers l’adresse publique utilisée lors de l’impression réussie depuis Windows se sont terminées au bout de 5 002 à 5 003 ms avec `BLE_HS_ETIMEOUT` (13). Les huit scans actifs achevés pendant cette capture ont reçu entre 24 et 29 appareils par scan. Aucun n’annonçait de nom commençant par U8 ni d’UUID de service FF00. Les six scans effectués avec l’adresse renseignée ne l’ont jamais reçue. Après redémarrage du C6, le premier essai a repris l’adresse enregistrée. Pendant ce relevé, la recherche des services GATT et l’envoi d’une page n’ont jamais commencé. Le motif d’absence de l’annonce de la U8 reste à déterminer.

<a id="wroom-ipp"></a>

## Essais IPP sur la WROOM-32 Atelier de 4 Mo

| Document A4 | Réception sur le Wi-Fi | Résultat observé |
|---|---|---|
| Photo de 2 263 862 octets envoyée depuis un PC Windows en IPP direct | 16,3 s | Après la réception, la conversion et l’envoi en BLE ont pris environ 45,5 s. L’utilisateur a confirmé la photo sur papier. |
| Grande page Apple Raster (URF) à 600 ppp, 15 484 363 octets | 95,6 s | Le travail conservé occupait 215 436 octets. L’aperçu était identique pixel par pixel à la référence. La file a ensuite été reprise sans imprimer cette page. |
| Photo JPEG d’environ 19,6 Mo envoyée via la file installée sous Windows | Le pilote a envoyé 2 751 697 octets de PWG Raster. | La WROOM a conservé 129 193 octets. L’aperçu A4 a été vérifié avec la file en pause. Aucune deuxième feuille n’a été imprimée. |

Windows a découvert le service de la WROOM sur le réseau. La file a été installée depuis **Paramètres → Imprimantes et scanners → Ajouter un appareil**. La commande PowerShell `Get-Printer` a confirmé l’utilisation du **Microsoft IPP Class Driver**. Les durées du tableau correspondent aux documents et à l’installation essayée.

## État du matériel

| Élément | Information disponible | Contrôle restant |
|---|---|---|
| UPrint U8 blanche | Référence fabricant **36368**, EAN **3584770741655**. Support papier A4, 210 × 297 mm. | Relever la géométrie effectivement imprimée à taille réelle. |
| Identification Windows | L’identifiant d’impression mesuré, `USBPRINT\U8803E`, correspond à l’entrée **U8** de `Printer.inf`. Le pilote signé v1.2.5.0 a imprimé le motif A sur la file **U8**, port **USB001**. | Relever la version du pilote pour chaque capture comparative. |
| Résolution | Le profil U8 et le rendu Windows utilisent 203 × 203 dpi et une trame A4 portrait de 1 616 × 2 328 points. | Mesurer les marges et l’échelle sur papier. |
| Commandes | Le pilote émet une image monochrome de 202 octets par ligne. L’encodeur portable reproduit quatre rendus du pilote, octet pour octet. | Comparer ce flux aux transferts USB et identifier les réponses d’état. |

**Relevé de la carte sur ce PC, 5 décembre 2026.** Windows expose le port USB Serial/JTAG natif Espressif sous `VID_303A&PID_1001`. Via ce port, la commande de lecture `flash_id` d’esptool 4.8.1 a identifié un **ESP32-C6 révision 0.2**, avec **16 Mo** de flash (JEDEC `68 40 18`). La commande a redémarré la carte sans écrire dans sa mémoire flash.

**Branchement direct de l’imprimante au PC.** Au premier relevé, le 5 décembre 2026 à 22 h 17, Windows affichait uniquement la file IPP de la passerelle Wi-Fi. Le relevé suivant a identifié le parent USB **YXWL A80** associé à `usbprint.inf`, son enfant `USBPRINT\U8803E` associé à `prnms013.inf` et le port d’impression local **USB001**.

| Descripteur ou caractéristique de la connexion | Relevé sur cet exemplaire |
|---|---|
| Fabricant et produit USB | `YXWL` et `YXWL A80` |
| VID, PID et révision du périphérique | `5958:0800`, `REV_0200` |
| Version et vitesse USB | USB 1.1, pleine vitesse, 12 Mbit/s |
| Configuration et interface | Configuration 1, interface 0, réglage alternatif 0 |
| Classe, sous-classe et protocole d’interface | `07/01/02`, imprimante USB bidirectionnelle |
| Bulk OUT, hôte vers U8 | Endpoint `0x01`, paquet maximal de 64 octets |
| Bulk IN, U8 vers hôte | Endpoint `0x81`, paquet maximal de 64 octets |

Deux lectures de l’identifiant IEEE 1284 ont donné `MDL:U8`, `CMD:XPP,XL`, `CLS:Printer` et `DES:Printer`, avec un champ `MFG` vide. Ces valeurs sont déclarées par l’imprimante. Au moment du relevé, le port USB001 existait et aucune file Windows ne lui était encore affectée.

Les adresses des endpoints proviennent des descripteurs USB. Une capture du trafic d’impression permettra de vérifier le découpage des transferts et les réponses d’état de la U8. [Classe USB Printer, USB-IF](https://www.usb.org/sites/default/files/usbprint11a021811.pdf#page=16)

**Essai papier du 5 décembre 2026 à 23 h 14.** Windows a associé le pilote **U8 1.2.5.0** au port **USB001**. Depuis le PC, un seul exemplaire du motif A a été dessiné via GDI avec le format du pilote `A4[210*297mm]-203DPI`. Le travail n° 4 a quitté la file et l’utilisateur a confirmé sur la feuille la présence du trait et des deux carrés. Le motif prévoit un trait de 20 mm et deux carrés de 2 mm. Leurs dimensions sur papier n’ont pas encore été mesurées. Cet essai a utilisé le câble direct PC → U8.

<a id="hote-usb"></a>

### Relier la U8 par câble

**Avec le matériel identifié, le chemin filaire vérifié sur papier est PC Windows → câble USB de données → U8.** Allumer la U8 chargée, la brancher au PC et imprimer le motif A sur la file locale **U8** avec le pilote 1.2.5.0. Pour un montage autonome, il faut un hôte capable d’énumérer l’interface imprimante et d’envoyer des transferts Bulk à 12 Mbit/s. [Procédure et motif de test](#1-identifier-la-u8-sous-windows) · [Spécification USB Printer Class](https://www.usb.org/sites/default/files/usbprint11a021811.pdf)

**NanoESP32-C6 N16 MuseLab.** Le schéma v1.0 relie les données de **J4** au pont **CH343P** (USB vers UART) et celles de **J5** aux GPIO12/13 du C6 (D−/D+). Le bloc USB Serial/JTAG du C6 est un périphérique à fonction fixe. Les deux prises attendent donc un hôte de l’autre côté du câble. Un adaptateur OTG USB-C, un hub alimenté ou la modification du réglage « CDC on boot » ne fournissent pas de contrôleur hôte sur cette carte. [Schéma du concepteur MuseLab](https://github.com/wuxx/nanoESP32-C6/blob/f07cde186cbd51cb4aefa63f37abeebd3e80b47f/hardware/nanoESP32C6.pdf) · [CH343, WCH](https://www.wch-ic.com/downloads/CH343DS1_PDF.html) · [Contrôleur C6, Espressif](https://docs.espressif.com/projects/esp-idf/en/stable/esp32c6/api-guides/usb-serial-jtag-console.html)

**Variante vendue sur Elecrow.** La fiche Maker go, SKU `CQY240820E8`, annonce le module `ESP32-C6-WROOM-1-N16` avec 16 Mo de flash. Sur son visuel, antenne en haut et connecteurs en bas, la prise gauche est **CH343 USB** et la droite **MCU USB**. La photo du dos porte **QSZNTEC / ESP32-DevKit-C6**. Ces marquages confirment les rôles de données des prises. Le câblage d’alimentation de cette révision reste à établir par son propre schéma. [Fiche Elecrow](https://www.elecrow.com/esp32-c6-n16-devkit-esp32-c6-16mb-flash-esp32-wifi-bluetooth-internet-of-things-esp-development-board-core-board.html) · [Ports annotés par le vendeur](https://ae01.alicdn.com/kf/S92bdf51936fe48b18b398dc2793c28c7S.jpg)

**Hôte émulé sur GPIO.** Les projets ouverts `esp32_usb_soft_host` et `ESP32-USB-Soft-Host` visent les claviers, souris et autres HID **basse vitesse**, 1,5 Mbit/s. USB réserve les transferts Bulk aux vitesses supérieures. La U8 mesurée exige précisément deux endpoints Bulk de 64 octets. L’autre projet `Pico-PIO-USB` atteint la pleine vitesse grâce aux machines PIO des RP2040/RP2350. Aucune de ces implémentations ne fournit le transport requis sur le C6 seul. [Implémentation GPIO ESP32](https://github.com/sdima1357/esp32_usb_soft_host) · [Port Arduino et cibles](https://github.com/tobozo/ESP32-USB-Soft-Host/blob/98367f714d9f802f9f03c4eeed080443dc3b95e0/ReadMe.md) · [USB 2.0, § 5.8](https://www.usb.org/document-library/usb-20-specification) · [Pico-PIO-USB](https://github.com/sekigon-gonnoc/Pico-PIO-USB)

#### Si un module hôte MAX3421E est déjà disponible

Le montage est **Nano C6 → SPI → MAX3421E → câble de données USB-A/USB-C → U8**. Le MAX3421E prend en charge les transactions hôtes à 12 Mbit/s. Le sketch de banc utilise le pilote MAX3421E de TinyUSB, filtre `5958:0800`, vérifie l’interface 0, alternative 0, `07/01/02`, puis ouvre les endpoints `01` et `81`. Il attend une commande avant d’envoyer une page. [Contrôleur Analog Devices](https://www.analog.com/en/products/max3421e.html) · [Sonde du dépôt](../firmware/U8HostProbe/U8HostProbe.ino)

1. Hors tension, relier GPIO18 à **CS**, GPIO19 à **MOSI**, GPIO20 à **MISO**, GPIO21 à **SCK** et GPIO22 à **IRQ**. Relier les masses et utiliser la logique **3,3 V**. Sur le FeatherWing Adafruit 5858 câblé par fils, les entrées **3V** (logique) et **USB** (alimentation 5 V du convertisseur via diode) ont des fonctions distinctes. La pastille **5V** au centre commande l’activation du convertisseur. Son circuit USB-A comporte un fusible réarmable de 500 mA. Pour une première énumération, utiliser la U8 préalablement chargée. [Schéma Adafruit](https://github.com/adafruit/Adafruit-USB-Host-FeatherWing-PCB/blob/7011deb5316121374db87580ad3b03f22d8f676d/Adafruit%20USB%20Host%20FeatherWing.sch) · [Brochage](https://learn.adafruit.com/adafruit-usb-host-featherwing-with-max3421e/pinouts) · [Alimentation et fusible](https://www.adafruit.com/product/5858)
2. Sur une carte de banc équipée du module, installer la sonde compilée ci-dessous. Ouvrir le moniteur série du C6 à 115 200 bauds, brancher la U8 au **port USB-A du module**, puis l’allumer. Attendre la ligne confirmant `5958:0800`, `07/01/02` et les deux endpoints. Cette étape vérifie le bus sans envoyer de document.
3. Charger une feuille A4. Pour demander un seul motif, saisir **TEST**, puis Entrée. La sonde doit confirmer **470 291 octets**. Vérifier le trait et les deux carrés sur la feuille. En cas d’interruption, la sonde indique les octets confirmés et exige une reconnexion avant un nouvel essai manuel. L’intégration du transport filaire à la file Wi-Fi et l’essai sur une U8 réelle restent à réaliser.

Compilation depuis la racine du dépôt, avec Arduino CLI 1.3.1, le cœur Arduino-ESP32 3.3.8 et la bibliothèque Adafruit TinyUSB 3.8.1 installés :

```sh
arduino-cli lib install "Adafruit TinyUSB Library@3.8.1"
arduino-cli compile --fqbn "esp32:esp32:esp32c6:CDCOnBoot=cdc,FlashSize=16M,PartitionScheme=no_ota" --library firmware/driver firmware/U8HostProbe
```

La compilation du sketch du dépôt a été reproduite pour le C6 N16, avec 303 792 octets de programme et 22 232 octets de variables globales. La sonde et l’application réseau de l’installateur sont deux programmes distincts. [Adafruit TinyUSB 3.8.1](https://github.com/adafruit/Adafruit_TinyUSB_Arduino/tree/3.8.1)

#### Si une carte ESP32-S3 à port hôte est déjà disponible

L’ESP32-S3 dispose d’un contrôleur OTG pleine vitesse avec transferts Bulk. L’exemple libre `usb_host_lib` d’ESP-IDF 5.5.4 énumère l’appareil et affiche ses descripteurs. Une carte S3 à deux prises USB-C peut avoir un câblage VBUS différent selon sa révision. La **ESP32-S3-USB-OTG** d’Espressif possède une sortie dédiée **USB HOST** de type A femelle, limitée à **5 V / 500 mA**, et une prise Micro-USB de programmation par UART. [API hôte ESP-IDF 5.5.4](https://docs.espressif.com/projects/esp-idf/en/v5.5.4/esp32s3/api-reference/peripherals/usb_host.html) · [Exemple d’énumération](https://github.com/espressif/esp-idf/blob/v5.5.4/examples/peripherals/usb/host/usb_host_lib/README.md) · [Carte et sélection du VBUS](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s3/esp32-s3-usb-otg/user_guide.html#usb-host-interface-power-options)

**Essai d’énumération sur cette carte S3 précise.** La recette suivante a été compilée avec Arduino-ESP32 3.3.8, sans accès à une carte S3. Elle utilise l’exemple `EspUsbHostDeviceInfo` d’EspUsbHost 2.11.1. [Exemple et révision compilés](https://github.com/tanakamasayuki/EspUsbHost/tree/64d4c696645c376534041a188f6c0eeee71078e8/examples/Info/EspUsbHostDeviceInfo)

1. Sélectionner la carte **ESP32-S3-USB-OTG**, mode **USB-OTG**, avec la console sur le pont UART. Dans `setup()` de l’exemple, ajouter `usbHostEnable(true);` puis `usbHostPower(USB_HOST_POWER_VBUS);` juste avant `usb.begin()`. Ces fonctions de la variante orientent D−/D+ vers la prise hôte et activent son alimentation limitée en courant. La compilation pour `esp32:esp32:esp32s3usbotg:USBMode=default` a produit 499 111 octets de programme et 35 468 octets de variables globales. [Fonctions de la variante 3.3.8](https://github.com/espressif/arduino-esp32/blob/3.3.8/variants/esp32s3usbotg/variant.cpp)
2. En mode d’alimentation externe documenté par Espressif, laisser le commutateur batterie de la **carte S3** sur **OFF**, alimenter sa prise mâle **USB DEV** en 5 V et utiliser sa prise **Micro-USB UART** pour installer l’exemple et lire la console à 115 200 bauds. Relier la prise femelle **USB HOST** à la U8 chargée et allumée par un câble de données USB-A/USB-C. [Modes d’alimentation de la carte S3](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32s3/esp32-s3-usb-otg/user_guide.html#usb-host-interface-power-options)
3. Attendre la liste des descripteurs et rechercher `5958:0800`, une interface `07/01/02` et les deux endpoints Bulk de 64 octets. L’exemple affiche périodiquement les informations des périphériques. Il ne soumet aucune page.

Pour un essai d’impression S3, le transport doit revendiquer l’interface 0, alternative 0, envoyer le PRN natif sur Bulk OUT et contrôler le statut **et la longueur réellement transférée** avant le bloc suivant. Le firmware IPP du C6 fournit déjà une conversion des pages raster vers ce PRN. Le projet ouvert `ESP32-S3-PrintServer` documente le même principe de transport USB Printer Class sur une HP LaserJet P2015. Son essai concerne cette HP. La qualification de la U8 passe par l’énumération puis par le motif A sur papier. [Serveur S3 et imprimante testée par son auteur](https://github.com/WARMW00D/ESP32-S3-PrintServer/tree/a08ae8471f544674274d60ccd842d775896b04a0)

### Alimentation et disponibilité

Sur son exemplaire, l’utilisateur rapporte que la U8 reçoit de l’alimentation lorsqu’elle est reliée au port de flash du C6 et que l’autre port du C6 est alimenté. Le courant fourni, l’énumération USB et un transfert d’impression restent à mesurer.

Pour garder l’interface accessible en continu, alimenter le C6 par l’entrée USB prévue sur sa carte. Sur le schéma MuseLab, les deux VBUS rejoignent le même réseau `5V_USB`, puis un fusible et le régulateur 3,3 V. Les résistances CC de 5,1 kΩ vont à la masse sur les deux prises. Ce circuit reçoit l’alimentation du C6. Le schéma ne spécifie aucune sortie hôte dimensionnée pour la U8. La présence de 5 V sur une prise ne détermine ni le rôle des données ni le courant disponible pour l’imprimante. [Schéma électrique MuseLab](https://github.com/wuxx/nanoESP32-C6/blob/master/hardware/nanoESP32C6.pdf)

La notice de la U8 donne une entrée nominale de **5 V / 2 A**, décrit son accumulateur et indique un arrêt automatique après **20 minutes d’inactivité**. Elle ne garantit pas la disponibilité permanente de l’imprimante lorsqu’un câble reste branché. Sur l’exemplaire, relever la durée avant arrêt, la visibilité Windows et l’état du voyant après une période d’inactivité de plus de 20 minutes. Vérifier si une intervention sur le bouton est nécessaire pour le travail suivant. Dans un futur montage embarqué, la capacité du port hôte à fournir VBUS et le comportement de charge de la U8 devront être vérifiés ensemble. [Notice U8, pages imprimées 1, 2, 3 et 6](https://cdn.shopify.com/s/files/1/0771/1984/8732/files/U8-fayu.pdf?v=1759997841)

### Pilote USB Windows vérifié

Le support FlashLabel inclut la U8 dans sa liste de modèles. Le paquet examiné hors ligne est `A4-Windows-Driver-Latest_Ver1.2.5.0.exe`, SHA-256 `D567D4D90864BFAF4890E87F2094C96B81046F47C862BE38F443BE7FE8DD50D6`. Windows a reconnu une signature valide de **Xiamen Print Future Technology Co.,Ltd.** pour l’installateur et le catalogue `a80.cat`. Le champ `DriverVer` de `Printer.inf` donne le 29 avril 2026 et la version 1.2.5.0. Pour une autre version, relever de nouveau son empreinte et son identifiant compatible. [Pilote USB Windows FlashLabel](https://help.flashlabel.com/support/solutions/articles/150000146791-install-driver-on-windows-via-usb-cable) · [Notice U8 FlashLabel](https://help.flashlabel.com/support/solutions/articles/150000212250-u8-instruction-manual)

## 1. Identifier la U8 sous Windows

1. Débrancher la U8. Laisser les autres périphériques dans leur état actuel. Démarrer PowerShell depuis la racine du dépôt et exécuter `.\docs\windows\releve-usb.ps1`. À la première invite, valider avec **Entrée**.
2. Maintenir trois secondes le bouton rond sur le dessus pour allumer la U8, puis relier sa prise USB-C latérale directement au PC avec un câble USB de **données**. Attendre la fin de la détection Windows et valider la deuxième invite. Le script liste uniquement les nouveaux nœuds USB et USBPRINT, leurs identifiants matériels et leur pilote.
3. Relever les quatre chiffres hexadécimaux de `VID_…` et de `PID_…`, le nom affiché, l’état et l’identifiant `USBPRINT\…` du nœud d’impression s’il existe. La suite du chemin d’instance peut identifier l’exemplaire et se conserve en local.
4. Autre accès possible dans le **Gestionnaire de périphériques**. Choisir **Affichage → Périphériques par connexion**, repérer le nœud qui apparaît au branchement, puis **Propriétés → Détails → Numéros d’identification du matériel**. Examiner le parent USB et l’enfant d’impression.
5. Le voyant vert fixe indique le fonctionnement normal, le vert clignotant lentement indique la charge appareil allumé. Le rouge fixe peut indiquer la charge appareil éteint, un capot ouvert ou une absence de papier. Si seul le voyant de charge change, essayer un câble de données éprouvé et un autre port du PC. Si seule la classe USB apparaît, relever son état et ses identifiants avant de poursuivre avec le pilote.

## 2. Vérifier le pilote avec un petit motif

1. Dans **Paramètres → Imprimantes et scanners**, repérer la file correspondant à la U8. Si elle manque, utiliser le téléchargement de l’article FlashLabel ci-dessus, vérifier l’éditeur dans **Propriétés → Signatures numériques**, puis suivre l’assistant pour le modèle **U8**. Si les identifiants diffèrent de l’entrée de l’INF, les consigner avant de choisir un pilote.
2. Dans PowerShell, `Get-Printer | Format-Table Name,DriverName,PortName` associe la file installée au pilote et au port. Consigner aussi la version Windows, la version du pilote et le type de papier thermique chargé.
3. Ouvrir le [motif A](windows/motif-a.pdf) avec un lecteur PDF Windows. Choisir la **U8**, une copie, A4 portrait, **taille réelle / 100 %** et le papier réellement chargé. Le motif tient en haut de la feuille. Une impression peut néanmoins faire avancer une page entière.
4. Vérifier sur le papier le trait horizontal de 20 mm et les deux carrés de 2 mm. Noter la longueur du trait, l’orientation et le sens d’avance. Si le papier reste blanc, contrôler le sens du papier thermique et la file sélectionnée. Ne poursuivre la capture d’impression qu’après une sortie papier identifiable.

## 3. Capturer l’USB avec Wireshark et USBPcap

1. Installer Wireshark avec le composant **USBPcap** sur le PC de test et redémarrer si l’installateur le demande. Depuis la liste des interfaces Wireshark, ouvrir les options de l’interface USBPcap et repérer le concentrateur racine de la U8 dans **Attached USB Devices**. [Guide officiel USBPcap](https://desowin.org/usbpcap/tour.html) · [Capture USB sous Windows](https://wiki.wireshark.org/CaptureSetup/USB/)
2. Débrancher la U8. Sélectionner la capture des périphériques nouvellement connectés sur ce concentrateur. Démarrer la capture et rebrancher la U8 seule afin d’inclure ses descripteurs. Relever le bus et l’adresse attribuée au périphérique identifié par son VID/PID. Un rebranchement peut changer cette adresse.
3. Attendre le repos, imprimer **une seule copie** du motif A avec les réglages précédents, attendre la fin du mouvement du papier et arrêter la capture. Noter le résultat papier et les heures de soumission et d’arrêt. Refaire une acquisition A, puis une acquisition du [motif B](windows/motif-b.pdf), avec les mêmes réglages. Seul le carré de gauche se décale de 1 mm dans le motif B.
4. Filtrer la vue, par exemple `usb.bus_id == 1 && usb.device_address == 5`, en remplaçant **les deux valeurs** par celles de la capture. Relever les endpoints et le sens de chaque transfert réellement utilisé. Isoler les données OUT du travail, puis les réponses et les interrogations d’état dans une liste distincte. Pour une requête et sa complétion, retenir une seule occurrence des octets transportés. [Champs USB de Wireshark](https://www.wireshark.org/docs/dfref/u/usb.html)
5. Conserver les originaux dans le dossier local `captures/`, ignoré par Git. Pour préparer un extrait, sélectionner **Fichier → Exporter les paquets spécifiés → Affichés** avec le filtre de la U8 actif. Vérifier l’extrait avant de le partager. Un fichier filtré peut encore contenir le document imprimé et le numéro de série USB de la U8.

## 4. Vérifier le format et la sortie papier

### Flux A4 issu du pilote U8

Quatre rendus GDI ont été dirigés vers des fichiers locaux avec `DOCINFOW.lpszOutput` et le pilote U8 v1.2.5.0. Les deux rendus du motif A sont identiques. Déplacer un carré de 1 mm dans le motif B change 32 octets répartis sur 16 lignes. Un quatrième rendu de 18 pixels individuels, dont les quatre coins, établit l’ordre des lignes, des octets et des bits pour ce profil.

| Octets depuis le début du fichier | Contenu observé |
|---|---|
| 0 à 19 | Préfixe `10 FF F1 03 1F 90 01 D2 10 FF 10 00 02 1F 80 01 10 1F 11 51` |
| 20 à 27 | `1D 76 30 00 CA 00 18 09` encapsule 202 octets par ligne et 2 328 lignes |
| 28 à 470 283 | Image en noir et blanc, 1 pour un point noir. Le premier bit de poids fort représente le point en bas à droite de la page source. |
| 470 284 à 470 290 | Fin de page et de travail `1B 4A 80 10 FF F1 45` |

L’[encodeur A4 en C++](../firmware/driver/u8_a4.h) lit une ligne à la fois et l’écrit vers une destination fournie par l’appelant. Son tampon de ligne occupe 202 octets. L’[outil de conversion](../tools/u8_encode_a4.cpp) prend une image PBM binaire (`P4`) de 1 616 × 2 328 pixels dans le sens de lecture et produit un fichier U8 de 470 291 octets. Sous Linux ou WSL, depuis la racine du dépôt :

```sh
c++ -std=c++17 -O2 tools/u8_encode_a4.cpp -o u8_encode_a4
./u8_encode_a4 page.pbm page.prn
python3 tests/test_u8_raster.py
```

Le test compare les empreintes des fichiers produits à celles du pilote Windows. L’encodeur compile aussi pour le processeur RISC-V du C6. Ce contrôle porte sur le profil monochrome portrait testé. Chaque PRN de 470 291 octets tient dans la limite de 1 Mio du dépôt brut de la passerelle BLE. Le convertisseur intégré accepte les pages A4 monochromes et en niveaux de gris annoncées par le service IPP.

### Comparer aux échanges sur le câble

Dans les détails des paquets, copier en hexadécimal le champ contenant la charge utile USB OUT de chaque transfert pertinent. Enregistrer une ligne par transfert dans l’ordre des trames, sans adresses, en-têtes ou colonnes ASCII. Utiliser des noms distincts, par exemple `captures/motif-a-1.hex`, `captures/motif-a-2.hex` et `captures/motif-b.hex`. Consigner les numéros de trame et les réponses dans une fiche de séance pour pouvoir retrouver chaque octet.

| Étape | Observation et critère de réussite |
|---|---|
| Deux impressions du motif A | Comparer les octets dans l’ordre. Distinguer les parties fixes et variables, puis localiser l’initialisation, les requêtes d’état et la fin du travail. |
| Motifs A et B | Localiser les lignes affectées par le carré déplacé. Évaluer longueur de ligne, ordre des bits, compression et orientation avec les deux sorties papier. |
| Petit motif via la passerelle | Sur le transport choisi et qualifié, soumettre une seule copie. Consigner le nombre de travaux Windows ou de transferts, la longueur du trait, la position des carrés et l’empreinte du fichier. |
| A4, après réussite du petit motif | Imprimer la [mire A4](windows/controle-a4.pdf). Mesurer la règle de 100 mm, les graduations latérales extrêmes et les marges haut/bas, vérifier la flèche et le repère de fin. |
| Câble débranché pendant l’envoi | Observer la file et le papier avant toute relance manuelle. « Transmis » décrit la livraison au transport. « Imprimé » nécessite un retour de la U8 dont la signification est confirmée. |

Noter date, architecture de l’hôte, version du firmware ou du pilote, VID/PID, classe et interface USB, adresses des endpoints, vitesse USB négociée, papier, mise à l’échelle, fichier et SHA-256, numéros de trame et résultat papier. `Get-FileHash .\docs\windows\motif-a.pdf` donne l’empreinte du motif A. Les essais simulés de l’interface et de la file sont consignés dans le [README en français](../README.fr.md). Ils sont indépendants de la validation de la U8 sur papier.
