# FlashToy Android et liaison BLE de la UPrint U8

Sur l’exemplaire UPrint U8 36368 essayé, **le flux du pilote Windows envoyé sur `FF02` a imprimé le motif attendu**. L’application FlashToy fournit un second point de comparaison. Ses profils U8 utilisent le langage YPL et désignent deux autres caractéristiques BLE pour écrire et recevoir des notifications.

## Essai physique depuis Windows

Le 6 décembre 2026, le PC a envoyé les 470 291 octets du fichier PRN du motif A sur `FF00/FF02`, en écritures GATT avec réponse de 180 octets au maximum, espacées de 4 ms. Le transfert a duré 109,1 s. Le PC a reçu des notifications `OK` et `AA` sur `FF01`. L’utilisateur a confirmé sur papier « Le trait et les deux carrés sont imprimés ». Les dimensions du motif restent à mesurer. Ce résultat porte sur cette imprimante, ce document et cet envoi depuis Windows. [Relevé des services GATT et du pilote USB](PROTOCOL.md)

## Essai comparatif sur la passerelle

Le C6 a reçu deux fois le même PWG A4 de 154 776 octets contenant la photo de la U8. Le premier essai, avec réponses ATT, s’est arrêté à 445 320 octets après 110,5 s de transfert radio. La photo était entière sur la feuille et les données manquantes correspondaient au blanc final et aux commandes de fin. Le signal mesuré à la connexion était de −94 dBm.

Pour le deuxième essai, la U8 a annoncé des blocs de 100 octets et accordé des crédits sur `FF03`. La passerelle a transmis le flux A4 complet de 470 291 octets par écritures sans réponse sur `FF02` en 44,6 s. Le signal de fin `AA` est arrivé sur `FF01` 0,5 s après le dernier bloc. Le travail a pris 51,8 s, dont 6,6 s de conversion en mode Photo. Le signal mesuré à la connexion était de −75 dBm. Ces temps décrivent ces deux essais dans leurs conditions radio respectives.

Dans le gestionnaire de flux du SDK FlashToy, `01 nn` accorde des crédits d’écriture et `02 lo hi` annonce la taille maximale des blocs. Le C6 active ce mode lorsque la liaison courante fournit les deux indications et que `FF02` accepte les écritures sans réponse. Il attend un signal de fin pour chaque page. En l’absence de ces capacités, il utilise les écritures ATT avec réponse.

## Application examinée

Le QR Android de la notice FlashLabel U8 mène à la page de téléchargement de l’éditeur. Une seconde lecture du téléchargement a donné la même empreinte que l’APK analysé le 6 décembre 2026. [Notice U8](https://help.flashlabel.com/support/solutions/articles/150000212250-u8-instruction-manual) · [Page Android du QR](https://pro.flashlabel.com/resource/flashtoy/page/downloadPage/zhPage.html) · [APK sur le serveur de l’éditeur](https://download.flashlabel.net/flashtoy/FlashToy.apk)

| Élément | Valeur |
|---|---|
| Application | `com.flashlabel.toy`, version `1.1.8`, build `121` |
| APK | 311 182 050 octets, SHA-256 `72bbf0281b18961113227a7b9ddb86dd5f72febc61a5a06bcc9d574a822ffbd9` |
| Bibliothèque étudiée | `lib/arm64-v8a/libapp.so`, SHA-256 `53ca29dc6e40464de0db612b3f2e6f37224965c92ad75076069b7af32409c496` |

L’examen statique du code Flutter compilé pour ARM64 donne les repères ci-dessous. Les adresses correspondent à cette empreinte de la bibliothèque. [Outil d’analyse Blutter](https://github.com/worawit/blutter)

## Profils et canal BLE

Les constructeurs `PrinterInfoTemplateU8.template` (`0xae9b3c`) et `PrinterInfoTemplateU8KNAON.template` (`0xae993c`) déclarent chacun un seul langage, **YPL**, et deux transports, Bluetooth classique et BLE. Tous deux reconnaissent le nom Bluetooth par l’expression `^U8_.*`. Le profil générique fournit leurs caractéristiques BLE par défaut.

| Rôle | UUID | Repère dans la bibliothèque |
|---|---|---|
| Écriture vers l’imprimante | `49535343-8841-43f4-a8d4-ecbe34729bb3` | `bleWriteCharacteristic`, `0x942b60–0x942ba4` |
| Notifications vers l’application | `49535343-1e4d-4bd9-ba61-23c647249616` | `bleNotifyCharacteristic`, `0x942b00–0x942b44` |

Le relevé GATT sur la U8 retrouve ces deux caractéristiques dans le service `49535343-fe7d-4ae5-8fa9-9fafd205e455`. Le connecteur BLE de FlashToy cherche les caractéristiques du profil après découverte des services. Il détecte aussi, séparément, un contrôle de flux optionnel sur `FF00` avec `FF01`, `FF02` et `FF03` (`0xde75e4`). Le choix effectif de l’application sur cet exemplaire demanderait une capture de sa session. [Relevé GATT de la U8](PROTOCOL.md)

## Commandes YPL repérées

Le constructeur YPL démarre en version 1. Le décodeur peut actualiser cette version à partir d’une trame reçue. Le tableau décrit le comportement de la bibliothèque. La version utilisée par l’imprimante de l’essai reste à relever.

| Opération | Résultat de l’analyse |
|---|---|
| Demande d’état | `getPrinterStatus_CMD` (`0x138b1f0`) construit une requête de groupe `05`, commande `0B`, sans données. En version 1, la trame recalculée est `1A 01 05 00 05 0B 01 00 00 2D 54 73 5C A1`. |
| Intégrité de la trame | Le CRC du corps utilise le polynôme réfléchi `EDB88320`, la valeur initiale `CA896ADE` et le XOR final `FFFFFFFF`. Les quatre octets du résultat sont ajoutés en ordre petit-boutiste (`0xafb378`, `0xbffcfc`). |
| Réponse d’état | La réponse directe fournit un octet d’indicateurs. Le parseur distingue notamment impression en cours, capot ouvert, absence de papier, sous-tension et surchauffe (`0xc014d4`). |
| Image thermique en v1 | Par ligne, la bibliothèque choisit le préfixe `18` hexadécimal et un encodage Dymo si la ligne comprimée est plus courte. Sinon elle émet `16` hexadécimal, suivi des pixels monochromes compactés (`0x137e9d4–0x137eb70`). |
| Image thermique en v2/v3 | La bibliothèque compresse le raster avec zlib, fenêtre de 10 bits, puis émet des blocs de données comprimées de 1 024 octets au maximum, sous la commande `05/1B` (`0x137ec54–0x137ee44`). |
| Début et fin du travail | Le chemin thermique YPL appelle successivement le réglage du type de papier, la densité, le début d’impression (`05/19`) et le positionnement initial (`05/36`). Après l’image viennent la fin d’avance papier (`05/37`) et la fin d’impression (`05/1A`). Les options et réponses conditionnent la poursuite du travail (`0xd6ebb4`, `0xd4c4d4`). |

La trame d’état est un vecteur de contrôle calculé hors ligne. Une capture FlashToy pendant une impression permettrait de documenter la version YPL, le découpage GATT et les réponses de l’appareil au cours d’un même travail.
