# UPrint U8 via wifi: een ESP32-printserver voor Windows en iPhone

[Français](../../README.fr.md) · [English](../../README.md) · [Español](es.md) · [Italiano](it.md) · [Deutsch](de.md) · **Nederlands**

Met deze printserver gebruik je de witte **UPrint U8 draagbare thermische A4-printer** (artikelnummer **36368**, EAN **3584770741655**) op je thuisnetwerk. Je computer of telefoon stuurt de afdruk via wifi naar de ESP32. Het bord zet elke pagina om naar zwart-wit en stuurt die via Bluetooth Low Energy (BLE) naar de U8. Na het instellen kan de computer uit. [Productpagina van de fabrikant](https://www.uprint.fr/en/produit/uprint-imprimante-thermique-a4-u8-blanc-48692.html)

## De ESP32 installeren en met wifi verbinden

1. Open het Nederlandstalige installatieprogramma in Chrome of Edge op je computer. Wil je offline werken, download dan de volledige repository en pak die uit. Met Python 3 geïnstalleerd start je op Windows `Lancer-installateur.cmd` en op macOS of Linux `python3 tools/serve_installer.py`. [Installatieprogramma openen](https://drslid.github.io/UPrint_U8_36368_WiFi_Spooler/nl/)
2. Kies je bord en sluit een **USB-datakabel** aan. Gebruik op het MuseLab-bord van 16 MB de poort **ESP32C6**, op de Elecrow-variant **MCU USB** en op de Atelier ESP32-WROOM-32 van 4 MB met CH340 de **enige USB-poort**. Houd **BOOT** ingedrukt, druk kort op **RST**, **REST** of **EN** (afhankelijk van het bord) en laat daarna BOOT los. Kies de seriële poort, controleer welk bord is herkend en installeer de firmware. [Knoppen op het WROOM-bord](../../installer/assets/esp32-wroom32.svg)
3. Trek de USB-kabel los en sluit hem weer aan zonder BOOT in te drukken. Kies bij de wifi-instellingen opnieuw de poort, voer de naam en het wachtwoord van je **2,4GHz-netwerk** in en noteer het IP-adres. Gebruik daarna een USB-voeding van 5 V op **CH343** bij MuseLab of op de enige USB-poort bij Atelier. De U8 gebruikt zijn eigen accu of lader. [Aansluitschema MuseLab](../../installer/assets/branchement.svg) · [Aansluitschema Atelier](../../installer/assets/branchement-wroom32.svg)
4. Leg thermisch A4-papier in de printer en zet hem aan. Open het IP-adres van het bord vanaf je thuisnetwerk. Kies je eigen U8 als er meerdere verschijnen. Verbreek zo nodig eerst de verbinding in FlashToy. Wacht tot het dashboard de Bluetooth-verbinding bevestigt.

## Een testpagina afdrukken

| Apparaat | Zo druk je af |
|---|---|
| Windows 11 | Ga naar **Instellingen → Bluetooth en apparaten → Printers en scanners → Apparaat toevoegen**. Kies **UPrint U8** met de zes tekens van je bord achter de naam. Druk in de app op **Ctrl+P** en kies die afdrukwachtrij. |
| iPhone | Kies in Foto’s of Bestanden **Deel → Druk af → Printer → UPrint U8**. Gebruik hetzelfde lokale netwerk. Een klein document van een iPhone is via de C6 op papier bevestigd. Het project heeft geen AirPrint-certificering. |
| Android | Zet de **Standaard afdrukservice** aan. Kies in een app die afdrukken ondersteunt **Afdrukken → Alle printers**. Afdrukken vanaf een echte Android-telefoon moet nog worden getest. |

Controleer op papier de **lijn van 20 mm** en de twee vierkanten. Zie je de printer niet? Open dan het IP-adres vanaf hetzelfde apparaat. Een gastnetwerk kan verbindingen tussen apparaten blokkeren. [Testpagina als PDF](../windows/motif-a.pdf)

## Foto’s, afdrukwachtrij en behuizing

| Wachtrij met voorbeeldopdrachten | Een A4-foto voorbereiden |
|---|---|
| [![Afdrukwachtrij met bedieningsknoppen in het dashboard](../../installer/assets/dashboard-queue-nl.webp)](../../installer/assets/dashboard-queue-nl.webp) | [![Zwart-wit afdrukvoorbeeld van een foto op A4](../../installer/assets/dashboard-photo-nl.webp)](../../installer/assets/dashboard-photo-nl.webp) |

Open voor een foto het dashboard in je browser. Kies de afbeelding en de stand **Foto**, stel de grijstinten in en bekijk het A4-afdrukvoorbeeld. De thermische printkop drukt af op 203 dpi. Controleer het papier na een onderbroken opdracht. Als je de opdracht opnieuw start, drukt de printer weer vanaf de eerste pagina af.

Windows vond de printer op het WROOM-bord van 4 MB. Een foto die vanaf de pc rechtstreeks via IPP werd verzonden, is op papier bevestigd. De WROOM-wachtrij is ook via de Windows-instellingen geïnstalleerd met de Microsoft IPP Class Driver. Via die wachtrij is een JPEG van circa 19,6 MB verstuurd. Het A4-afdrukvoorbeeld is gecontroleerd terwijl de wachtrij op pauze stond. Met de C6 is afdrukken vanuit het AirPrint-menu van de iPhone bevestigd. Na omzetting kan één opdracht maximaal 11 MiB op de C6 met uitgebreide opslag of 1 MiB op de WROOM innemen, afhankelijk van de vrije ruimte. [Tests met de hardware](../../README.md#impression-wifi) · [Meetresultaten van het WROOM-bord](../PROTOCOL.md#wroom-ipp)

Het dashboard toont de laatste 32 gebeurtenissen. Het gedownloade logboek bevat maximaal 40 gebeurtenissen op het WROOM-bord en 80 op de C6.

Download voor de 3D-geprinte behuizing de bij elkaar horende bodem en deksel. Meet eerst je bord en de stekker van de USB-kabel. De twee ontwerpen zijn gecontroleerd in de slicer. De pasvorm is nog niet op de echte borden getest. [STL-bestanden](../../cases/STL/) · [Beide behuizingen downloaden (ZIP)](../../installer/assets/boitiers-uprint-u8.zip) · [Montage en maten](../../cases/LISEZMOI.md) · [Bewerkbaar ontwerp](../../cases/boitiers.py) · [U8-productpagina’s per land](../../README.md#modeles)
