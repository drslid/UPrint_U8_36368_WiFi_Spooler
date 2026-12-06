# UPrint U8 in Wi-Fi con ESP32: stampa da Windows e iPhone

[Français](../../README.fr.md) · [English](../../README.md) · [Español](es.md) · **Italiano** · [Deutsch](de.md) · [Nederlands](nl.md)

Questo server di stampa collega alla rete di casa la **stampante termica portatile A4 UPrint U8** bianca (codice **36368**, EAN **3584770741655**). Il telefono o il computer invia il documento via Wi-Fi alla scheda ESP32. La scheda prepara le pagine in bianco e nero e le trasmette alla U8 tramite Bluetooth Low Energy (BLE). Dopo la configurazione il computer può restare spento. [Scheda della UPrint U8 in Italia](https://www.ldlc.com/it-it/scheda/PB00717575.html)

## Installare il firmware e collegare la scheda al Wi-Fi

1. Dal computer aprire il programma di installazione in italiano con Chrome o Edge. Per l’installazione offline, estrarre l’intero repository. Con Python 3 installato, avviare `Lancer-installateur.cmd` su Windows o `python3 tools/serve_installer.py` su macOS o Linux. [Apri il programma di installazione](https://drslid.github.io/UPrint_U8_36368_WiFi_Spooler/it/)
2. Selezionare la scheda e collegarla al computer con un **cavo USB dati**. Usare **ESP32C6** sulla MuseLab da 16 MB, **MCU USB** sulla variante Elecrow oppure l’**unica porta USB** sulla Atelier ESP32-WROOM-32 da 4 MB con CH340. Tenendo premuto **BOOT**, premere e rilasciare **RST**, **REST** o **EN** in base alla scheda. Rilasciare BOOT, scegliere la porta, verificare la scheda rilevata e installare il firmware. [Pulsanti della WROOM](../../installer/assets/esp32-wroom32.svg)
3. Scollegare e ricollegare il cavo senza premere BOOT. Nella sezione Wi-Fi selezionare la porta e inserire nome e password della rete a **2,4 GHz**. Annotare l’indirizzo IP. Alimentare quindi la scheda a 5 V tramite **CH343** sulla MuseLab o la porta USB singola sulla Atelier. La stampante usa la propria batteria o il proprio alimentatore. [Collegamento MuseLab](../../installer/assets/branchement.svg) · [Collegamento Atelier](../../installer/assets/branchement-wroom32.svg)
4. Caricare la carta termica A4 e accendere la U8. Aprire l’IP della scheda dalla rete locale. Se compaiono più stampanti, scegliere la propria U8. Disconnettere FlashToy se sta usando la stampante e attendere la conferma del collegamento Bluetooth sul pannello.

## Stampare la prima pagina

| Dispositivo | Procedura |
|---|---|
| Windows 11 | Aprire **Impostazioni → Bluetooth e dispositivi → Stampanti e scanner → Aggiungi dispositivo**. Scegliere **UPrint U8** con il suffisso di sei caratteri della scheda. Premere **Ctrl+P** nell’applicazione e selezionare la coda. |
| iPhone | Da Foto o File scegliere **Condividi → Stampa → Stampante → UPrint U8** sulla stessa rete locale. Un piccolo documento inviato dall’iPhone al C6 è stato verificato su carta. Il progetto non dispone della certificazione AirPrint. |
| Android | Attivare il **Servizio di stampa predefinito**. In un’app che consente la stampa, scegliere **Stampa → Tutte le stampanti**. La stampa da un telefono Android fisico resta da verificare. |

Controllare sul foglio la linea di **20 mm** e i due quadrati. Se la stampante non compare, provare ad aprire l’IP dal dispositivo e controllare che la rete ospiti permetta agli apparecchi di comunicare fra loro. [Pagina di prova in PDF](../windows/motif-a.pdf)

## Fotografie, coda e custodia stampabile

| Coda con lavori di esempio | Preparazione di una foto A4 |
|---|---|
| [![Comandi della coda di stampa nel pannello](../../installer/assets/dashboard-queue-it.webp)](../../installer/assets/dashboard-queue-it.webp) | [![Anteprima di una foto A4 in bianco e nero](../../installer/assets/dashboard-photo-it.webp)](../../installer/assets/dashboard-photo-it.webp) |

Per regolare una fotografia, aprire il pannello nel browser, scegliere l’immagine e la modalità **Foto**, regolare i toni e controllare l’anteprima A4. La testina stampa a 203 dpi. In caso di interruzione, controllare il foglio prima di riprovare, perché il documento riparte dalla prima pagina.

Windows ha rilevato la WROOM da 4 MB e la U8 ha stampato una foto inviata direttamente via IPP dal PC. La coda della WROOM è stata installata anche dalle Impostazioni di Windows con il Microsoft IPP Class Driver. Un JPEG di circa 19,6 MB inviato tramite questa coda ha prodotto un’anteprima A4 verificata con la coda in pausa. Sul C6 è stata confermata la stampa dal menu AirPrint dell’iPhone. Un lavoro convertito può occupare fino a 11 MiB sul C6 con memoria estesa e fino a 1 MiB sulla WROOM, in base allo spazio libero. [Prove con l’hardware](../../README.md#impression-wifi) · [Misurazioni sulla WROOM](../PROTOCOL.md#wroom-ipp)

Il pannello mostra gli ultimi 32 eventi. Il registro scaricabile contiene fino a 40 eventi sulla WROOM e 80 sul C6.

Per la custodia stampabile in 3D, scaricare fondo e coperchio della stessa scheda. Verificare le misure del circuito e della spina USB. Entrambi i modelli sono stati controllati nello slicer e il montaggio fisico resta da provare. [File STL](../../cases/STL/) · [Scarica le due custodie (ZIP)](../../installer/assets/boitiers-uprint-u8.zip) · [Montaggio e misure](../../cases/LISEZMOI.md) · [Sorgente modificabile](../../cases/boitiers.py) · [Cataloghi nazionali della U8](../../README.md#modeles)
