# C6-WLAN-Firmware für das P4-Display

Auf dem **Guition JC4880P443** sitzt neben dem ESP32-P4 ein ESP32-C6. Er stellt WLAN und Bluetooth bereit und hat eine eigene Firmware: den Slave-Teil von Espressifs **ESP-Hosted**. Dieser Ordner enthält alles, um diese C6-Firmware in Version **2.12.11** selbst zu bauen. Das ist dieselbe Version wie die Hostbibliothek, die im P4-Build festgelegt ist. Eingespielt wird sie über die Weboberfläche des P4, ohne Kabel.

Das ist kein Update des Heizungscontrollers und nicht die normale P4-Firmware. Es wird nichts automatisch aufgespielt.

**Im Repository liegt kein fertiges Binärabbild.** Das Ausgabeverzeichnis `dist/` wird nicht veröffentlicht. Du baust die Datei selbst. Der Builder akzeptiert nur ein Ergebnis mit genau der Prüfsumme, die in `image-manifest.json` festgelegt ist, und dieselbe Prüfsumme prüft später der P4.

## Wozu und wann

Das Board des Autors kam mit ESP-Hosted 2.3.2 auf dem C6. Damit gab es gelegentliche WLAN-Abbrüche. Nach dem Update auf 2.12.11 wurden sie selten, ganz weg sind sie nicht: In gut zwei Wochen antwortete der C6 zweimal nicht mehr, und die Überwachung hat die Steuerung neu gestartet. Vermutlich liegt das an einem Fehler im Hostteil von ESP-Hosted 2.12.11 ([Issue 243](https://github.com/espressif/esp-hosted-mcu/issues/243)). Die P4-Firmware umgeht ihn mit `CONFIG_ESP_HOSTED_MEMPOOL_PREFER_SPIRAM=y`, der Langzeittest steht noch aus. Bewiesen ist die Ursache nicht.

Welche Version auf deinem Board läuft, zeigt die Weboberfläche unter **Einstellungen → Wartung → WLAN-Modul (C6)** in der Zeile „Installiert → Ziel“. Läuft dort bereits 2.12.11, gibt es nichts zu tun. Läuft dein WLAN stabil, musst du ebenfalls nichts ändern. Als Ausgangsversion unterstützt die Updatefunktion 2.3.0 und neuer, solange sie älter als 2.12.11 ist.

## Selbst bauen

Voraussetzungen:

- ESP-IDF `5.5.5`, genau Commit `b774170ff46c393eeb5e495ea37936038d3f4f4f`. Der Builder prüft das.
- Die festgelegte Hostkomponente ESP-Hosted `2.12.11` in `firmware/managed_components/espressif__esp_hosted`, Komponentensumme `f970ce453bcd6e779e067de04488aa6212295f4a607f041d038844c8cf8edea3`. Sie wird beim Bauen der P4-Firmware geladen, siehe [Bauen, Flashen und Einrichten](../docs/BUILD.md). Das Verzeichnis wird vom Builder nicht verändert.
- Beim ersten Lauf lädt der Build weitere offizielle Komponenten herunter. Danach bleiben sie im Arbeitsverzeichnis für weitere Builds.

```bash
source /pfad/zu/esp-idf/export.sh
python3 c6-wlan/build.py
```

Der Builder verwendet `c6-wlan/.work/` als Arbeitsverzeichnis und `c6-wlan/dist/` für die Ergebnisse. Beide sind von Git ausgeschlossen und lassen sich mit `--work-dir` und `--output-dir` verlegen. Er nimmt kein Gerät in Betrieb und spricht keines an.

Was der Builder festlegt:

- Die einzelnen Slave- und Common-Dateien stehen mit Prüfsummen in `source-lock.json`, die zusätzlichen Komponenten in `dependencies.lock`. Veränderte oder zusätzliche Quelldateien lehnt er ab.
- Das `sdkconfig` wird bei jedem Lauf aus den festgelegten Defaults (`sdkconfig.defaults`) neu erzeugt. Ein altes `sdkconfig` kann die Vorgaben nicht unbemerkt überschreiben. Neue Komponentenversionen werden nicht automatisch gewählt (`IDF_COMPONENT_CHECK_NEW_VERSION=0`).
- SDIO mit 4 Datenleitungen, 40 MHz, Streaming. Die C6-Pins sind dessen feste SDIO-Pins: CMD18, CLK19, D0 bis D3 auf 20 bis 23. **Die P4-Pins 19/18/14 bis 17 gehören zur anderen Seite der Verbindung und dürfen nicht in den C6 übernommen werden.**
- C6-Reset über EN (`ESP_SDIO_GPIO_RESET=-1`). Bluetooth bleibt wie in den Espressif-Defaults enthalten, AP/STA, Wi-Fi und Peer-RPC bleiben aktiv.
- Flash DIO, 80 MHz, 4 MiB gemäß den C6-Defaults. Der SDIO-Takt von 40 MHz ist davon unabhängig.
- Keine WLAN- oder MQTT-Zugangsdaten im Abbild.
- Reproduzierbarer Build ohne wechselnden Datums- und Zeitstempel. Automatische Rollback-Funktionen bleiben wie im Espressif-Standard deaktiviert.

Das Ergebnis ist `dist/esp-hosted-c6-2.12.11-ota.bin`: ausschließlich die C6-Anwendung für das Update über die interne SDIO-Verbindung. Bootloader und Partitionstabelle gehören bewusst nicht dazu und werden beim Update nicht verändert. Daneben schreibt der Builder `dist/image-manifest.json`, die `.sha256`-Datei und das effektive `sdkconfig`.

## Ergebnis prüfen

Der Builder vergleicht sein Ergebnis mit `image-manifest.json`:

| Merkmal | Festgelegter Wert |
|---|---|
| Größe | 1.226.704 Byte |
| SHA256 | `9d8d2c442f7710e0ee7cae1831d425c6af0e28c710beba9ab8728a4c041f3cec` |
| Chip / Projekt / Version | ESP32-C6 / `network_adapter` / 2.12.11 |

Weicht dein Build davon ab, bricht der Builder mit einer Fehlermeldung ab und nimmt kein Ergebnis an. Dieselbe Größe und Prüfsumme sind in der P4-Firmware hinterlegt (`c6_image_manifest.h`), der P4 würde eine abweichende Datei also ebenfalls ablehnen. Der Builder schreibt diese Freigabeliste nie selbst um. In dem Fall die Eingaben prüfen (ESP-IDF-Commit, unveränderte Quellen, frisches Arbeitsverzeichnis) und neu bauen.

Eine vorhandene Datei lässt sich ohne Build prüfen:

```bash
python3 c6-wlan/build.py --check-only c6-wlan/dist/esp-hosted-c6-2.12.11-ota.bin
```

Geprüft werden Chip, Zielversion, Projektname, Flash-Header, App-Deskriptor, der angehängte SHA256, die Größe des OTA-Slots und die festgelegte Prüfsumme. Die Tests des Builders selbst laufen ohne Gerät:

```bash
python3 c6-wlan/test_build.py
```

Sie verwerfen falschen Chip, Flashmodus, falsche Version, fehlenden App-Deskriptor, beschädigte Prüfsumme, zu große Abbilder und veränderte oder zusätzliche Quelldateien.

Zur Slotgröße: Das ursprüngliche Espressif-C6-Projekt 2.3.0 verwendet zwei OTA-Slots mit jeweils 1536 KiB. Die neue Anwendung lässt darin 346.160 Byte frei. Die Quellvorlage von 2.12.11 würde bei einem Neuaufbau per USB größere Slots (1920 KiB) anlegen. Das Anwendungsupdate verändert die vorhandenen Slots nicht, und der Builder begrenzt das Ergebnis auf die kleineren alten Slots.

## Einspielen

1. Zuerst die P4-Firmware aus diesem Repository installieren und ihren Start abwarten.
2. Die Heizung muss vollständig aus sein: bestätigter Stillstand, kein Priming, keine ausstehenden Befehle.
3. Weboberfläche öffnen: **Einstellungen → Wartung → WLAN-Modul (C6)**.
4. Mit **C6-Status prüfen** die installierte Version und das Ziel anzeigen lassen.
5. Im Dateifeld dieses Abschnitts `esp-hosted-c6-2.12.11-ota.bin` auswählen und die **Geräte-PIN** eingeben. Die Datei gehört **nicht** in das Feld unter „Firmware aktualisieren“, das ist die P4-Firmware.
6. **C6-Update einspielen** drücken und die Rückfrage bestätigen.
7. Warten. WLAN und direkt angebundene Fühler werden kurz getrennt, danach startet der P4 neu. Nicht erneut senden.
8. Nach dem Neustart zeigt „Installiert → Ziel“ die neue Version. Erst diese Anzeige bestätigt den Erfolg.

Die Oberfläche gibt es auf Deutsch und Englisch. Die Statusabfrage `GET /api/c6` verändert die C6-Firmware nicht. Der Upload läuft über `POST /api/c6/ota?pin=…`. Ein automatisches Update beim Booten gibt es nicht.

## Ablauf und Schutzmechanismen

- Voraussetzung ist ein frisch bestätigter Stillstand ohne Priming und ohne ausstehende Befehle. Während des Updates sind alle Startwege verriegelt, einschließlich Automatik, Zeitplänen und Home Assistant.
- Die Datei wird vollständig in einen vorübergehenden PSRAM-Puffer geladen. Größe und SHA-256 werden vor dem ersten Schreibbefehl an den C6 geprüft. Falsche, beschädigte oder abgebrochene Uploads werden ohne Änderung am C6 verworfen.
- Dateiupload und C6-Übertragung sind jeweils zeitlich begrenzt. Fehlt Speicher, bricht das Update vor dem Schreiben ab.
- Die Übertragung über SDIO läuft in Blöcken von höchstens 1024 Byte. Der Bus zur Heizung und der Bus-Watchdog laufen weiter. Vor jedem Block und vor der Aktivierung wird der Stillstand erneut geprüft. WLAN-Neuverbindung, Scan, weitere Firmwareupdates und manuelle Neustarts sind währenddessen verriegelt.
- Bei Ausgangsversionen vor 2.6 aktiviert `END` bereits und plant den C6-Neustart. Ab 2.6 gibt es die getrennte Aktivierung, die der P4 dann zusätzlich sendet.
- Nach einem begonnenen C6-Update startet der P4 zur Synchronisierung neu, auch bei einem Fehler. Das alte Protokoll kennt kein `ABORT`, und es gibt keinen automatischen Wiederholversuch. Ein Fehler oder Timeout bei `END` oder `ACTIVATE` kann bereits aktiviert haben und wird deshalb zunächst als unbestätigt behandelt.
- Der Versuch bleibt im NVS vermerkt. Erst die nach dem Neustart tatsächlich gemeldete Zielversion bestätigt den Erfolg. Die Webseite wartet mit begrenzten Statusabfragen und behauptet bei einem Verbindungsabbruch keinen sicheren Rückfall.

Die Heizung muss vorher vollständig aus sein. Das Netzteil der Heizung wird nicht geschaltet. Nach dem Neustart gilt wieder die gespeicherte Automatik mit ihren üblichen Wartezeiten und nur mit gültigen Sensor-, Tank- und Busdaten.

## Notzugang zum C6 per Kabel

Dieser Weg ist aus dem Schaltplan abgeleitet, nicht erprobt.

Laut Herstellerschaltplan (Blatt „Expand IO“, Bezugsquelle siehe [Herstellerquellen](../hardware/guition-jc4880p443/README.md)) führt die 2×13-Stiftleiste **JP1** die Boot-Leitungen des C6 heraus. Diese Pins sind vom Heizungsanschluss (JP1/1, 6, 8, 19) nicht belegt. Die Pinnummern sind Steckerpositionen. Pin 1 vor dem Anschließen am eigenen Board prüfen.

| JP1 | Signal | USB-UART-Adapter (**3,3 V**) |
|---|---|---|
| 16 | GND | GND |
| 20 | C6_U0RXD | TX |
| 22 | C6_U0TXD | RX |
| 24 | C6_IO9 (Boot-Strap, 5,1 kΩ Pull-up) | für Download-Modus auf GND |
| 26 | C6_CHIP_PU (EN, 10 kΩ Pull-up) | kurz auf GND = C6-Reset |

Der P4 treibt den C6-Reset selbst (GPIO54). Deshalb vorher den P4 ruhigstellen: BOOT (SW1) halten, RESET (SW2) drücken und loslassen, dann BOOT loslassen. Der P4 bleibt im ROM-Downloadmodus und lässt die Leitung los. Anschließend JP1/24 auf GND legen, JP1/26 kurz auf GND tippen und JP1/24 wieder lösen. Danach antwortet der ROM-Bootloader des C6:

```bash
esptool.py --chip esp32c6 -p /dev/ttyUSB0 -b 115200 read_flash 0 0x400000 c6-sicherung.bin   # Sicherung
esptool.py --chip esp32c6 -p /dev/ttyUSB0 -b 115200 write_flash 0 c6-sicherung.bin           # Rückspielen
```

Wer sichergehen will, legt auf diesem Weg vor dem ersten C6-Update eine vollständige Sicherung (4 MiB) an. Die Notfallreparatur heißt dann: Sicherung zurückschreiben, P4 neu starten. Die Heizung muss dafür aus sein. Der P4 steht während der Arbeit im Downloadmodus und bedient den Bus nicht.

## Grenzen

- Für einen fehlgeschlagenen C6-Start nach dem Update ist kein Rückfall garantiert. Dann kann der Kabelzugriff oben nötig sein, und der ist nicht erprobt.
- Geprüft am Gerät ist das Update von 2.3.2 auf 2.12.11 an einem Board: Neustart des C6, AP/STA und Wiederverbindung liefen danach. Andere Ausgangsversionen und andere Boardrevisionen sind nicht geprüft.
- Welche Firmware und welchen Bootloader der Hersteller ab Werk aufspielt, ist nicht im Einzelnen bekannt. Die ursprüngliche Espressif-Konfiguration 2.3.0 nennt QIO/80 MHz, dieser Build verwendet den konservativeren DIO-Standard. Die Übereinstimmung von Protokoll und Referenzlayout ersetzt keinen Test auf dem eigenen Board.
- Statischer DIRAM-Bedarf des C6: 212.232 von 452.112 Byte (46,94 %). Das ist ein Linkerwert, keine gemessene Laufzeitreserve.
- Die Prüfsumme ist fest. Ein Build mit anderen Eingaben lässt sich ohne Änderung der Freigabeliste in der P4-Firmware nicht einspielen.

## Lizenz

Die Quellen von ESP-Hosted, ESP-IDF und den weiteren Komponenten bleiben bei ihren jeweiligen Lizenzen. Das C6-Abbild war nicht Teil der Lizenzprüfung des P4-Builds. Vor einer Weitergabe fertiger Abbilder wären seine Komponenten und deren Lizenz- und NOTICE-Texte gesondert aufzunehmen. Den Stand beschreibt [LICENSE-STATUS.md](../LICENSE-STATUS.md).

Referenzen:

- [ESP-Hosted 2.12.11 im Espressif Component Registry](https://components.espressif.com/components/espressif/esp_hosted/versions/2.12.11)
- [Offizielles Beispiel: Slave-Update über den Host](https://components.espressif.com/components/espressif/esp_hosted/versions/2.12.11/examples/host_performs_slave_ota?language=en)
- [Ursprüngliche 2.3.0-C6-Partitionstabelle](https://github.com/espressif/esp-hosted-mcu/blob/e7df50070d38c2/slave/partitions.esp32c6.csv)
- [Ursprüngliche 2.3.0-C6-Defaults](https://github.com/espressif/esp-hosted-mcu/blob/e7df50070d38c2/slave/sdkconfig.defaults.esp32c6)

## English

The Guition JC4880P443 carries an ESP32-C6 next to the ESP32-P4. The C6 provides Wi-Fi and Bluetooth and runs the slave part of Espressif's ESP-Hosted. This folder builds that C6 firmware in version 2.12.11, matching the host library pinned in the P4 build. It is installed through the P4 web interface, without a cable.

**When you need it:** The author's board shipped with ESP-Hosted 2.3.2 and showed occasional Wi-Fi dropouts. After updating to 2.12.11 they became rare but did not stop: the C6 went silent twice in a good two weeks, and the watchdog restarted the controller. The likely cause is a bug in the host part of ESP-Hosted 2.12.11 (issue 243); the P4 firmware works around it with `CONFIG_ESP_HOSTED_MEMPOOL_PREFER_SPIRAM=y`. This is not proven, and the long-term test is pending. Your installed version is shown in the web interface under Settings → Maintenance → Wi-Fi module (C6).

**Build:** No prebuilt binary is published. Activate ESP-IDF 5.5.5 (commit `b774170f…`), build the P4 firmware once so the pinned ESP-Hosted component is present, then run `python3 c6-wlan/build.py`. The builder only accepts a result that matches the size and SHA256 pinned in `image-manifest.json`, and the P4 firmware checks the same values. Check an existing file with `--check-only`.

**Install:** Heater fully stopped. In Settings → Maintenance → Wi-Fi module (C6) select `esp-hosted-c6-2.12.11-ota.bin`, enter the device PIN and choose "Install C6 update". The P4 verifies the whole file before writing, blocks all heater starts during the transfer and restarts afterwards. Only the version reported after the restart confirms success.

**Limits:** There is no guaranteed fallback if the C6 fails to boot. A wired recovery path over header JP1 (UART on pins 20/22, IO9 on 24, EN on 26, 3.3 V) is derived from the vendor schematic and untested. Bootloader and partition table are not changed. The C6 image was not part of the license review of the P4 build.
