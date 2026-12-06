# Transformer une imprimante Bluetooth UPrint U8 en imprimante Wi-Fi avec un ESP32

[Français](README.md) · [English](docs/guides/en.md) · [Español](docs/guides/es.md) · [Italiano](docs/guides/it.md) · [Deutsch](docs/guides/de.md) · [Nederlands](docs/guides/nl.md)

Imprimez sur la **UPrint U8 blanche, réf. 36368**, depuis le menu **Imprimer** de Windows ou d’un iPhone sur votre réseau local. La carte ESP32 reçoit les pages en Wi-Fi par IPP, les convertit en points noirs et les envoie à la U8 par Bluetooth Low Energy (BLE). Une fois configurée, elle fonctionne sans PC allumé. Prévoyez du papier thermique A4, une alimentation USB 5 V pour la carte et la batterie ou le chargeur de la U8. L’EAN du modèle essayé est **3584770741655**. [Fiche fabricant](https://www.uprint.fr/fr/produit/uprint-imprimante-thermique-a4-u8-blanc-48692.html)

| Carte | Port USB de configuration | Essais sur le matériel |
|---|---|---|
| **MuseLab nanoESP32-C6, 16 Mo** | `ESP32C6`, à droite avec les deux prises en bas | Impression sur papier confirmée. Sur une photo A4, la U8 a signalé la fin après 52 s, conversion comprise. [Essai et paramètres](docs/FLASHTOY-BLE.md#essai-comparatif-sur-la-passerelle) |
| **ESP32-WROOM-32 Atelier, 4 Mo, 30 broches, CH340** | Prise unique, au centre | Photo A4 envoyée en IPP direct et confirmée sur papier. File Windows installée et vérifiée avec le pilote Microsoft IPP. Grande page URF de 15,5 Mo contrôlée en aperçu. [Mesures des essais](docs/PROTOCOL.md#wroom-ipp) · [Repérage des boutons](installer/assets/esp32-wroom32.svg) |

![Installateur en français avec la UPrint U8, le sélecteur de carte réglé sur la NanoESP32-C6 et la photo de ses boutons BOOT et RST](docs/interface.png)

[Démarrage](#demarrage) · [Branchements](#branchement) · [Suivi et qualité Photo](#suivi) · [Windows, iPhone, Android](#impression-wifi) · [Boîtiers STL](#boitiers) · [Références par pays](#modeles) · [Reconstruction et tests](#tests)

<a id="demarrage"></a>

## Flasher la carte puis configurer le Wi-Fi

1. Sur le PC, ouvrez l’[installateur en français](https://drslid.github.io/UPrint_U8_36368_WiFi_Spooler/fr/) dans **Chrome ou Edge**. Pour travailler hors ligne, téléchargez le dépôt complet et extrayez-le. Avec Python 3 installé, double-cliquez sur `Lancer-installateur.cmd` sous Windows ou lancez `python3 tools/serve_installer.py` sur macOS ou Linux. Ouvrez l’adresse locale annoncée dans le terminal.
2. Sélectionnez votre modèle de carte dans l’installateur. Avec un câble USB de données, reliez le PC à la prise **ESP32C6** de la MuseLab, à la prise **MCU USB** de l’Elecrow ou à la **prise unique** de la WROOM-32 Atelier. L’imprimante reste à part pendant cette étape.
3. Pour entrer en mode flash, maintenez **BOOT** enfoncé, appuyez puis relâchez le bouton de réinitialisation et relâchez **BOOT**. Avec les prises en bas, la **MuseLab** porte BOOT à gauche et RST à droite. Sur l’**Elecrow** illustrée, REST est à gauche et BOOT à droite. Sur la **WROOM-32 Atelier** illustrée, EN est à gauche et BOOT à droite. [Photo MuseLab](https://github.com/wuxx/nanoESP32-C6/blob/master/doc/nanoESP32-C6.jpg) · [Photo Elecrow](https://ae01.alicdn.com/kf/S92bdf51936fe48b18b398dc2793c28c7S.jpg) · [Schéma WROOM-32 Atelier](installer/assets/esp32-wroom32.svg)
4. Dans **1. Installer le firmware**, cliquez sur **Choisir le port USB**. Vérifiez le modèle et la capacité détectés avant de confirmer l’installation. Laissez le câble branché jusqu’au message **Installation vérifiée**. Sur le C6, si l’installateur reconnaît la table de partitions précédente, il ajoute l’espace pour les documents en conservant le Wi-Fi et la file. Si l’installateur signale que les données existantes peuvent être effacées, lisez son avertissement avant de continuer.
5. **Débranchez puis rebranchez la carte au PC** sur la même prise USB, sans appuyer sur BOOT. Cliquez sur **Continuer vers le Wi-Fi** et choisissez de nouveau le port USB. Pour configurer une carte déjà programmée, vous pouvez ouvrir directement **2. Configurer le Wi-Fi**.
6. Après **Choisir le port USB**, regardez l’état de la carte. Si une adresse IP s’affiche, cliquez directement sur **Ouvrir le suivi**. Pour une première connexion, ou pour changer le réseau ou sa clé, ouvrez les réglages, saisissez le nom (SSID) et le mot de passe du réseau **2,4 GHz**, puis cliquez sur **Enregistrer le Wi-Fi**. La clé transite par USB. Quand la carte confirme son adresse IP, notez-la et suivez le schéma de branchement.

Si le port n’apparaît pas, vérifiez le câble de données et la prise utilisée, puis fermez le moniteur série. Les procédures de récupération figurent dans **Aide au branchement**.

**Si la première configuration avait fonctionné.** Actualisez l’installateur et choisissez le port dans **2. Configurer le Wi-Fi**. Utilisez **Relire l’état** pour vérifier si la carte a repris son Wi-Fi enregistré. Cette lecture fonctionne avec l’ancien firmware. Si l’enregistrement d’un réseau échoue à répétition, le nouveau firmware corrige un conflit avec la reconnexion automatique et distingue les échecs de recherche du réseau, d’authentification, d’attribution d’adresse et de stockage selon les informations de la carte. Avec la même table de partitions, le réseau mémorisé est conservé au flash. Si la nouvelle tentative échoue, la carte essaie de rejoindre son ancien réseau.

<a id="branchement"></a>

## Branchement après la configuration Wi-Fi

![Un chargeur USB alimente la prise CH343 du C6. Une liaison sans fil BLE relie le C6 à la UPrint U8, alimentée par sa batterie ou par son propre chargeur.](installer/assets/branchement.svg)

![La WROOM-32 utilise son unique prise USB pour le 5 V. La U8 utilise sa batterie ou son chargeur et reçoit les pages par Bluetooth.](installer/assets/branchement-wroom32.svg)

1. Une fois l’adresse IP confirmée, débranchez la carte du PC. Branchez une alimentation USB 5 V sur **CH343** pour le C6 ou sur la **prise unique** pour la WROOM-32 Atelier.
2. Chargez une feuille A4 thermique et allumez la U8 à proximité. Utilisez sa batterie ou branchez son propre chargeur. Si FlashToy est connecté à la U8, déconnectez-le pour libérer la connexion.
3. Ouvrez l’adresse de la carte depuis le réseau de la maison. Si plusieurs U8 sont présentes, choisissez le nom Bluetooth de la vôtre dans le suivi. Attendez que la U8 soit connectée avant d’envoyer la [mire d’une page](docs/windows/motif-a.pdf). Sur la feuille, vérifiez le trait de 20 mm et les deux carrés.

<a id="suivi"></a>

## Suivi sur le réseau de la maison

| File d’attente · exemple dans le suivi | Préparation d’une photo A4 |
|---|---|
| [![File avec ses commandes de pause et de reprise](installer/assets/dashboard-queue-fr.webp)](installer/assets/dashboard-queue-fr.webp) | [![Aperçu de la photo monochrome avant impression](installer/assets/dashboard-photo-fr.webp)](installer/assets/dashboard-photo-fr.webp) |

Dans **Appareils Bluetooth à proximité**, ouvrez le dernier relevé de la carte ou cliquez sur **Rechercher les appareils**. La liste donne l’adresse, la puissance du signal et la possibilité de connexion, y compris pour un appareil qui n’annonce aucun nom. La U8 choisie est identifiée lorsqu’elle figure dans le relevé. Une U8 déjà connectée peut ne plus annoncer sa présence. Son état de connexion figure en haut de la page.

Dans **Réglages Wi-Fi de la carte**, vous pouvez consulter le nom du réseau enregistré, sa protection, l’adresse IP actuelle, le canal et le signal. Pour changer de réseau ou de clé, modifiez les champs et enregistrez. La carte teste le réseau 2,4 GHz et demande une adresse IP avant de remplacer les réglages enregistrés. Une tentative infructueuse la ramène au réseau précédent. Après une réussite, rejoignez le nouveau réseau avec votre téléphone ou votre PC et ouvrez l’adresse locale indiquée dans le volet. L’installateur USB permet également de retrouver l’adresse de la carte.

Le suivi affiche la connexion Wi-Fi, l’imprimante BLE sélectionnée et la progression du travail en cours. Les travaux attendent en mémoire flash si la U8 est éteinte. Les documents reçus par IPP utilisent **PWG Raster** ou **Apple Raster (URF)**. Pour imprimer un PDF, une photo ou un document, ouvrez-le dans une application et choisissez **Imprimer**. Le système prépare les pages pour l’imprimante. Les anciens PDF stockés restent accessibles dans la file pour consultation de leur état ou suppression.

Dans **Qualité d’impression → Rendu par défaut**, choisissez **Document** pour du texte ou des dessins au trait, ou **Photo · dégradés plus fins** pour une photo. Ce choix s’applique quand l’application laisse la qualité à l’imprimante.

**Depuis Photos sur l’iPhone**, ouvrez l’image et choisissez **Partager → Imprimer → Imprimante → UPrint U8**. Pour obtenir des dégradés plus fins quand AirPrint demande la qualité normale, ouvrez d’abord le suivi de la carte dans Safari et cochez **Qualité d’impression → Toujours utiliser le mode Photo**. La carte applique ce tramage aux prochains documents réseau. Décochez l’option pour suivre à nouveau le choix de l’application. Les documents déjà en file gardent leur réglage.

**Depuis Safari ou le navigateur du PC**, ouvrez le suivi de la carte sur le Wi-Fi de la maison, puis **Imprimer une photo**. Choisissez l’image et le rendu **Photo · dégradés plus fins**. L’aperçu A4 montre les points qui seront envoyés à la U8. La loupe permet d’inspecter les détails à la résolution de l’imprimante.

Pour éclaircir un visage sombre, augmentez **Tons moyens (gamma)** au-dessus de 1. Pour renforcer les noirs, augmentez **Point noir**. Pour éclaircir les hautes lumières, diminuez **Point blanc**. Comparez l’aperçu à chaque réglage. **Réinitialiser les niveaux** rétablit les valeurs neutres. Touchez ensuite **Mettre la photo en file**. Le navigateur prépare une page monochrome d’environ 496 Kio, quelle que soit la taille du JPEG d’origine. Ces réglages s’appliquent à cette photo.

La passerelle annonce **300 ppp** à AirPrint et reçoit aussi les documents Apple Raster déjà préparés à 600 ppp. Les clients PWG peuvent demander **203, 300 ou 600 ppp**. La tête thermique imprime à **203 ppp**. Le mode Photo améliore le rendu des tons de gris à cette résolution.

La limite d’entrée porte sur les pages préparées par AirPrint ou Windows. Leur taille peut dépasser largement celle du JPEG d’origine. Pendant la réception, la carte prépare une version monochrome adaptée à la U8. Dans **File d’attente**, chaque travail indique son format d’origine, la taille reçue et la taille conservée. L’espace libre peut limiter davantage le document conservé, notamment lorsque plusieurs travaux attendent.

| Stockage de la passerelle | Document IPP entrant | Document conservé par travail |
|---|---:|---:|
| C6 N16, stockage étendu | 128 Mio | 11 Mio |
| WROOM-32 Atelier, 4 Mo | 128 Mio | 1 Mio |
| C6 avec l’ancienne table de partitions | 1 Mio | 1 Mio |

Le dépôt manuel du suivi accepte un fichier de commandes U8 A4 validé (`.raw`, `.prn` ou `.bin`), limité à **1 Mio** (1 048 576 octets). La passerelle transmet ses commandes telles quelles, quel que soit le réglage Photo.

Pour un document IPP de plusieurs pages, la passerelle vérifie le document entier, puis prépare et envoie les pages à tour de rôle. Elle réutilise les mêmes **470 291 octets** de stockage temporaire et attend la confirmation de la U8 avant la page suivante. La file accepte jusqu’à 12 travaux. Dès que la U8 confirme la dernière page, le document quitte la file et la carte libère son espace. En cas d’interruption ou de confirmation manquante, il reste disponible pour contrôle et relance.

### Comprendre un échec d’impression

- **Réception du document en cours** indique combien d’octets la carte a déjà reçus du téléphone ou du PC. Le travail obtient son numéro une fois le document entièrement reçu et validé. Après impression, Windows et AirPrint peuvent encore consulter le résultat des 12 dernières clôtures IPP jusqu’au redémarrage de la carte.
- **Mettre en pause** suspend les prochains départs. Le document en cours continue et les nouveaux documents peuvent être conservés. La carte mémorise la pause au redémarrage.
- **Arrêter l’envoi** interrompt la conversion ou les prochains blocs Bluetooth et suspend la file. Le bloc en cours et les données déjà reçues par la U8 peuvent encore faire avancer le papier. Quand le dernier bloc est engagé, seul le bouton d’alimentation de la U8 permet ici d’intervenir sur la machine.
- **Fin de page non confirmée** indique que la notification de fin attendue de la U8 a manqué. La file se met aussi en pause après un envoi interrompu. Vérifiez la feuille. Après un envoi partiel, éteignez puis rallumez la U8 avant de reprendre. Choisissez **Clore sans réimprimer** puis **Reprendre la file**. Une relance explicite recommence le document depuis le début.
- **Aperçu** affiche chaque page d’un document IPP raster conservé pendant que la passerelle est au repos. Il restitue les pixels monochromes dans le sens du papier. Le journal indique le mode de transfert utilisé et les notifications BLE reçues sur `FF01` et `FF03`.

Le tableau de bord affiche les **32 derniers événements** sur les deux cartes. **Télécharger le journal** enregistre jusqu’à **40 événements sur la WROOM-32** ou **80 sur le C6**, horodatés depuis le démarrage. Le port série à 115 200 bauds et `/api/debug/log` donnent accès au diagnostic.

Pour conserver une trace sur le PC pendant des redémarrages ou des essais de connexion, lancez la commande suivante avec l’adresse de votre carte. Arrêtez la capture avec **Ctrl+C**.

```powershell
python tools/suivre_diagnostic.py http://192.0.2.25 --output diagnostic-u8.txt
```

Le collecteur lit `/api/debug/events` depuis le réseau local et horodate les événements dans le fichier. Chaque démarrage a un identifiant. Le collecteur reprend après une coupure et signale les lignes déjà sorties de la mémoire circulaire. Les événements encore présents uniquement sur la carte sont perdus à son redémarrage.

<a id="impression-wifi"></a>

## Trouver l’imprimante en Wi-Fi

Pour mettre à jour une carte déjà configurée, utilisez **1. Installer le firmware**. Après **Installation vérifiée**, débranchez puis rebranchez la carte, BOOT relâché. La carte rejoint son Wi-Fi enregistré si la table précédente a été reconnue par l’installateur.

Connectez le PC ou le téléphone au même réseau local que la carte et ouvrez le sélecteur d’imprimante. Cherchez **UPrint U8**. Selon le système, le nom est suivi de six caractères propres à la carte. La découverte utilise Bonjour (mDNS/DNS-SD) et les clients peuvent ensuite interroger les capacités IPP de la file. Le suivi indique si la carte a publié son annonce. La présence dans chaque menu se vérifie depuis l’appareil concerné.

| Appareil | Où chercher | Comment lancer la recherche |
|---|---|---|
| Windows 11 | **Paramètres → Bluetooth et appareils → Imprimantes et scanners** | Cliquez sur **Ajouter un appareil** et laissez la recherche se terminer. Choisissez la U8 si Windows la propose. [Microsoft](https://support.microsoft.com/fr-fr/windows/hardware/printer/add-or-install-a-printer-in-windows) |
| iPhone | Dans **Photos** ou **Fichiers**, ouvrez **Partager → Imprimer** | Touchez **Imprimante** ou **Sélectionner une imprimante**. La carte publie le sous-type Bonjour `_universal._sub._ipp._tcp` recherché par les appareils Apple et annonce la réception URF. [Apple](https://support.apple.com/fr-fr/guide/deployment/dep3b4cf515/web) |
| Android | Dans une application avec **Imprimer**, ouvrez la liste des imprimantes | Ouvrez **Toutes les imprimantes** avec le service d’impression par défaut activé. La carte annonce ses formats dans `_ipp._tcp` et répond aux demandes de capacités. [Service d’impression Android](https://android.googlesource.com/platform/packages/services/BuiltInPrintService/+/refs/heads/main/src/com/android/bips/discovery/MdnsDiscovery.java) |

Un petit document envoyé depuis un iPhone a été confirmé sur papier avec le C6. Ce projet indépendant ne revendique aucune certification AirPrint ou Mopria. Le parcours du service d’impression Android sur un téléphone réel reste à vérifier.

Pour diagnostiquer une absence, vérifiez dans le suivi de la carte que l’annonce est active. Un réseau invité qui isole les appareils peut empêcher la découverte. Depuis un poste équipé de Bonjour, `dns-sd -B _ipp._tcp,_universal local.` vérifie l’annonce destinée au sélecteur Apple. Avec CUPS, exécutez `ipptool -tv ipp://192.0.2.25:631/ipp/print tests/ipp/etat.test` depuis la racine du dépôt en remplaçant l’adresse d’exemple par celle de la carte. [Test IPP](tests/ipp/etat.test)

Sous Windows 11, `powershell.exe -NoProfile -File .\tools\test_windows_discovery.ps1` observe séparément l’annonce DNS-SD et la détection du périphérique par le fournisseur d’imprimantes IPP de Windows. Le script interroge le système pendant 12 secondes. Le critère de réussite côté utilisateur reste l’apparition dans **Ajouter un appareil**. [Diagnostic Windows](tools/test_windows_discovery.ps1)

Pour le premier essai, ouvrez le [motif d’une page](docs/windows/motif-a.pdf) sur l’appareil connecté au Wi-Fi et choisissez la file **UPrint U8**. À la fin du transfert, le document disparaît de la file. Vérifiez la présence du trait et des deux carrés sur la feuille.

## Comparaison des essais matériels

- **WROOM-32 Atelier.** La photo A4 envoyée depuis Windows en IPP direct a été reçue en 16,3 s. Après environ 45,5 s de conversion et d’envoi en BLE, le tirage a été confirmé sur papier. Windows a également découvert et installé la file de la carte depuis **Ajouter un appareil**. Le **Microsoft IPP Class Driver** a préparé un JPEG d’environ 19,6 Mo. La WROOM a reçu le document et son aperçu A4 a été vérifié, file en pause. [Mesures des trois essais](docs/PROTOCOL.md#wroom-ipp)

- **Impression USB depuis Windows validée sur papier.** La file **U8** sur **USB001** utilise le pilote signé v1.2.5.0. Sur l’exemplaire `VID_5958&PID_0800`, l’utilisateur a confirmé la sortie du motif au trait et aux deux carrés. Pour reproduire cet essai, reliez la U8 directement au PC et choisissez la file **U8** et le format **A4[210*297mm]-203DPI**. [Petit motif PDF](docs/windows/motif-a.pdf) · [Relevé USB et procédure d’essai](docs/PROTOCOL.md)
- **AirPrint.** Un petit document envoyé depuis l’iPhone a été confirmé sur papier. Pour tester une grande photo, un client IPP a envoyé au C6 physique une page Apple Raster A4 à 600 ppp de **15 484 363 octets**. L’ancien firmware refusait cette taille. Le C6 a reçu la page en **88 secondes** et a conservé **1 896 974 octets** en mode Photo. L’aperçu produit sur la carte correspondait pixel pour pixel à la référence. Cet essai a utilisé la file en pause. L’impression de la photo d’origine depuis le menu **Imprimer** de l’iPhone reste à confirmer sur papier.
- **Photo depuis le suivi.** Sur WebKit en profil mobile, une photo JPEG de 4 032 × 3 024 pixels (19 612 283 octets) a produit une page de 507 462 octets. La NanoESP32-C6 a reçu le travail en dix secondes et son aperçu correspondait pixel pour pixel à la référence. Cet essai a utilisé la file en pause. Le rendu sur papier depuis le suivi sur iPhone et l’impression depuis Android restent à vérifier.
- **Photo depuis Windows.** Le pilote Microsoft IPP a envoyé le même JPEG de 12 mégapixels à la file Wi-Fi de la U8. Le C6 a reçu un PWG de 2 751 697 octets en 12 secondes et en a conservé 262 678. L’aperçu A4 a été vérifié sur la carte, file en pause.
- **Réception sur deux connexions.** Avec une première connexion TCP silencieuse, le C6 a répondu à une consultation IPP sur la seconde en 0,09 s. Dans les mêmes conditions, il a reçu une page URF de 2 263 862 octets à 300 ppp. Le suivi indiquait déjà les octets reçus avant l’apparition du travail. [Test de disponibilité IPP](tests/ipp/parallel_status.py)
- **Essai AirPrint sur le réseau de la maison.** Un envoi en qualité Photo à 300 ppp a produit une page URF de 5 674 830 octets. Pendant les 38 secondes de réception, le client a continué à interroger le C6 sur une seconde connexion. La U8 a confirmé la fin de page 57 secondes après la prise en charge du travail. Le travail avait alors disparu de la file, son fichier avait été supprimé et le client IPP pouvait toujours lire son état final.
- **Réglage des gris.** Une mire envoyée par WebKit mobile a donné 127 points noirs sur 256 pour un gris moyen avec les réglages neutres. Avec un point noir de 32, un point blanc de 224 et un gamma de 1,50, le même gris a donné 94 points noirs. La loupe et la page préparée par le C6 correspondaient aux points attendus.

<a id="boitiers"></a>

## Boîtier ESP32 à imprimer en 3D

L’archive réunit les quatre STL, les aperçus, les sources et la notice. [Télécharger les deux boîtiers (.zip)](installer/assets/boitiers-uprint-u8.zip)

| Carte | Aperçu | Pièces STL |
|---|---|---|
| MuseLab nanoESP32-C6 avec deux USB-C | [Vue du boîtier](cases/muselab-nanoesp32-c6-apercu.png) | [Fond C6](cases/STL/muselab-nanoesp32-c6-fond.stl) · [Couvercle C6](cases/STL/muselab-nanoesp32-c6-couvercle.stl) |
| Atelier ESP32-WROOM-32 à 30 broches | [Vue du boîtier](cases/atelier-esp32-wroom32-apercu.png) | [Fond WROOM](cases/STL/atelier-esp32-wroom32-fond.stl) · [Couvercle WROOM](cases/STL/atelier-esp32-wroom32-couvercle.stl) |

Chaque modèle se ferme avec quatre vis autotaraudeuses de 2,5 × 8 mm. Mesurez votre carte et la fiche USB avant de lancer l’impression 3D. Le tranchage des deux paires a été vérifié sur un profil Bambu Lab P1S. Le montage physique reste à essayer. Les cotes sont modifiables et les pièces sont distribuées sous CC BY 4.0. [Montage et cotes à vérifier](cases/LISEZMOI.md) · [Paramètres des cartes](cases/cartes.json) · [Source géométrique](cases/boitiers.py)

<a id="modeles"></a>

## Identifier la UPrint U8 selon le pays

La fiche française d’UPrint identifie la **U8 blanche** par la référence **36368** et l’EAN **3584770741655**. Les cinq catalogues régionaux LDLC ci-dessous utilisent la même fiche **PB00717575**. Digiline présente la UPrint U8 blanche à Malte sous sa propre référence **207712**. Ces liens permettent d’identifier le produit et de vérifier sa disponibilité sur place.

[France · UPrint](https://www.uprint.fr/fr/produit/uprint-imprimante-thermique-a4-u8-blanc-48692.html) · [Belgique · LDLC](https://www.ldlc.com/fr-be/fiche/PB00717575.html) · [Suisse · LDLC](https://www.ldlc.com/fr-ch/fiche/PB00717575.html) · [Luxembourg · LDLC](https://www.ldlc.com/fr-lu/fiche/PB00717575.html) · [Italie · LDLC](https://www.ldlc.com/it-it/scheda/PB00717575.html) · [Espagne · LDLC](https://www.ldlc.com/es-es/ficha/PB00717575.html) · [Malte · Digiline](https://digiline.mt/shop/computing/printers-scanners/printers/inkjet-printers/uprint-printer-portable-u8/)

<a id="tests"></a>

## Reconstruire et vérifier

Pour utiliser le flasheur sur PC, les fichiers précompilés sont dans `installer/firmware/`. Le manifeste donne les adresses de flash et les sommes SHA-256. Les segments de démarrage, de partitionnement, de sélection de l’application et de l’application sont écrits séparément.

Pour reconstruire le profil **C6 N16** avec Python 3.9+ et Arduino CLI 1.3.1, exécutez les commandes suivantes depuis la racine du dépôt.

```sh
python firmware/build.py --install
python firmware/package_installer.py
```

Le profil **ESP32-WROOM-32, 4 Mo** utilise une table de partitions qui garde la file et le fichier de page temporaire sur le même volume. Son pont CH340 fournit la liaison série. Les commandes suivantes préparent ses quatre segments dans `installer/firmware/wroom32/`.

```sh
python firmware/build.py --target wroom32 --build-dir .build-wroom
python firmware/package_installer.py --target wroom32 --build-dir .build-wroom
```

Les deux profils utilisent Arduino-ESP32 3.3.8, ArduinoJson 7.4.2 et NimBLE-Arduino 2.3.7. Le **C6 N16** utilise l’USB CDC natif. Sa table conserve toutes les partitions précédentes, dont les réglages NVS à `0x9000` et le premier LittleFS à `0x210000`. Elle ajoute une seconde partition LittleFS, `ippstore`, à `0x400000` dans les 12 Mio jusque-là inutilisés. Depuis la table précédente, l’installation préserve les réglages Wi-Fi et les travaux enregistrés. L’installateur vérifie les empreintes SHA-256 des quatre segments et les écrit sans effacement global.

Sur la carte physique, Windows a détecté le port USB Serial/JTAG natif. L’outil Espressif a confirmé un **ESP32-C6 révision 0.2 avec 16 Mo de flash** lors d’une lecture sans écriture. [Relevé matériel](docs/PROTOCOL.md)

Le client CUPS `ipptool` a exercé le serveur HTTP/IPP et le stockage du firmware sur boucle locale avec un vrai PWG A4 et les deux modes HTTP, longueur fixe et transfert par blocs. Les tests de la file couvrent la récupération après redémarrage, la limite de taille, les écritures interrompues et la protection contre un renvoi involontaire. Les tests raster comparent également les pages natives obtenues en PWG et en URF. [Contrôles du service](tests/ipp/etat.test) · [Cycle de travail PWG](tests/ipp/cycle.test) · [Conversion raster](tests/raster)

**Windows sur le réseau de la maison.** Windows 11 a découvert **UPrint U8** avec le suffixe de la carte et installé le **Microsoft IPP Class Driver**. Une mire imprimée depuis le navigateur est arrivée au C6 sous forme d’un document PWG de trois pages (628 006 octets). Après correction du stockage temporaire, la passerelle a transmis ce même document en 2 min 04 s. La U8 a confirmé séparément la fin de chacune des trois pages. Le menu **Ctrl + P** utilise la file Wi-Fi. On peut aussi retrouver cette file avec **Windows + R** puis `shell:PrintersFolder`. [Essais du protocole U8](docs/PROTOCOL.md)

Le test C++17 `tests/wifi/provision.cpp` exécute le gestionnaire Wi-Fi du firmware avec une radio et un stockage simulés. Il vérifie notamment la reconfiguration pendant une connexion, le changement de clé et le retour au réseau enregistré après un échec.

Avec Node.js 20 ou ultérieur et Chrome installé, exécutez `npm ci` puis `npm test` dans `installer/tests` pour l’installateur et dans `tests/browser` pour la page embarquée. Les tests emploient des ports série et des réponses HTTP simulés. Le test `python tests/test_payloads.py` vérifie le comparateur de deux exports USB. Les trois documents de test Windows sont dans `docs/windows/`. Le propriétaire de la carte a confirmé le fonctionnement du flash par USB avec la version précédente.

L’installateur reprend l’organisation des projets ZiGate et LYWSD02. La photo de l’imprimante provient d’UPrint / Lama France, celle de la carte de MuseLab. Les notices des composants du flasheur sont fournies avec le projet. [ZiGate](https://github.com/drslid/zigate-zigbee2mqtt-home-assistant) · [LYWSD02 BLE Dashboard](https://github.com/drslid/LYWSD02_BLE_Dashboard) · [NanoESP32-C6 MuseLab](https://github.com/wuxx/nanoESP32-C6) · [UPrint 36368](https://www.uprint.fr/fr/produit/uprint-imprimante-thermique-a4-u8-blanc-48692.html) · [Licences](installer/licenses)
