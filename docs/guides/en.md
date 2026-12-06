# UPrint U8 Wi-Fi print server for Windows and iPhone

[Français](../../README.fr.md) · [Full English README](../../README.md) · [Español](es.md) · [Italiano](it.md) · [Deutsch](de.md) · [Nederlands](nl.md)

This ESP32 print server puts the white **UPrint U8 portable A4 thermal printer** (part **36368**, EAN **3584770741655**) on your local network. Your computer or phone sends a print job over Wi-Fi. The board converts each page to black and white and sends it to the U8 over Bluetooth Low Energy. Once set up, the board runs without the computer. [Printer specifications](https://www.uprint.fr/en/produit/uprint-imprimante-thermique-a4-u8-blanc-48692.html)

## Install the ESP32 and connect it to Wi-Fi

1. Open the English installer in desktop Chrome or Edge. For offline setup, extract the complete repository. With Python 3 installed, run `Lancer-installateur.cmd` on Windows or `python3 tools/serve_installer.py` on macOS or Linux. [Open the installer](https://drslid.github.io/UPrint_U8_36368_WiFi_Spooler/en/)
2. Select your board. Plug a USB **data** cable from the computer into **ESP32C6** on the 16 MB MuseLab board, **MCU USB** on the Elecrow variant or the **single USB port** on the 4 MB Atelier ESP32-WROOM-32 with CH340. Hold **BOOT**, press and release **RST**, **REST** or **EN** as labelled, then release **BOOT**. Choose the serial port, verify the detected board and install. [WROOM button layout](../../installer/assets/esp32-wroom32.svg)
3. Reconnect USB with BOOT released. Open the Wi-Fi step, select the port again and enter the name and password of your **2.4 GHz** network. Note the IP address. Move the board to a 5 V USB supply on **CH343** (MuseLab) or the single USB port (Atelier). Power the U8 separately and load A4 thermal paper. [MuseLab wiring](../../installer/assets/branchement.svg) · [Atelier wiring](../../installer/assets/branchement-wroom32.svg)
4. Open the board’s IP address on your local network. Select your U8 if several appear. If FlashToy is using the printer, disconnect it there first. Wait for the dashboard to show the Bluetooth connection before sending the test page.

## Print one page

| Device | Where to print |
|---|---|
| Windows 11 | Open **Settings → Bluetooth & devices → Printers & scanners → Add device**. Choose **UPrint U8** with your board’s six-character suffix. In the application, press **Ctrl+P** and choose that queue. |
| iPhone | Open a photo or PDF. Choose **Share → Print → Printer → UPrint U8** on the same local network. A small iPhone document printed on paper with the C6. The project claims no AirPrint certification. |
| Android | Turn on the **Default Print Service**. In an app with printing support, choose **Print → All printers**. Printing from a physical Android phone still needs verification. |

Check the **20 mm line and two squares** on the printed sheet. If the printer is missing, verify that the dashboard opens from the same device and that your guest Wi-Fi allows devices to see each other. [One-page test PDF](../windows/motif-a.pdf)

## Photos, queues and enclosures

| Queue view with sample jobs | A4 photo preparation |
|---|---|
| [![Queue controls in the board dashboard](../../installer/assets/dashboard-queue-en.webp)](../../installer/assets/dashboard-queue-en.webp) | [![Monochrome A4 photo preview before printing](../../installer/assets/dashboard-photo-en.webp)](../../installer/assets/dashboard-photo-en.webp) |

To adjust a photo before printing, open the dashboard in your browser. Select the image, choose **Photo**, adjust the tones and inspect the A4 preview. The thermal head prints at 203 dpi. The queue keeps interrupted jobs for inspection. Check the paper before restarting a job, which prints again from page one.

On the 4 MB WROOM, Windows discovered the printer and a photo sent directly over IPP from the PC printed on paper. The WROOM queue was also installed through Windows Settings with the Microsoft IPP Class Driver. A roughly 19.6 MB JPEG sent through this queue produced a verified A4 preview while printing was paused. The C6 has also printed from the iPhone’s AirPrint menu. The compacted job can occupy up to 11 MiB on the extended C6 and up to 1 MiB on the WROOM, subject to free space. [Hardware test notes](../../README.md#impression-wifi) · [WROOM measurements](../PROTOCOL.md#wroom-ipp)

The dashboard shows the latest 32 log events. Downloading the log gives you up to 40 events on the WROOM or 80 on the C6.

Download the matching base and lid for a 3D-printed enclosure. Check the board and USB plug measurements before printing. Both designs have been sliced, and physical fit remains to be checked. [Printable STL files](../../cases/STL/) · [Download both enclosures (ZIP)](../../installer/assets/boitiers-uprint-u8.zip) · [Assembly and drawings](../../cases/LISEZMOI.md) · [Editable geometry](../../cases/boitiers.py) · [Regional U8 product listings](../../README.md#modeles)
