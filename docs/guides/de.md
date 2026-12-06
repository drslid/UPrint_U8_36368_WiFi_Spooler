# UPrint U8 im WLAN: ESP32-Druckserver für Windows und iPhone

[Français](../../README.fr.md) · [English](../../README.md) · [Español](es.md) · [Italiano](it.md) · **Deutsch** · [Nederlands](nl.md)

Mit diesem Druckserver lässt sich der weiße **mobile A4-Thermodrucker UPrint U8** (Artikelnummer **36368**, EAN **3584770741655**) im Heimnetz verwenden. PC oder Smartphone senden den Druckauftrag per WLAN an den ESP32. Die Platine wandelt die Seiten in Schwarzweiß um und überträgt sie per Bluetooth Low Energy (BLE) an den Drucker. Nach der Einrichtung kann der PC ausgeschaltet bleiben. [Produktseite des Herstellers](https://www.uprint.fr/en/produit/uprint-imprimante-thermique-a4-u8-blanc-48692.html)

## ESP32 einrichten und mit dem WLAN verbinden

1. Das deutschsprachige Installationsprogramm auf einem Computer in Chrome oder Edge öffnen. Für die Offline-Installation das gesamte Repository herunterladen und entpacken. Mit installiertem Python 3 unter Windows `Lancer-installateur.cmd` ausführen, unter macOS oder Linux `python3 tools/serve_installer.py`. [Installationsprogramm öffnen](https://drslid.github.io/UPrint_U8_36368_WiFi_Spooler/de/)
2. Die eigene Platine auswählen und mit einem **USB-Datenkabel** anschließen. Auf dem MuseLab mit 16 MB den Anschluss **ESP32C6**, auf der Elecrow-Variante **MCU USB** und auf dem Atelier ESP32-WROOM-32 mit 4 MB und CH340 den **einzigen USB-Anschluss** verwenden. **BOOT** gedrückt halten, den mit **RST**, **REST** oder **EN** beschrifteten Taster kurz drücken, dann BOOT loslassen. Den seriellen Port auswählen, die erkannte Platine prüfen und die Firmware installieren. [Taster am WROOM](../../installer/assets/esp32-wroom32.svg)
3. Das USB-Kabel abziehen und ohne gedrückte BOOT-Taste wieder einstecken. Im WLAN-Schritt den Port erneut auswählen, Name und Kennwort des **2,4-GHz-WLANs** eingeben und die IP-Adresse notieren. Für den Dauerbetrieb die Platine mit 5 V über **CH343** (MuseLab) oder den einzelnen USB-Anschluss (Atelier) versorgen. Der Drucker läuft mit eigenem Akku oder Netzteil. [Anschlüsse am MuseLab](../../installer/assets/branchement.svg) · [Anschlüsse am Atelier](../../installer/assets/branchement-wroom32.svg)
4. A4-Thermopapier einlegen und den Drucker einschalten. Die IP-Adresse im Heimnetz öffnen. Falls mehrere U8 angezeigt werden, den eigenen Drucker auswählen. Eine bestehende FlashToy-Verbindung trennen und die Bluetooth-Verbindungsanzeige auf der Statusseite prüfen.

## Eine Testseite drucken

| Gerät | Vorgehen |
|---|---|
| Windows 11 | **Einstellungen → Bluetooth und Geräte → Drucker und Scanner → Gerät hinzufügen** öffnen. **UPrint U8** mit der sechsstelligen Kennung der Platine auswählen. In der Anwendung **Strg+P** drücken und diesen Drucker wählen. |
| iPhone | In Fotos oder Dateien **Teilen → Drucken → Drucker → UPrint U8** wählen. Das iPhone muss im selben lokalen Netz sein. Ein kleines Dokument vom iPhone wurde mit dem C6 auf Papier bestätigt. Das Projekt hat keine AirPrint-Zertifizierung. |
| Android | Den **Standarddruckdienst** aktivieren. In einer druckfähigen App **Drucken → Alle Drucker** wählen. Ein Ausdruck von einem echten Android-Smartphone steht noch aus. |

Auf dem Ausdruck sollten eine **20 mm lange Linie** und zwei Quadrate zu sehen sein. Wird kein Drucker gefunden, die IP-Adresse direkt vom betreffenden Gerät aus öffnen. In Gastnetzen kann die Kommunikation zwischen Geräten gesperrt sein. [Einseitige PDF-Testvorlage](../windows/motif-a.pdf)

## Fotos, Warteschlange und Gehäuse

| Warteschlange mit Beispielaufträgen | A4-Foto vorbereiten |
|---|---|
| [![Bedienelemente der Warteschlange in der Statusansicht](../../installer/assets/dashboard-queue-de.webp)](../../installer/assets/dashboard-queue-de.webp) | [![Schwarzweiße A4-Fotovorschau vor dem Drucken](../../installer/assets/dashboard-photo-de.webp)](../../installer/assets/dashboard-photo-de.webp) |

Um ein Foto anzupassen, die Statusseite im Browser öffnen. Bild und Modus **Foto** auswählen, die Tonwerte einstellen und die A4-Vorschau prüfen. Der Druckkopf druckt mit 203 dpi. Nach einem Abbruch das Papier vor einem neuen Versuch prüfen. Ein erneuter Druck beginnt wieder mit der ersten Seite.

Windows hat den Drucker am 4-MB-WROOM gefunden. Ein vom PC direkt per IPP gesendetes Foto wurde auf Papier bestätigt. Die WROOM-Warteschlange wurde außerdem über die Windows-Einstellungen mit dem Microsoft IPP Class Driver eingerichtet. Ein darüber gesendetes JPEG mit rund 19,6 MB ergab eine geprüfte A4-Vorschau bei angehaltener Warteschlange. Am C6 wurde ein Ausdruck über das AirPrint-Menü des iPhones bestätigt. Pro aufbereitetem Auftrag sind auf dem erweiterten C6 bis zu 11 MiB und auf dem WROOM bis zu 1 MiB möglich, soweit der freie Speicher reicht. [Hardwaretests](../../README.md#impression-wifi) · [Messwerte am WROOM](../PROTOCOL.md#wroom-ipp)

Die Statusseite zeigt die letzten 32 Ereignisse. Die heruntergeladene Protokolldatei enthält beim WROOM bis zu 40 und beim C6 bis zu 80 Ereignisse.

Für das 3D-Druckgehäuse Boden und Deckel derselben Variante herunterladen. Vor dem Druck die Platine und den USB-Stecker ausmessen. Beide Gehäuse wurden im Slicer geprüft, die Passprobe an der echten Platine steht noch aus. [STL-Dateien](../../cases/STL/) · [Beide Gehäuse herunterladen (ZIP)](../../installer/assets/boitiers-uprint-u8.zip) · [Montage und Maße](../../cases/LISEZMOI.md) · [Bearbeitbarer Entwurf](../../cases/boitiers.py) · [U8-Produktseiten nach Land](../../README.md#modeles)
