# Turn a UPrint U8 Bluetooth printer into a Wi-Fi printer with an ESP32

**English** · [Français](README.fr.md) · [Español](docs/guides/es.md) · [Italiano](docs/guides/it.md) · [Deutsch](docs/guides/de.md) · [Nederlands](docs/guides/nl.md)

Print to the white **UPrint U8 A4 thermal printer** from Windows or an iPhone on your home Wi-Fi. The ESP32 receives print jobs over IPP, converts each page to black and white and sends it to the U8 over Bluetooth Low Energy (BLE). After setup, you can turn the computer off and print from your phone. You need A4 thermal paper, a 5 V USB supply for the board and either the U8’s battery or its own charger. The model tested is UPrint part **36368**, EAN **3584770741655**. [Manufacturer specifications](https://www.uprint.fr/en/produit/uprint-imprimante-thermique-a4-u8-blanc-48692.html)

**[Open the English USB installer](https://drslid.github.io/UPrint_U8_36368_WiFi_Spooler/en/)** · [Quick start](docs/guides/en.md)

| Board | USB port for setup | Hardware tests |
|---|---|---|
| **MuseLab nanoESP32-C6, 16 MB** | `ESP32C6`, on the right with both ports facing down | Printing confirmed on paper. For one A4 photo, the U8 acknowledged the end of the page after 52 seconds, including conversion. [Test and settings](docs/FLASHTOY-BLE.md#essai-comparatif-sur-la-passerelle) |
| **Atelier ESP32-WROOM-32, 4 MB, 30 pins, CH340** | Single USB port in the centre | An A4 photo sent directly over IPP printed on paper. Windows installed the queue with the Microsoft IPP Class Driver. A 15.5 MB Apple Raster (URF) page was verified in preview. [Test results](docs/PROTOCOL.md#wroom-ipp) · [Button layout](installer/assets/esp32-wroom32.svg) |

![English installer showing the UPrint U8, the MuseLab nanoESP32-C6 board selection and its BOOT and RST buttons](docs/interface-en.png)

[Setup](#demarrage) · [Wiring](#branchement) · [Dashboard and photo quality](#suivi) · [Windows, iPhone and Android](#impression-wifi) · [Printable enclosures](#boitiers) · [Regional product listings](#modeles) · [Build and test](#tests)

<a id="demarrage"></a>

## Flash the board and set up Wi-Fi

1. Open the [English installer](https://drslid.github.io/UPrint_U8_36368_WiFi_Spooler/en/) in **Chrome or Edge on a computer**. For offline setup, download and extract the repository. With Python 3 installed, double-click `Lancer-installateur.cmd` on Windows or run `python3 tools/serve_installer.py` on macOS or Linux. Open the local address shown in the terminal.
2. Select your board in the installer. Use a USB **data** cable to connect the computer to **ESP32C6** on the MuseLab, **MCU USB** on the Elecrow or the **single USB port** on the Atelier WROOM-32. You only need the board for this step.
3. Hold **BOOT**, press and release the reset button, then release **BOOT**. With the USB ports facing down, the **MuseLab** has BOOT on the left and RST on the right. On the **Elecrow** shown, REST is on the left and BOOT on the right. On the **Atelier WROOM-32**, EN is on the left and BOOT on the right. [MuseLab photo](https://github.com/wuxx/nanoESP32-C6/blob/master/doc/nanoESP32-C6.jpg) · [Elecrow photo](https://ae01.alicdn.com/kf/S92bdf51936fe48b18b398dc2793c28c7S.jpg) · [Atelier button layout](installer/assets/esp32-wroom32.svg)
4. Under **1. Install firmware**, select **Choose USB port**. Check the detected model and flash capacity before confirming. Keep the cable connected until **Installation verified** appears. If the installer recognises the previous C6 partition layout, it adds document storage and preserves the Wi-Fi settings and queue. If it reports that existing data may be erased, review the warning before proceeding.
5. **Unplug the board and reconnect it to the same USB port with BOOT released.** Select **Continue to Wi-Fi** and choose the USB port again. If the firmware is already installed, you can go straight to **2. Set up Wi-Fi**.
6. Check the board status. If it shows an IP address, select **Open dashboard**. To join a network or change the password, enter the name (SSID) and password of your **2.4 GHz** network and select **Save Wi-Fi settings**. The password travels over USB. Once the board confirms its IP address, note it and follow the wiring diagram below.

If the port does not appear, check the data cable and connector, then close any serial monitor using the port. The installer’s **Connection help** section includes recovery steps.

**If Wi-Fi worked before**, refresh the installer, select the USB port under **2. Set up Wi-Fi** and choose **Read status again**. This also works with older firmware and shows whether the board rejoined its saved network. If saving the network repeatedly fails, the updated firmware fixes a conflict with automatic reconnection and distinguishes network discovery, authentication, IP address assignment and storage errors when the board reports them. Updating with the same partition layout preserves the saved network. If the new connection fails, the board tries its previous network again.

<a id="branchement"></a>

## Connect the board and printer after Wi-Fi setup

![A USB supply powers the C6 through CH343. The board sends pages over BLE to the UPrint U8, which uses its battery or its own charger.](installer/assets/branchement.svg)

![A 5 V supply powers the WROOM-32 through its single USB port. The U8 receives pages over Bluetooth and uses its battery or charger.](installer/assets/branchement-wroom32.svg)

1. Once you have the board’s IP address, disconnect it from the computer. Plug a 5 V USB supply into **CH343** on the MuseLab C6 or the **single USB port** on the Atelier WROOM-32.
2. Load a sheet of A4 thermal paper and turn on the U8 near the board. Use the printer’s battery or its own charger. If FlashToy is connected, disconnect it so the board can connect.
3. Open the board’s address from your home network. If the dashboard lists several U8 printers, select yours by its Bluetooth name. Once it shows the U8 is connected, print the [one-page test pattern](docs/windows/motif-a.pdf). The sheet should show a 20 mm line and two squares.

<a id="suivi"></a>

## Monitor printing on your home network

| Print queue on the dashboard | Preparing an A4 photo |
|---|---|
| [![Print queue with controls to pause and resume](installer/assets/dashboard-queue-en.webp)](installer/assets/dashboard-queue-en.webp) | [![Black-and-white photo preview before printing](installer/assets/dashboard-photo-en.webp)](installer/assets/dashboard-photo-en.webp) |

Open **Nearby Bluetooth devices** to see the board’s latest scan, or select **Scan for devices** for a fresh one. The list shows each device’s address, signal strength and whether it accepts connections, even when it does not advertise a name. The selected U8 is marked if it appears in the scan. A connected U8 may stop advertising. You can still see its connection status at the top of the dashboard.

**Board Wi-Fi settings** shows the saved network name and security, the current IP address, the Wi-Fi channel and the signal strength. To change the network or password, edit the settings and save them. The board tests the 2.4 GHz network and obtains an IP address before replacing its saved settings. If the attempt fails, it returns to the previous network. After a successful change, join the new network on your phone or PC and open the local address shown in the panel. You can also use the USB installer to find the board’s address.

The dashboard shows the Wi-Fi connection, the selected Bluetooth Low Energy (BLE) printer and the progress of the current job. If the U8 is off, jobs wait in flash storage. The gateway receives IPP documents as **PWG Raster** or **Apple Raster (URF)**. To print a PDF, photo or other document, open it in an application and choose **Print**. The operating system prepares the pages for the printer. For older PDFs already stored on the board, you can still check their status or remove them from the queue.

Under **Print quality → Default rendering**, choose **Document** for text or line drawings, or **Photo · smoother gradients** for a photograph. This setting applies when the application lets the printer choose the quality.

**In Photos on iPhone**, open the image and choose **Share → Print → Printer → UPrint U8**. For smoother gradients when AirPrint requests normal quality, first open the board’s dashboard in Safari and select **Print quality → Always use Photo mode**. The board applies photo dithering to future network jobs. Clear the checkbox to use the application’s choice again. Jobs already in the queue keep their settings.

**In Safari or a browser on your PC**, open the board’s dashboard on your home Wi-Fi and choose **Print a photo**. Select the image and choose **Photo · smoother gradients**. The A4 preview shows the dots that will be sent to the U8. Use the **100% magnifier** to inspect details at the printer’s resolution.

To lighten a face in shadow, raise **Midtones (gamma)** above 1. Raise **Black point** for deeper blacks, or lower **White point** to brighten highlights. Check the preview after each adjustment. **Reset levels** restores the neutral values. When you are ready, choose **Add photo to queue**. The browser prepares a monochrome page of about 496 KiB regardless of the original JPEG size. These adjustments apply only to this photo.

The gateway advertises **300 dpi** to AirPrint and also accepts Apple Raster documents already prepared at 600 dpi. PWG clients can request **203, 300 or 600 dpi**. The thermal printhead prints at **203 dpi**. Photo mode improves grayscale rendering at that resolution.

The input limit applies to the pages prepared by AirPrint or Windows. These can be much larger than the original JPEG. As the document arrives, the board converts it to monochrome for the U8. In **Print queue**, each job shows its original format, the size received and the size stored. Available space can further limit the size the board can retain, especially when several jobs are waiting.

| Gateway storage | Incoming IPP document | Stored document per job |
|---|---:|---:|
| C6 N16 with extended storage | 128 MiB | 11 MiB |
| WROOM-32 Atelier, 4 MB | 128 MiB | 1 MiB |
| C6 with the older partition table | 1 MiB | 1 MiB |

You can also upload a validated U8 A4 command file (`.raw`, `.prn` or `.bin`) through the dashboard. The limit is **1 MiB** (1,048,576 bytes). The gateway sends these commands unchanged regardless of the Photo setting.

For a multipage IPP job, the gateway validates the entire document, then prepares and sends one page at a time. It reuses the same **470,291 bytes** of temporary storage and waits for confirmation from the U8 before sending the next page. The queue holds up to 12 jobs. When the U8 confirms the final page, the document leaves the queue and the board frees its storage. If the transfer is interrupted or confirmation is missing, the job remains available for review or retry.

### Troubleshoot a print job

- **Receiving document** shows how many bytes the board has received from the phone or PC. The job gets its number once the complete document has arrived and passed validation. After printing, Windows and AirPrint can still query the results of the last 12 closed IPP jobs until the board restarts.
- **Pause queue** keeps the next job from starting. The current job continues, and the board can still store incoming jobs. The queue stays paused across a restart.
- **Stop sending** stops conversion or prevents the next Bluetooth blocks from being sent, and pauses the queue. The block already in progress and data the U8 has received can still move the paper. Once the final block is being sent, use the U8’s power button if you need to stop the printer.
- **End of page unconfirmed** means the expected end-of-page notification from the U8 did not arrive. An interrupted transfer also pauses the queue. Check the printed sheet. After a partial transfer, turn the U8 off and back on before resuming. Choose **Close without reprinting**, then **Resume queue**. If you choose to retry the job, it starts again from the first page.
- **Preview** shows each page of a stored IPP raster document while the gateway is idle. It displays the monochrome pixels in the orientation they will have on paper. The log shows the transfer mode and the BLE notifications received on `FF01` and `FF03`.

The dashboard shows the **latest 32 events** on both boards. **Download log** saves up to **40 events on the WROOM-32** or **80 on the C6**, with timestamps measured from startup. Diagnostics are also available over the serial port at 115,200 baud and at `/api/debug/log`.

To keep a record on your PC across board restarts or connection tests, run the command below with your board’s address. Press **Ctrl+C** to stop capturing.

```powershell
python tools/suivre_diagnostic.py http://192.0.2.25 --output diagnostic-u8.txt
```

The collector reads `/api/debug/events` over the local network and timestamps the events in the file. Each boot has its own ID. After a connection drops, the collector reconnects and reports any events that have already rolled out of the circular buffer. Events stored only on the board are lost when it restarts.

<a id="impression-wifi"></a>

## Find the printer on Wi-Fi

To update a board you have already set up, choose **1. Install firmware**. When **Installation verified** appears, unplug the board and reconnect it without pressing BOOT. If the installer recognised the previous partition table, the board reconnects to its saved Wi-Fi network.

Connect your computer or phone to the same local network as the board, open the printer picker and look for **UPrint U8**. Depending on the operating system, the name may end in six characters that identify your board. The board advertises the printer through Bonjour (mDNS/DNS-SD). Clients can then query the queue’s capabilities over IPP. The dashboard shows whether the board has published its announcement. Check the printer picker on each device to see whether it has found the U8.

| Device | Where to look | How to find the printer |
|---|---|---|
| Windows 11 | **Settings → Bluetooth & devices → Printers & scanners** | Select **Add device** and wait for the search to finish. Choose the U8 if it appears. [Microsoft](https://support.microsoft.com/en-us/windows/hardware/printer/add-or-install-a-printer-in-windows) |
| iPhone | In **Photos** or **Files**, choose **Share → Print**. | Tap **Printer** or **Select Printer**. The board advertises the Bonjour subtype `_universal._sub._ipp._tcp` used by Apple devices and lists URF as a supported format. [Apple](https://support.apple.com/guide/deployment/airprint-payload-settings-dep3b4cf515/web) |
| Android | In an app that supports **Print**, open the printer list. | With the default print service enabled, select **All printers**. The board advertises its formats under `_ipp._tcp` and responds to capability queries. [Android print service](https://android.googlesource.com/platform/packages/services/BuiltInPrintService/+/refs/heads/main/src/com/android/bips/discovery/MdnsDiscovery.java) |

A small document sent from an iPhone through the C6 was verified on paper. This independent project claims no AirPrint or Mopria certification. Printing through the default service on a physical Android phone still needs verification.

If the printer is missing, check the board’s dashboard to see whether the announcement is active. Guest networks that isolate devices can prevent discovery. On a computer with Bonjour, run `dns-sd -B _ipp._tcp,_universal local.` to check the announcement used by the Apple printer picker. With CUPS, run `ipptool -tv ipp://192.0.2.25:631/ipp/print tests/ipp/etat.test` from the repository root, replacing the example address with your board’s IP address. [IPP test](tests/ipp/etat.test)

On Windows 11, `powershell.exe -NoProfile -File .\tools\test_windows_discovery.ps1` checks the DNS-SD announcement and, separately, whether the Windows IPP printer provider detects the device. The script queries the system for 12 seconds. To verify discovery from the user’s perspective, look for the printer under **Add device**. [Windows diagnostic](tools/test_windows_discovery.ps1)

For your first print, open the test pattern on a device connected to Wi-Fi and choose the **UPrint U8** queue. When the transfer finishes, the document leaves the queue. Check the printed sheet for the line and two squares. [One-page test pattern](docs/windows/motif-a.pdf)

## Hardware test results

- **Atelier WROOM-32.** The board received an A4 photo sent directly over IPP from Windows in 16.3 seconds. Conversion and BLE transfer took another 45.5 seconds or so. The print was confirmed on paper. Windows also discovered and installed the board’s queue through **Add device**. The **Microsoft IPP Class Driver** processed a JPEG of about 19.6 MB. The WROOM received the document and its A4 preview was checked with the queue paused. [Measurements from all three tests](docs/PROTOCOL.md#wroom-ipp)
- **Windows USB print, verified on paper.** The **U8** queue on **USB001** uses signed driver v1.2.5.0. On the unit identified as `VID_5958&PID_0800`, the user confirmed that the line and two squares printed correctly. To repeat the test, connect the U8 directly to the PC, choose the **U8** queue and select **A4[210*297mm]-203DPI**. [Test pattern PDF](docs/windows/motif-a.pdf) · [USB observations and test procedure](docs/PROTOCOL.md)
- **AirPrint.** A small document sent from the iPhone was verified on paper. To test a large photo, an IPP client sent an A4 Apple Raster page at 600 dpi, **15,484,363 bytes**, to the physical C6. Earlier firmware rejected a document this size. The C6 received the page in **88 seconds** and stored **1,896,974 bytes** in Photo mode. The board’s preview matched the reference pixel for pixel. The queue stayed paused for this test. A paper print of the original photo sent from the iPhone’s **Print** menu still needs confirmation.
- **Photo from the dashboard.** In WebKit with a mobile browser profile, a 4,032 × 3,024 pixel JPEG (19,612,283 bytes) produced a 507,462-byte page. The NanoESP32-C6 received the job in ten seconds and its preview matched the reference pixel for pixel. The queue stayed paused. Paper output from the iPhone dashboard and printing from Android still need verification.
- **Photo from Windows.** The Microsoft IPP driver sent the same 12-megapixel JPEG to the U8’s Wi-Fi queue. The C6 received 2,751,697 bytes of PWG Raster in 12 seconds and stored 262,678 bytes. The A4 preview was checked on the board with the queue paused.
- **Two simultaneous connections.** With the first TCP connection idle, the C6 answered an IPP query on the second connection in 0.09 seconds. Under the same conditions, it received a 2,263,862-byte URF page at 300 dpi. The dashboard showed the incoming byte count before the job appeared in the queue. [IPP availability test](tests/ipp/parallel_status.py)
- **AirPrint on the home network.** A job sent at 300 dpi in Photo mode produced a 5,674,830-byte URF page. During the 38-second upload, the client continued to query the C6 over a second connection. The U8 confirmed the end of the page 57 seconds after the board accepted the job. At that point, the job had left the queue and its file had been deleted. The IPP client could still read its final status.
- **Grayscale adjustment.** With neutral settings, a test pattern sent from mobile WebKit produced 127 black dots out of 256 for a mid-gray patch. With the black point set to 32, the white point to 224 and gamma to 1.50, the same patch produced 94 black dots. Both the magnified preview and the page prepared by the C6 matched the expected dot pattern.

<a id="boitiers"></a>

## 3D-printable ESP32 enclosures

The archive contains all four STL files, previews, editable sources and assembly instructions. [Download both enclosures (.zip)](installer/assets/boitiers-uprint-u8.zip)

| Board | Preview | STL files |
|---|---|---|
| MuseLab nanoESP32-C6 with two USB-C ports | [Enclosure preview](cases/muselab-nanoesp32-c6-apercu.png) | [C6 base](cases/STL/muselab-nanoesp32-c6-fond.stl) · [C6 lid](cases/STL/muselab-nanoesp32-c6-couvercle.stl) |
| Atelier ESP32-WROOM-32 with 30 pins | [Enclosure preview](cases/atelier-esp32-wroom32-apercu.png) | [WROOM base](cases/STL/atelier-esp32-wroom32-fond.stl) · [WROOM lid](cases/STL/atelier-esp32-wroom32-couvercle.stl) |

Each enclosure closes with four 2.5 × 8 mm self-tapping screws. Measure your board and USB plug before printing. Both base-and-lid pairs have been sliced with a Bambu Lab P1S profile. Their fit on the physical boards still needs checking. The dimensions are editable and the parts are licensed under CC BY 4.0. [Assembly and dimensions to check](cases/LISEZMOI.md) · [Board dimensions and settings](cases/cartes.json) · [Enclosure design source](cases/boitiers.py)

<a id="modeles"></a>

## Identify the UPrint U8 in your country

UPrint’s French catalogue lists the **white U8** as part number **36368**, EAN **3584770741655**. The five regional LDLC catalogues below share product listing **PB00717575**. In Malta, Digiline lists the white UPrint U8 under its own part number, **207712**. Use these listings to identify the model and check local availability.

[France · UPrint](https://www.uprint.fr/fr/produit/uprint-imprimante-thermique-a4-u8-blanc-48692.html) · [Belgium · LDLC](https://www.ldlc.com/fr-be/fiche/PB00717575.html) · [Switzerland · LDLC](https://www.ldlc.com/fr-ch/fiche/PB00717575.html) · [Luxembourg · LDLC](https://www.ldlc.com/fr-lu/fiche/PB00717575.html) · [Italy · LDLC](https://www.ldlc.com/it-it/scheda/PB00717575.html) · [Spain · LDLC](https://www.ldlc.com/es-es/ficha/PB00717575.html) · [Malta · Digiline](https://digiline.mt/shop/computing/printers-scanners/printers/inkjet-printers/uprint-printer-portable-u8/)

<a id="tests"></a>

## Rebuild and test

The prebuilt files for the desktop installer are in `installer/firmware/`. The manifest lists their flash addresses and SHA-256 checksums. The installer writes separate segments for the bootloader, partition table, application selection and application.

To rebuild the **C6 N16** profile with Python 3.9+ and Arduino CLI 1.3.1, run these commands from the repository root.

```sh
python firmware/build.py --install
python firmware/package_installer.py
```

The **4 MB ESP32-WROOM-32** profile uses a partition table that keeps the queue and temporary page file on the same volume. Its CH340 bridge provides the serial connection. These commands package its four segments in `installer/firmware/wroom32/`.

```sh
python firmware/build.py --target wroom32 --build-dir .build-wroom
python firmware/package_installer.py --target wroom32 --build-dir .build-wroom
```

Both profiles use Arduino-ESP32 3.3.8, ArduinoJson 7.4.2 and NimBLE-Arduino 2.3.7. The **C6 N16** uses native USB CDC. Its partition table retains all previous partitions, including NVS settings at `0x9000` and the first LittleFS volume at `0x210000`. It adds a second LittleFS partition, `ippstore`, at `0x400000` in the previously unused 12 MiB. Upgrading from the previous table preserves Wi-Fi settings and stored jobs. The installer verifies the SHA-256 checksums of all four segments and writes them without erasing the entire flash.

On the physical board, Windows detected the native USB Serial/JTAG port. A read-only check with the Espressif tool identified an **ESP32-C6 revision 0.2 with 16 MB of flash**. [Hardware observations](docs/PROTOCOL.md)

The CUPS client `ipptool` exercised the firmware’s HTTP/IPP server and storage over loopback with an actual A4 PWG Raster document, using both fixed-length and chunked HTTP transfers. The queue tests cover recovery after reboot, size limits, interrupted writes and protection against accidental retransmission. The raster tests also compare the printer-native pages produced from PWG and URF inputs. [Service checks](tests/ipp/etat.test) · [PWG job lifecycle](tests/ipp/cycle.test) · [Raster conversion](tests/raster)

**Windows on the home network.** Windows 11 discovered **UPrint U8** with the board’s suffix and installed the **Microsoft IPP Class Driver**. A test pattern printed from a browser reached the C6 as a three-page PWG Raster document (628,006 bytes). After a fix to temporary storage, the gateway transmitted the same document in 2 minutes and 4 seconds. The U8 confirmed the end of each of the three pages separately. The Wi-Fi queue is available in the **Ctrl + P** print dialog. You can also find it by pressing **Windows + R** and entering `shell:PrintersFolder`. [U8 protocol tests](docs/PROTOCOL.md)

The C++17 test `tests/wifi/provision.cpp` runs the firmware’s Wi-Fi manager with simulated radio and storage. It checks reconfiguration during a connection attempt, password changes and recovery of the saved network after a failed attempt.

With Node.js 20 or later and Chrome installed, run `npm ci` followed by `npm test` in `installer/tests` for the installer and in `tests/browser` for the embedded dashboard. These tests use simulated serial ports and HTTP responses. The command `python tests/test_payloads.py` tests the tool that compares two USB exports. The three Windows test documents are in `docs/windows/`. The board’s owner confirmed that USB flashing worked with the previous version.

The installer follows the layout of the ZiGate and LYWSD02 projects. The printer photo is from UPrint / Lama France and the board photo is from MuseLab. The repository includes the notices for the installer’s components. [ZiGate](https://github.com/drslid/zigate-zigbee2mqtt-home-assistant) · [LYWSD02 BLE Dashboard](https://github.com/drslid/LYWSD02_BLE_Dashboard) · [MuseLab NanoESP32-C6](https://github.com/wuxx/nanoESP32-C6) · [UPrint 36368](https://www.uprint.fr/en/produit/uprint-imprimante-thermique-a4-u8-blanc-48692.html) · [Licences](installer/licenses)
