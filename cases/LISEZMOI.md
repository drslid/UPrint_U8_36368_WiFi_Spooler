# Boîtiers de la passerelle UPrint U8

Imprimer le fond et le couvercle portant le même nom. Chaque couvercle représente une imprimante thermique et porte l’inscription « drslid » sous le dessin. Les pièces utilisent quatre vis autotaraudeuses pour plastique de **2,5 × 8 mm**, à tête de diamètre maximal 5 mm. Les vis prennent dans des colonnettes du boîtier, sans traverser la carte.

| Carte | Dimensions extérieures fermées | Ouvertures avant | Simulation d’une paire |
|---|---|---|---|
| MuseLab nanoESP32-C6, deux USB-C | 42,5 × 57,4 × 19,3 mm | Deux passages de 13 mm | 43 min 44 s, 19,25 g |
| Atelier ESP32-WROOM-32, 30 broches, 4 Mo, CH340C | 43 × 56,6 × 19,3 mm | Un passage central de 15 mm | 44 min 01 s, 19,64 g |

### Avant la première impression

Mesurer le circuit imprimé seul, depuis le bord avant côté USB jusqu’au bord arrière, puis sa largeur. Sur la C6, mesurer également le débord de l’antenne au-delà du bord arrière. Le profil C6 utilise **46,3 × 27,5 mm**, avec **6,5 mm** en plus pour l’antenne. Ces trois valeurs sont estimées sur la photo de dessus du concepteur, en utilisant les 14 intervalles entre les 15 contacts d’une rangée, au pas supposé de 2,54 mm. Sur l’exemplaire illustré, les axes USB sont espacés d’environ 14,9 mm. Le profil Atelier utilise la cote **52 × 28 mm annoncée par le vendeur** et un USB-C central. La fiche ne précise pas les points de mesure. Le format Espressif DevKitC V4 à 38 broches et les variantes C6 Elecrow ont une implantation différente. [MuseLab, photos et schéma](https://github.com/wuxx/nanoESP32-C6/tree/f07cde186cbd51cb4aefa63f37abeebd3e80b47f) · [Atelier, fiche 4 Mo et CH340C](https://www.atelierdelarobotique.fr/produit/carte-de-developpement-esp32-devkitc-avec-module-esp32-wroom-32-wifi-et-bluetooth-integres-compatible-arduino) · [Espressif, variantes et dessin mécanique de la DevKitC V4](https://docs.espressif.com/projects/esp-dev-kits/en/latest/esp32/esp32-devkitc/user_guide.html)

Mesurer la longueur des broches sous le circuit et la hauteur des composants au-dessus. Le modèle prévoit 7,6 mm sous le PCB et 5,5 mm au-dessus d’un PCB de 1,6 mm. Les gabarits contrôlés admettent des broches descendant de 7 mm. Vérifier la largeur et la hauteur du plastique de la fiche du câble, centré sur le connecteur. Les gabarits de passage testés mesurent 12 mm de large sur la MuseLab et 14 mm sur l’Atelier, pour 7,2 mm de haut. Les prises peuvent être utilisées simultanément sur la C6 avec deux fiches de ce gabarit. Mesurer aussi la position des poussoirs si la photo du vendeur diffère de l’exemplaire reçu. [Dessus MuseLab](https://raw.githubusercontent.com/wuxx/nanoESP32-C6/f07cde186cbd51cb4aefa63f37abeebd3e80b47f/doc/nanoESP32-C6.jpg) · [Dessus Atelier](https://www.atelierdelarobotique.fr/wp-content/uploads/2024/01/ESP32-WROOM32-Arduino.jpg)

### Montage

1. Conserver l’orientation des STL. Le fond repose à plat et le couvercle présente sa gravure contre le plateau. Les deux pièces se tranchent sans supports.
2. Poser la carte, composants vers le haut et USB vers les échancrures. Vérifier les quatre appuis isolants sous le circuit. Les guides laissent 0,5 mm par côté. Le couvercle ménage 0,55 mm de jeu vertical au-dessus du PCB à ses points de retenue.
3. Vérifier l’insertion complète du câble avant de visser. Les deux trous du couvercle donnent accès à BOOT et à la réinitialisation avec une tige **non conductrice** de 2 à 2,4 mm de diamètre. Contrôler que la tige agit sur le bouton.
4. Fermer avec les quatre vis et serrer à la main. Les avant-trous font 2,15 mm, profondeur 7 mm. Prévoir un premier essai à sec sur l’imprimante et le filament choisis, notamment pour l’engagement des vis et les boutons.

Les ouïes et les passages des câbles restent ouverts. Le boîtier est destiné à un usage intérieur au sec. L’antenne dispose d’un logement libre de fixation métallique près de son extrémité. La portée du Wi-Fi et du Bluetooth, la température d’utilisation et l’ajustement physique restent à contrôler sur les cartes réelles. Préférer un filament sans charge conductrice à proximité de l’antenne.

### Modifier les cotes

`cartes.json` définit le circuit, les centres USB et boutons, les appuis et les butées de chaque carte. Origine au milieu du bord du circuit côté USB, connecteurs vers soi, composants au-dessus. X augmente vers la droite et Y vers l’antenne. `boitiers.py` définit épaisseurs, jeux, fixations et dessin. Pour ajuster les deux modèles ou exporter une seule variante, modifier une copie du JSON, puis recréer les STL.

```sh
python -m pip install manifold3d numpy
python boitiers.py --profiles cartes.json --output STL
```

### Contrôles effectués

Chaque STL a été relu comme un maillage binaire indépendant. Chaque arête est partagée par deux triangles d’orientations opposées, sans triangle dégénéré, avec un seul solide fermé et un volume positif. L’intersection géométrique entre fond et couvercle assemblés est nulle. Les gabarits de carte, de module, de broches, de câble et d’accès aux boutons passent sur les deux profils. Le tranchage local Bambu Studio sur **P1S, buse de 0,4 mm, PLA Basic, plateau PEI texturé, couches de 0,20 mm et trois parois** a généré les deux plateaux sans avertissement. Les durées et masses du tableau sont des estimations pour une paire et ce profil.

### Origine et réutilisation

Les solides, la gravure et les tracés de lettres ont été dessinés pour ce projet. Le dessin ne contient aucune photo du fabricant. Parmi les modèles examinés, un boîtier MuseLab attribué à Alex est indexé en usage privé. Un autre projet ouvert porte sur une DevKitC V4 différente de la carte Atelier. Les modèles et maillages de ces projets n’entrent pas dans les pièces fournies. [Référence MuseLab d’Alex](https://polyzon.org/en/model/makerworld/mw-3479066) · [Projet pour DevKitC V4](https://boxyourcircuit.com/enclosures/esp32-devkitc-v4/)

Les STL, les aperçus et les sources de ce dossier sont proposés sous licence **CC BY 4.0**, avec le crédit « drslid — boîtiers UPrint U8 ». Le texte de la licence précise les conditions d’attribution et d’adaptation. [Creative Commons Attribution 4.0 International](https://creativecommons.org/licenses/by/4.0/)
