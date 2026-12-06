# UPrint U8 por Wi-Fi: servidor de impresión ESP32 para Windows y iPhone

[Français](../../README.fr.md) · [English](../../README.md) · **Español** · [Italiano](it.md) · [Deutsch](de.md) · [Nederlands](nl.md)

Esta pasarela permite usar la **impresora térmica A4 portátil UPrint U8** blanca (referencia **36368**, EAN **3584770741655**) desde la red de casa. El móvil o el ordenador envía el documento por Wi-Fi. La placa ESP32 prepara las páginas en blanco y negro y las transmite a la U8 mediante Bluetooth de bajo consumo (BLE). Tras la configuración, se puede apagar el ordenador. [Ficha de la UPrint U8 en España](https://www.ldlc.com/es-es/ficha/PB00717575.html)

## Instalar la placa y configurar la red

1. Abra el instalador en español en Chrome o Edge desde el ordenador. Para hacerlo sin conexión a Internet, descargue y extraiga el repositorio completo. Con Python 3 instalado, ejecute `Lancer-installateur.cmd` en Windows o `python3 tools/serve_installer.py` en macOS o Linux. [Abrir el instalador](https://drslid.github.io/UPrint_U8_36368_WiFi_Spooler/es/)
2. Elija la placa y conecte un **cable USB de datos**. En la MuseLab de 16 MB use el puerto **ESP32C6**, en la variante Elecrow el **MCU USB** y en la Atelier ESP32-WROOM-32 de 4 MB con CH340 el **único puerto USB**. Mantenga pulsado **BOOT**, pulse y suelte **RST**, **REST** o **EN** según la placa y suelte **BOOT**. Seleccione el puerto, compruebe el modelo detectado e instale el firmware. [Botones de la WROOM](../../installer/assets/esp32-wroom32.svg)
3. Desconecte y vuelva a conectar el USB sin pulsar BOOT. En el paso de Wi-Fi, seleccione el puerto, escriba el nombre y la contraseña de su red de **2,4 GHz** y anote la dirección IP. Para dejar la placa encendida, conecte una fuente USB de 5 V al puerto **CH343** de la MuseLab o al puerto único de la Atelier. La U8 utiliza su propia batería o cargador. [Esquema de la MuseLab](../../installer/assets/branchement.svg) · [Esquema de la Atelier](../../installer/assets/branchement-wroom32.svg)
4. Cargue papel térmico A4 y encienda la impresora. Abra la IP de la placa desde la red de casa y seleccione su U8 si aparecen varias. Si FlashToy está conectado, desconéctelo de la impresora. Espere a que el panel confirme la conexión Bluetooth.

## Imprimir una página de prueba

| Dispositivo | Pasos |
|---|---|
| Windows 11 | Abra **Configuración → Bluetooth y dispositivos → Impresoras y escáneres → Agregar dispositivo**. Elija **UPrint U8** con el sufijo de seis caracteres de su placa. En la aplicación, pulse **Ctrl+P** y seleccione esa cola. |
| iPhone | En Fotos o Archivos, abra **Compartir → Imprimir → Impresora** y elija **UPrint U8** en la misma red. Se confirmó en papel un documento pequeño enviado desde el iPhone al C6. El proyecto carece de certificación AirPrint. |
| Android | Active el **Servicio de impresión predeterminado** y, desde una aplicación que permita imprimir, elija **Imprimir → Todas las impresoras**. Sigue pendiente comprobar la impresión en un teléfono Android real. |

La hoja de prueba incluye una línea de **20 mm** y dos cuadrados. Si no encuentra la impresora, compruebe que puede abrir la IP de la placa desde ese dispositivo. Algunas redes de invitados aíslan los equipos. [PDF de prueba de una página](../windows/motif-a.pdf)

## Fotos, cola de impresión y carcasa

| Cola con trabajos de ejemplo | Preparación de una foto A4 |
|---|---|
| [![Controles de la cola de impresión en el panel](../../installer/assets/dashboard-queue-es.webp)](../../installer/assets/dashboard-queue-es.webp) | [![Vista previa de una foto A4 en blanco y negro](../../installer/assets/dashboard-photo-es.webp)](../../installer/assets/dashboard-photo-es.webp) |

Para preparar una foto, abra el panel en el navegador, seleccione la imagen y el modo **Foto**, ajuste los tonos y revise la vista previa A4. El cabezal imprime a 203 ppp. Si se interrumpe un envío, mire el papel antes de reintentar, ya que el documento volverá a empezar por la primera página.

Windows detectó la WROOM de 4 MB y se confirmó en papel una foto enviada directamente por IPP desde el PC. La cola de la WROOM también se instaló desde Configuración de Windows con el Microsoft IPP Class Driver. Se envió por esa cola un JPEG de unos 19,6 MB y se comprobó la vista previa A4 con la impresión en pausa. Con el C6 se confirmó la impresión desde el menú AirPrint del iPhone. Cada trabajo convertido puede ocupar hasta 11 MiB en el C6 con almacenamiento ampliado y hasta 1 MiB en la WROOM, según el espacio libre. [Pruebas con las placas](../../README.md#impression-wifi) · [Mediciones en la WROOM](../PROTOCOL.md#wroom-ipp)

El panel muestra los últimos 32 eventos. El registro descargable conserva hasta 40 eventos en la WROOM y 80 en el C6.

Para imprimir la carcasa en 3D, descargue la base y la tapa de la misma placa. Compruebe las dimensiones del circuito y del conector de su cable USB. Se verificó el laminado de ambos modelos y queda pendiente el montaje físico. [Archivos STL](../../cases/STL/) · [Descargar las dos carcasas (ZIP)](../../installer/assets/boitiers-uprint-u8.zip) · [Montaje y medidas](../../cases/LISEZMOI.md) · [Fuente editable](../../cases/boitiers.py) · [Fichas de la U8 por país](../../README.md#modeles)
