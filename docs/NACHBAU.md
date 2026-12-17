# Nachbau: von der Heizung bis zum ersten Start

[English version](NACHBAU.en.md)

Diese Seite führt in der richtigen Reihenfolge durch den Nachbau. Lies sie einmal ganz, bevor du Teile bestellst. Die tägliche Bedienung steht danach in [BEDIENUNG.md](BEDIENUNG.md).

Du baust das Gerät selbst und betreibst es auf eigenes Risiko. Etwas Löten gehört dazu. Fertige Firmware-Dateien gibt es nicht, du baust die Firmware mit ESP-IDF selbst.

## Inhalt

1. [Passt deine Heizung?](#1-passt-deine-heizung)
2. [Sicherheit](#2-sicherheit)
3. [Teile](#3-teile)
4. [Heizungswerte am Original-Bedienteil ablesen](#4-heizungswerte-am-original-bedienteil-ablesen)
5. [Optional: Bus mit dem Sniffer mitlesen](#5-optional-bus-mit-dem-sniffer-mitlesen)
6. [ESP-IDF einrichten und Chip-Revision prüfen](#6-esp-idf-einrichten-und-chip-revision-prüfen)
7. [Firmware bauen und aufspielen](#7-firmware-bauen-und-aufspielen)
8. [Einrichtung am Tisch](#8-einrichtung-am-tisch)
9. [WLAN-Modul (C6): Update nötig?](#9-wlan-modul-c6-update-nötig)
10. [Verdrahten](#10-verdrahten)
11. [Anschluss an die Heizung und erster Start](#11-anschluss-an-die-heizung-und-erster-start)
12. [Fehlersuche](#12-fehlersuche)
13. [Updates und Rückbau](#13-updates-und-rückbau)

## 1. Passt deine Heizung?

Die Steuerung ersetzt das Bedienteil einer chinesischen Diesel-Luftheizung mit dem sogenannten Blue-Wire-Bus. Sie passt nur, wenn alle drei Merkmale zutreffen:

| Merkmal | So prüfst du es |
|---|---|
| Drei Adern zwischen Bedienteil und Heizung: rot, schwarz, blau | Kabel am Bedienteil oder am Stecker ansehen |
| Bedienteil mit LCD-Anzeige und geschütztem Menü über die PIN 1688 | Am Bedienteil das Einstellmenü aufrufen und 1688 eingeben |
| Dreieckiger 3-poliger Stecker (Typ DJ7031A-4.8) | Stecker zwischen Bedienteil und Kabelbaum ansehen |

Das Protokoll auf dem Bus kommt aus dem **Steuergerät der Heizung**, nicht aus dem Bedienteil. Ein passend aussehendes Bedienteil an einem Steuergerät mit anderem Protokoll funktioniert also nicht.

Nicht passend sind unter anderem neuere Vevor-Heizungen mit anderem Protokoll (4.800 Baud, Frames beginnen mit `AA`), Heizungen mit reiner Bluetooth- oder App-Bedienung und Geräte mit anderer Aderzahl. Ein sicheres äußeres Merkmal für das Protokoll gibt es nicht. Gewissheit bringt der [Sniffer](#5-optional-bus-mit-dem-sniffer-mitlesen) oder später die Anzeige **Bus OK**.

**Erprobt** ist die Steuerung an einer einzelnen 12-V-Heizung. An einer 24-V-Heizung und an anderen Heizungen ist sie nicht erprobt. Die Steuerung selbst hängt nicht von der Bordspannung ab (eigene 5-V-Versorgung, Busleitung mit 5 V).

## 2. Sicherheit

- **Kohlenmonoxid.** Eine Dieselheizung verbrennt Kraftstoff. Bei undichter Abgasführung entsteht geruchloses, tödliches Kohlenmonoxid (CO). In Innenräumen, Fahrzeugen, Wohnwagen und Booten nur mit einem geprüften CO-Melder (EN 50291) betreiben. Die Steuerung ersetzt keinen CO-Melder.
- **Kein Relais und kein Schalter, der die Heizung im Betrieb vom Strom trennt.** Die Heizung braucht nach dem Ausschalten ihren Nachlauf, um die Brennkammer abzukühlen. Ausschalten immer über **Stopp**. Stromlos machen erst, wenn sie nach dem Nachlauf **Aus/Standby** meldet.
- **Erster Brennversuch im Freien,** mit Abstand zu allem Brennbaren, mit freiem Abgasrohr und freier Ansaugung, unter Aufsicht.
- **Original-Bedienteil aufbewahren.** Es ist deine Rückfallebene. Es wird nur abgesteckt, nicht verändert.
- **Niemals 12 V oder 24 V an die rote oder blaue Ader.** Rot ist die 5-V-Versorgung des Bedienteils, Blau die Datenleitung. Die Bordspannung gehört nicht an den Pegelwandler und nicht an das Display.
- **Original-Bedienteil und Steuerung nie gleichzeitig am Bus.** Die Steuerung arbeitet als einziger Bus-Master.
- **Weboberfläche ohne Anmeldung.** Wer in deinem Netz oder im Hotspot der Steuerung ist, kann die Heizung über die Webseite und HTTP-Befehle starten und stoppen. Nur Heizungswerte und Updates sind mit der PIN geschützt. Betreibe die Steuerung nur in einem Netz, dem du vertraust, und ändere Hotspot-Kennwort und PIN (Abschnitt 7 und 8).
- **Zeitschaltuhr, Automatik und Fernsteuerung** starten die Heizung ohne Aufsicht. Abgasführung, Tankstand und Belüftung müssen dafür dauerhaft in Ordnung sein.
- **Priming** (Kraftstoffleitung vorfüllen) nur bei stehender Heizung und nur so lange wie nötig. Zu viel Diesel sammelt sich in der Brennkammer.
- **Ausfall der Steuerung.** Was die Heizung tut, wenn die Steuerung ausfällt oder die Datenleitung abreißt, entscheidet ihr Steuergerät. Ob und wann sie dann von selbst abschaltet, ist nicht geprüft. Im Notfall: Steuerung abziehen, Original-Bedienteil anstecken, dort ausschalten.
- **Kein Sicherheitsbauteil.** Überhitzungs- und Flammüberwachung liegen in der Heizung. Diese Steuerung ist ein Hobbyprojekt ohne Zulassung und ohne Gewähr.

## 3. Teile

Preise sind grobe Richtwerte vom Dezember 2026.

### Pflicht

| Teil | Hinweise | ca. Preis |
|---|---|---|
| Display-Board **Guition JC4880P443** (ESP32-P4 mit ESP32-C6, 4,3 Zoll, 480 × 800, Touch), Variante `JC4880P443C_I_W` ohne oder `JC4880P443C_I_W_Y` mit Gehäuse | Hersteller: [guition.com](https://www.guition.com/esp32p4-display-module/esp32p4-display). Chip-Revision beachten, siehe unten | 30 € |
| Pegelwandler 3,3 V / 5 V, bidirektional, mit BSS138 und Pull-up-Widerständen | zum Beispiel [Adafruit 757](https://www.adafruit.com/product/757) oder SparkFun BOB-12009. Module mit der Beschriftung VA/VB statt HV/LV haben meist einen anderen Chip und passen nicht | 5 € |
| Verlängerungskabel für das Bedienteil, 3-polig, dreieckiger Stecker (DJ7031A-4.8) | wird aufgeschnitten. So bleibt der Kabelbaum der Heizung unverändert | 10 € |
| 5-V-Versorgung mit USB-C, mindestens 2 A | im Fahrzeug ein Kfz-USB-C-Adapter oder eine 12/24-V-Einbaubuchse mit USB-C, im Haus ein USB-Netzteil. Die 12-V-Zuleitung mit eigener Sicherung absichern | 5 bis 10 € |
| USB-C-Datenkabel | zum Flashen und als Versorgungskabel. Reine Ladekabel funktionieren zum Flashen nicht | 3 € |
| Dupont-Kabel Buchse-Buchse, Schrumpfschlauch | | 5 € |
| CO-Melder nach EN 50291-1, für Fahrzeuge und Boote zusätzlich EN 50291-2 | auf den zulässigen Temperaturbereich achten | 30 € |

Werkzeug: Lötkolben, Multimeter, Abisolierzange, Seitenschneider.

### Optional

| Teil | Wofür | ca. Preis |
|---|---|---|
| Echtzeituhr DS3231 (Modul ZS-042) mit Knopfzelle CR2032 | Zeitschaltuhr ohne Internet. Ohne Uhr stellt sich die Zeit im Heimnetz über das Netzwerk | 5 € |
| Temperatur- und Feuchtesensor SHT3x oder SHT4x | Raumtemperatur im Gerät. Ohne Sensor braucht der Thermostatbetrieb eine andere Quelle, zum Beispiel MQTT oder den Funk-Raumfühler | 8 bis 12 € |
| Stiftleiste 2 × 13, Raster 2,54 mm | nur falls JP1 an deinem Board unbestückt ist | 1 € |
| [Funk-Raumfühler](../raumfuehler/README.md) mit ESP32-C3 | eigenes Unterprojekt | |
| [Tankwaage](../tankwaage/README.md) mit ESP8266 und HX711 | eigenes Unterprojekt | |

### Nicht verwechseln

Das ähnliche Waveshare **ESP32-P4-WIFI6-Touch-LCD-4.3** hat dasselbe Display, aber eine 40-polige Stiftleiste und eine andere Belegung. Es passt nicht.

### Chip-Revision des ESP32-P4

Die Firmware ist für ESP32-P4-Revisionen **unter v3** gebaut und läuft auf einem Board mit **v1.3**. Espressif stellt v1.3 ein. Boards mit v3.x sind bereits im Handel, teils ohne Kennzeichnung (manchmal steht „V3“ in der Artikelnummer oder auf der Platine). Ein Abbild für beide Revisionen ist nicht möglich. Ein Build für v3.x ist in diesem Projekt auf keinem Gerät getestet.

Prüfe die Revision deshalb gleich nach Erhalt des Boards, solange du es noch zurückgeben kannst (Abschnitt 6).

## 4. Heizungswerte am Original-Bedienteil ablesen

Sieben Werte bestimmen das Kraftstoff-Luft-Gemisch. Sie unterscheiden sich von Heizung zu Heizung und stehen im geschützten Menü des Original-Bedienteils (PIN 1688). Lies sie **vor dem Umbau** ab und notiere sie:

| Original-Menü | Bedeutung | Feld in der Steuerung | Vorlage `app_config.h` |
|---|---|---|---|
| P x.x Hz (kleiner Wert) | Pumpe, untere Grenze | Förderpumpe, Untere Grenze | `APP_PUMP_MIN_DHZ`, in 0,1 Hz (1,6 Hz = 16) |
| P x.x Hz (größerer Wert) | Pumpe, obere Grenze | Förderpumpe, Obere Grenze | `APP_PUMP_MAX_DHZ` |
| xxxx RPM (kleiner Wert) | Gebläse, untere Grenze | Gebläse, Untere Grenze | `APP_FAN_MIN_RPM` |
| xxxx RPM (größerer Wert) | Gebläse, obere Grenze | Gebläse, Obere Grenze | `APP_FAN_MAX_RPM` |
| U-12 / U-24 | Betriebsspannung | Betriebsspannung | `APP_VOLTAGE_DV` 120 oder 240 |
| SN-1 / SN-2 | Drehzahlsensor | Drehzahlsensor | `APP_FAN_SENSOR` 1 oder 2 |
| PF-1 bis PF-6 | Glühkerzenstufe | Glühkerze | `APP_GLOW_POWER` 1 bis 6 |

Die Steuerung sendet diese Werte bei jedem Datenaustausch mit. Was die Heizung damit macht, hängt laut Protokollbeschreibung vom ersten Byte des Datenpakets ab:

- **Normalbetrieb (`78`):** Die Heizung ignoriert Pumpengrenzen, Gebläsegrenzen und Betriebsspannung. Sie arbeitet mit den Werten, die sie vom Original-Bedienteil gespeichert hat.
- **Nach einer Änderung in der Steuerung (`76`):** Zehn Datenpakete gehen mit dieser Kennung raus. Die Heizung übernimmt die Werte und speichert sie dauerhaft.
- **Drehzahlsensor (SN) und Glühkerzenstufe (PF):** Für diese beiden nennt die Protokollbeschreibung keine solche Ausnahme. Rechne damit, dass sie in jedem Datenpaket wirken, auch im Normalbetrieb. Sie müssen deshalb schon vor dem ersten Anschließen stimmen.

Trage trotzdem alle sieben Werte richtig ein: Aus den Pumpengrenzen berechnet die Steuerung, welche Leistung sie anfordert. Weichen sie von den Werten in der Heizung ab, läuft die Pumpe mit einer anderen Frequenz als eingestellt. Falsche Werte, die an die Heizung übertragen werden, führen zu schlechter Verbrennung oder Störabschaltungen. Die Vorgaben in der Vorlage sind die Werte einer einzelnen Heizung und keine allgemeine Empfehlung.

Du kannst die Werte vor dem Bauen in `app_config.h` eintragen oder nach dem Flashen am Gerät (Abschnitt 8). Die Werte aus `app_config.h` gelten nur beim allerersten Start, danach zählt, was im Gerät gespeichert ist.

## 5. Optional: Bus mit dem Sniffer mitlesen

Wenn du vor dem Kauf des Displays wissen willst, ob deine Heizung das Blue-Wire-Protokoll spricht, kannst du den Bus mit einem gewöhnlichen ESP32 und ESPHome mitlesen. Das Original-Bedienteil bleibt dabei angeschlossen, nichts wird aufgetrennt. Aufbau und Auswertung stehen in [esphome/README.md](../esphome/README.md).

Bei passendem Protokoll erscheinen fortlaufend Pakete von 48 Bytes, etwa eines pro Sekunde: ein 24-Byte-Frame des Bedienteils, der mit `76 16` oder `78 16` beginnt, direkt gefolgt von der 24-Byte-Antwort der Heizung mit `76 16`. Die Bytes 5 bis 12 und Byte 16 des Bedienteil-Frames enthalten die Heizungswerte aus Abschnitt 4.

## 6. ESP-IDF einrichten und Chip-Revision prüfen

Du brauchst **ESP-IDF 5.5.5** mit den Werkzeugen für `esp32p4`, dazu Git. Die Installation beschreibt Espressif: [Get Started, ESP-IDF v5.5](https://docs.espressif.com/projects/esp-idf/en/release-v5.5/esp32p4/get-started/index.html). Unter Windows funktioniert der ESP-IDF-Installer mit der mitgelieferten Eingabeaufforderung, dort entfällt der Aufruf von `export.sh`.

Board mit dem USB-C-Datenkabel an den PC anschließen, an die USB-C-Buchse näher am Pin-1-Ende von JP1 (im Foto in Abschnitt 10 „USB-C: Flashen und Versorgung“). Sonst ist nichts angeschlossen. Dann:

```sh
. /pfad/zu/esp-idf/export.sh
esptool.py --chip esp32p4 -p /dev/ttyACM0 chip_id
```

Den Anschluss anpassen, unter Windows etwa `COM5`. In der Ausgabe steht eine Zeile wie `Chip is ESP32-P4 (revision v1.3)`. Der Befehl liest nur und schreibt nichts.

- **v1.x:** passt, weiter mit Abschnitt 7.
- **v3.x:** Die Firmware dieses Projekts startet darauf nicht. Für einen eigenen Versuch entfernst du in `firmware/sdkconfig.defaults` die beiden Zeilen zur Chip-Revision und baust in einem frischen Buildordner. Das ist ungetestet. Rechne damit, dass Display, Flash-Versorgung oder WLAN nicht auf Anhieb laufen.

Wird das Board nicht gefunden: **BOOT** gedrückt halten, **RST** kurz drücken, **BOOT** loslassen, Befehl wiederholen. Weitere Ursachen sind ein reines Ladekabel, die falsche USB-C-Buchse oder ein USB-Hub. Unter Linux braucht dein Benutzer Zugriff auf den Anschluss (Gruppe `dialout`, unter Arch `uucp`).

## 7. Firmware bauen und aufspielen

Beim Flashen ist das Display **nicht** mit der Heizung verbunden.

```sh
git clone https://github.com/Bastelix-Lab/dieselheizung-p4.git
cd dieselheizung-p4
cp firmware/main/app_config.h.example firmware/main/app_config.h
```

**Vor dem Bauen `firmware/main/app_config.h` anpassen:**

- `APP_AP_PASS`: Das Kennwort des Geräte-Hotspots. Die Vorgabe `heizung12` steht öffentlich in diesem Repository. Wähle ein eigenes Kennwort mit mindestens 8 Zeichen. Der Hotspot läuft auch im Heimnetzbetrieb unsichtbar weiter. Wenn du den Funk-Raumfühler oder die Tankwaage über den Hotspot betreiben willst, muss dort vor dem Bauen dasselbe Kennwort eingetragen sein: beim Raumfühler in `raumfuehler/firmware/components/wlan/include/wlan.h` (`WLAN_HEIZUNG_PASS`), bei der Tankwaage in `tankwaage/firmware/main/device_config.h` (`TW_HEATER_AP_PASSWORD`).
- Die sieben Heizungswerte aus Abschnitt 4, wenn du sie nicht lieber am Gerät einträgst.

WLAN-Zugangsdaten gehören nicht in diese Datei. Sie werden später am Gerät eingetragen und liegen dann in dessen Speicher.

```sh
. /pfad/zu/esp-idf/export.sh
cd firmware
export IDF_COMPONENT_CHECK_NEW_VERSION=0
idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

Unter Windows heißt die Zeile mit `export` anders:

| Fenster | Befehl |
|---|---|
| Eingabeaufforderung (cmd) | `set IDF_COMPONENT_CHECK_NEW_VERSION=0` |
| PowerShell | `$env:IDF_COMPONENT_CHECK_NEW_VERSION = "0"` |

Statt `cp` nimmst du in der Eingabeaufforderung `copy` und schreibst die Pfade mit `\`.

Ohne `IDF_COMPONENT_CHECK_NEW_VERSION=0` bricht die Konfiguration mit „Missing required kconfig option“ ab. Der erste Build lädt die festgelegten Komponenten aus dem Netz und dauert einige Minuten. `flash` schreibt Bootloader, Partitionstabelle und Anwendung. `monitor` zeigt das Startprotokoll, mit `Strg+]` beendest du es.

Die [Startanimation](../boot-animation/README.md) ist optional und wird getrennt eingespielt. Die Bedienoberfläche funktioniert auch ohne sie.

Weitere Einzelheiten zum Build und zu den automatischen Tests stehen in [BUILD.md](BUILD.md).

## 8. Einrichtung am Tisch

Weiterhin ohne Heizung, das Display nur an USB. Ohne Heizung zeigt es **Bus still** und sperrt Start und Priming. Das ist richtig so.

### 8.1 Hotspot und WLAN

Beim ersten Start öffnet das Display ein eigenes WLAN mit dem Namen **Dieselheizung** und deinem Kennwort aus `APP_AP_PASS`. Name und Kennwort stehen auch auf der Display-Seite **Übersicht**.

![Display-Seite Übersicht im Hotspot-Betrieb](images/nachbau/display-uebersicht-hotspot.png)

*Das Bild zeigt die Werksvorgabe des Kennworts. Alle Bilder auf dieser Seite sind am PC mit Demodaten erzeugt.*

1. Mit Handy oder Laptop in dieses WLAN gehen. Die Einrichtungsseite öffnet sich meist von selbst, sonst `http://192.168.4.1` aufrufen.
2. Das Zahnrad oben rechts antippen, Reiter **Verbindung**. Dort steht „Hotspot aktiv · noch kein Netz gespeichert“. **Netze suchen** antippen, dein WLAN auswählen, Kennwort eingeben, **Speichern und neu starten**. Unter **Verbindungsart** bleibt **Heim-WLAN** ausgewählt, auch wenn gerade der Hotspot läuft.

   ![Weboberfläche im Hotspot, Reiter Verbindung](images/nachbau/web-einrichtung-hotspot-dialog.png)

3. Nach dem Neustart ist das Display in deinem Netz unter `http://dieselheizung.local` erreichbar. Klappt der Name nicht, nimm die IP-Adresse. Sie steht auf der Display-Seite **Übersicht** und in deinem Router.

Findet das Display dein WLAN nicht, öffnet es wieder den Hotspot: beim Einschalten nach etwa 30 Sekunden, bei einem Ausfall im Betrieb nach etwa 2 Minuten. Es sucht danach alle 5 Minuten weiter nach deinem WLAN.

Prüfe die Empfangsstärke am späteren Einbauort (Weboberfläche, Zeile WLAN). Besser als −70 dBm ist gut, schlechter als −85 dBm ist zu schwach. Metall in der Nähe der Platine kostet viel Empfang.

### 8.2 PIN ändern

Heizungswerte und Firmware-Updates sind mit einer PIN geschützt. Die Werks-PIN ist **1688**, wie im Menü des Original-Bedienteils, und steht damit ebenfalls öffentlich in diesem Repository. Ändere sie unter **Einstellungen**, Reiter **Geschützt**, **PIN ändern**. Sie gilt für Display und Weboberfläche. Bei verlorener PIN hilft nur erneutes Flashen per USB mit gelöschtem Speicher, dabei gehen alle Einstellungen verloren.

### 8.3 Heizungswerte eintragen

Unter **Einstellungen**, Reiter **Geschützt** (PIN eingeben, **Entsperren**) die Werte aus Abschnitt 4 eintragen oder kontrollieren.

![Reiter Geschützt mit den Heizungswerten](images/nachbau/web-einstellungen-geschuetzt-fenster.png)

Einen Knopf zum Speichern gibt es hier nicht: Jedes Antippen von **−**, **+** oder einer Auswahl wird sofort gespeichert. Änderst du später einen Wert bei angeschlossener Heizung, speichert die Heizung ihn außerdem dauerhaft. Trage die Werte deshalb genau so ein, wie sie im Original-Menü stehen. Die Schaltfläche **Werte an die Heizung übertragen** brauchst du normalerweise nicht.

### 8.4 Tank

Ohne bekannten Tankinhalt sperrt die Steuerung jeden Start, auch über MQTT und Zeitschaltuhr. Unter **Einstellungen**, Reiter **Tank & Verbrauch**:

1. Unter **Tank und Waage** die Vorratsquelle **Manuell** lassen, den **Maximalen Tankinhalt** in Litern eintragen und **Tankkonfiguration speichern**.
2. Unter **Tankinhalt verwalten** die aktuelle Menge in Litern eintragen und **Aktuellen Tankinhalt setzen**.

![Reiter Tank und Verbrauch](images/nachbau/web-einstellungen-tank-verbrauch-fenster.png)

Die Steuerung schätzt den Verbrauch aus der Pumpenfrequenz. Unter 5 % des Tankinhalts sind neue Starts und Priming gesperrt, ein laufender Heizbetrieb bleibt erhalten. Die Schätzung ist unkalibriert und ersetzt keine Füllstandsmessung. Mehr dazu in [BEDIENUNG.md](BEDIENUNG.md).

### 8.5 Raumtemperatur und Ersatzfrequenz

Im Thermostatbetrieb regelt die Steuerung nach einer Raumtemperatur: von außen gemeldet (MQTT, Funk-Raumfühler) oder vom Sensor im Gerät. Welcher Fühler regelt, stellst du unter **Einstellungen**, Reiter **Heizung** ein.

Fällt jede Quelle aus, läuft eine laufende Heizung mit einer festen **Ersatzfrequenz** weiter, ohne Temperaturregelung. Stelle sie unter **Einstellungen**, Reiter **Heizung**, **Frostschutz bei Fühlerausfall** ausdrücklich ein. Wähle einen kleinen Wert nahe der unteren Pumpengrenze, der zu deinem Raum passt.

Den Sensor im Gerät gleichst du mit einem Vergleichsthermometer ab (**Fühler benennen und einmessen**).

### 8.6 Uhrzeit, Sprache, MQTT

- Im Heimnetz stellt sich die Uhr selbst, die Echtzeituhr hält sie ohne Netz. Im reinen Hotspot-Betrieb: **Einstellungen**, Reiter **Heizung**, **Uhr auf Browser-Zeit stellen**.
- Deutsch oder Englisch wählst du am Display und in der Weboberfläche.
- Für Home Assistant oder eine andere Haussteuerung trägst du unter **Einstellungen**, Reiter **Verbindung**, den MQTT-Broker ein. Einzelheiten in [HOME_ASSISTANT.md](HOME_ASSISTANT.md) und [API.md](API.md).

## 9. WLAN-Modul (C6): Update nötig?

Das WLAN läuft über einen zweiten Chip auf dem Board, einen ESP32-C6 mit eigener Firmware (ESP-Hosted) vom Board-Hersteller. Welche Version auf deinem Board läuft, zeigt die Weboberfläche unter **Einstellungen**, Reiter **Wartung**, **WLAN-Modul (C6)**.

Für einen ersten Betrieb ist kein Update nötig. Die Erfahrung an einem einzelnen Board:

- Mit der ausgelieferten Version 2.3.2 lief das WLAN, es gab aber gelegentlich dauerhafte Abbrüche. Die Steuerung erkennt einen stummen C6 und startet sich im Heizungsstillstand neu.
- Nach dem Update auf 2.12.11 wurden sie selten: zwei Ausfälle in gut zwei Wochen, beide durch den Neustart behoben. Gegen die vermutete Ursache enthält die Firmware eine Abhilfe, deren Langzeittest noch aussteht.
- Der Bluetooth-Empfang des Funk-Raumfühlers ist nur mit 2.12.11 erprobt.

Wenn du aktualisieren willst: Das C6-Abbild baust du selbst aus festgelegten Quellen und spielst es über die Weboberfläche ein. Ablauf, Schutzmechanismen und Risiken stehen in [c6-wlan/README.md](../c6-wlan/README.md). Ein fehlgeschlagenes C6-Update lässt sich nur per Kabel reparieren.

## 10. Verdrahten

Heizung und Display sind beim Verdrahten stromlos.

### 10.1 Das Board

![Board-Rückseite mit Anschlüssen](images/nachbau/board-anschluesse.jpg)

*Rückseite des Boards, JP1 rechts mit Pin 1 oben. Grün: wird gebraucht. Grau: nicht verwenden.*

| Bezeichnung | Was | Wofür |
|---|---|---|
| JP1 | Stiftleiste 2 × 13 | Busleitung zur Heizung über den Pegelwandler, Uhr und Sensor |
| USB-C (zwei Buchsen) | Versorgung und Datenverbindung | Zum Flashen und für die Versorgung im Betrieb die Buchse näher am Pin-1-Ende von JP1. Die zweite Buchse wird nicht gebraucht |
| BOOT, RST | zwei kleine Taster am Rand | Download-Modus von Hand |
| CN3 | 4-poliger Stecker | wird nicht gebraucht, mögliche Alternative für Uhr und Sensor (Abschnitt 10.3) |

Die Pinnummern an JP1 und CN3 sind Steckerpositionen, keine GPIO-Nummern.

**So wird JP1 gezählt:** zwei Reihen mit je 13 Stiften. Neben der Stiftleiste steht auf der Platine „25“. Pin 25 liegt am einen Ende einer Reihe, Pin 1 am anderen Ende derselben Reihe. In der Reihe von Pin 1 liegen die ungeraden Nummern 1, 3, 5 bis 25, in der anderen Reihe die geraden 2, 4, 6 bis 26. Pin 2 liegt also direkt neben Pin 1 in der anderen Reihe.

![JP1-Belegung: Busleitung an Pin 1, 6, 8 und 19, Uhr und Sensor an Pin 3, 5, 23 und 25](images/nachbau/jp1-belegung.png)

| JP1 Pin | Belegung | Verwendung |
|---|---|---|
| 1, 3 | 3,3 V | Pin 1 an LV des Pegelwandlers, Pin 3 für Uhr und Sensor |
| 2, 4 | **5 V** | **nicht verwenden** |
| 5, 6 | Masse | Pin 6 an GND des Pegelwandlers, Pin 5 für Uhr und Sensor |
| 8 | GPIO33 | Busleitung, Empfang |
| 19 | GPIO32 | Busleitung, Senden |
| 23, 25 | I²C SDA, SCL | Uhr und Sensor |
| 20 bis 26 gerade | WLAN-Chip | **nicht verwenden** |

**Kontrollmessung vor dem Verdrahten:** Board nur an USB, nichts an JP1 angeschlossen. Pin 1 gegen Pin 6 muss etwa 3,3 V zeigen, Pin 2 gegen Pin 6 etwa 5 V. Stimmt das nicht, hast du dich verzählt.

Die Belegung ist aus dem Herstellerschaltplan ausgewertet. Die Bezugsquelle der Herstellerunterlagen steht in [hardware/guition-jc4880p443/README.md](../hardware/guition-jc4880p443/README.md).

### 10.2 Busleitung über den Pegelwandler

Der Prozessor verträgt an seinen Eingängen keine 5 V. Deshalb läuft die blaue Datenader über einen Kanal des Pegelwandlers. Die übrigen Kanäle bleiben frei.

Auf dem Pegelwandler heißen die Versorgungsanschlüsse HV (5-V-Seite) und LV (3,3-V-Seite). HV1 und LV1 sind die beiden Seiten desselben Kanals. Beim Adafruit 757 steht auf der Platine B1 statt HV1 und A1 statt LV1. Das Modul hat auf jeder Seite einen GND-Anschluss, beide sind auf dem Modul verbunden.

| Von | An den Pegelwandler |
|---|---|
| Heizung rot (+5 V, vorher messen) | HV |
| Heizung blau (Daten) | HV1 |
| Heizung schwarz (Masse) | GND |
| Display JP1 Pin 1 (3,3 V) | LV |
| Display JP1 Pin 6 (Masse) | GND |
| Display JP1 Pin 8 (GPIO33, Empfang) | LV1 |
| Display JP1 Pin 19 (GPIO32, Senden) | ebenfalls LV1 |

```text
Heizung                   Pegelwandler                Display JP1

rot    (+5 V) ----------- HV
blau   (Daten) ---------- HV1 ======= LV1 ----+------ Pin 8  (GPIO33)
                                              +------ Pin 19 (GPIO32)
                          LV  ----------------------- Pin 1  (3,3 V)
schwarz (Masse) --------- GND ----------------------- Pin 6  (Masse)

eigene 5-V-Versorgung ------------------------------- USB-C des Displays
```

Empfangs- und Sendepin liegen beide an LV1. Das ist richtig so: Der Bus hat nur eine Datenleitung für beide Richtungen. Der Sendepin arbeitet in der Firmware als Open-Drain und zieht die Leitung nur nach Masse.

Die rote Ader versorgt nur die 5-V-Seite des Pegelwandlers. Sie wird nicht mit der 5-V-Versorgung des Displays verbunden. Die Massen von Heizung, Pegelwandler und Display müssen dagegen verbunden sein.

Für die Heizungsseite schneidest du das Verlängerungskabel auf. Du brauchst das Ende, das in den Kabelbaum der Heizung passt, also dort, wo sonst das Original-Bedienteil angesteckt wird. Die Adernfarben der Verlängerung können von rot, schwarz, blau abweichen. Ordne die Adern deshalb mit der Durchgangsprüfung in Abschnitt 10.5 zu, nicht nach der Farbe der Verlängerung und nicht nach der gemessenen Spannung. Halte die Leitungen für den ersten Versuch kurz.

### 10.3 Echtzeituhr und Temperatursensor (optional)

Beide Module hängen am I²C-Bus und werden parallel an JP1 angeschlossen.

| JP1 Pin | Signal | DS3231 | SHT4x / SHT3x |
|---|---|---|---|
| 3 | 3,3 V | VCC | VIN bzw. VCC |
| 5 | Masse | GND | GND |
| 23 | SDA | SDA | SDA |
| 25 | SCL | SCL | SCL |

Für das zweite Modul gibt es an JP1 keinen eigenen Pin. Das Uhrenmodul ZS-042 hat auf der gegenüberliegenden Seite eine zweite Anschlussreihe (SCL, SDA, VCC, GND), an die du den Sensor anschließen kannst. Sonst die vier Leitungen mit einem kurzen Stück Draht verzweigen und die Lötstellen isolieren.

- Die Echtzeituhr an 3,3 V betreiben, nicht an 5 V. Dann ist eine normale CR2032 sicher. Das Modul ZS-042 hat eine Ladeschaltung für die Knopfzelle, die erst an 5 V wirksam wird.
- Den Temperatursensor möglichst weit weg vom Display platzieren, zum Beispiel an einem 20 bis 30 cm langen Kabel. Das Board erwärmt sich im Betrieb und verfälscht sonst die Messung.
- **CN3** führt dieselben Signale (Pin 1 Masse, Pin 2 3,3 V, Pin 3 SCL, Pin 4 SDA). Dieser Weg ist nicht erprobt. Qwiic- und STEMMA-QT-Kabel passen mechanisch, haben aber SDA und SCL in anderer Reihenfolge und funktionieren dort nicht.

### 10.4 Versorgung des Displays

Das Display bekommt eigene 5 V über USB-C, mit mindestens 2 A.

- Nicht über die rote Ader versorgen. Sie liefert nur wenig Strom für ein einfaches Bedienteil.
- Nicht an den 5-V-Pins von JP1 (Pin 2 und 4) einspeisen.
- Ein PC-USB-Anschluss reicht zum Flashen und Einrichten. Im Dauerbetrieb führte er zu Abschaltungen wegen Unterspannung.

### 10.5 Adern zuordnen und messen

**Versorgung und Datenleitung zeigen gegen Masse beide etwa 5 V. Mit dem Spannungsmesser lassen sie sich nicht unterscheiden.** Sind sie vertauscht, zieht der Sendepin über den Pegelwandler die 5-V-Versorgung der Heizung nach Masse. Das kann Heizung, Pegelwandler und Display beschädigen. Deshalb zuerst die Adern zuordnen, dann messen.

**Schritt 1: Adern zuordnen, alles stromlos.**

1. Heizung stromlos machen, Original-Bedienteil abziehen. Am Stecker des Heizungskabelbaums nachsehen, in welcher Kammer die rote, die schwarze und die blaue Ader sitzt, und das aufzeichnen.
2. Das aufgeschnittene Verlängerungskabel danebenhalten, noch nicht einstecken. Welcher seiner drei Kontakte trifft beim Zusammenstecken auf welche Kammer? Von vorn gesehen liegen sie spiegelbildlich.
3. Mit dem Durchgangsprüfer von jedem dieser Kontakte zum offenen Adernende messen und das Ende beschriften: Rot (+5 V), Schwarz (Masse), Blau (Daten). Es darf jeweils nur ein Adernende Durchgang haben.

Hat der Kabelbaum der Heizung andere Farben als Rot, Schwarz und Blau, ist die Zuordnung auf diesem Weg nicht möglich. Dann nicht raten und nicht anschließen.

**Schritt 2: Spannungen kontrollieren.** Heizung mit Strom, Original-Bedienteil abgezogen, die Steuerung noch **nicht** angeschlossen. Die Adernenden dürfen sich nicht berühren. Das aufgeschnittene Verlängerungskabel in den Kabelbaum der Heizung stecken und an den offenen Adernenden messen:

1. **Masse (Schwarz):** Die beiden anderen Adern zeigen dagegen eine positive Spannung.
2. **Versorgung (Rot) gegen Masse:** 4,5 bis 5,5 V. Liegt der Wert außerhalb, nicht weitermachen. Zeigt eine Ader die Bordspannung (12 oder 24 V), passt die Heizung nicht.
3. **Daten (Blau) gegen Masse:** ebenfalls etwa 5 V. Das ist der Ruhepegel, der Pull-up sitzt im Steuergerät.

Diese Messung bestätigt Masse und Spannungshöhe, aber nicht, welche Ader Rot und welche Blau ist. Dafür zählt nur Schritt 1. Passt etwas nicht zusammen, nicht weitermachen. Danach die Heizung wieder stromlos machen und erst dann verdrahten.

## 11. Anschluss an die Heizung und erster Start

### 11.1 Anstecken

1. Heizung regulär ausschalten und den Nachlauf abwarten.
2. Heizung und Display stromlos machen.
3. Original-Bedienteil abziehen und aufbewahren.
4. Den eigenen Kabelstrang an die Heizung stecken.
5. Heizung einschalten (Versorgung), dann das Display.

### 11.2 Beobachten, nicht bedienen

Nach wenigen Sekunden muss **Bus OK** erscheinen: am Display in der Fußzeile der Betriebsseite, in der Weboberfläche oben rechts.

![Display im Stillstand mit Bus OK](images/nachbau/display-betrieb-bereit.png)

Prüfe, ob die Werte plausibel sind:

- Spannung ungefähr wie deine Bordspannung
- Zustand **Aus/Standby**
- Wärmetauscher-Temperatur ungefähr Umgebungstemperatur
- kein Fehlercode
- im Reiter **Geschützt** stehen noch die Werte aus deinen Notizen

Erscheint **Bus still** oder in der Weboberfläche **keine Antwort**, siehe Abschnitt 12.

### 11.3 Erster Start

Im Freien, unter Aufsicht, mit freiem Abgas:

1. Ist die Kraftstoffleitung leer (neue Heizung, leergefahrener Tank): Priming unter **Einstellungen**, Reiter **Wartung**, Taste gedrückt halten. Die Pumpe tickt hörbar. Eine Taste hält höchstens 30 Sekunden, eine leere Leitung braucht oft mehrere Durchgänge. Aufhören, sobald der Diesel ohne Luftblasen an der Heizung ankommt.
2. **Start** drücken. Die Heizung durchläuft Vorglühen und Zündung und meldet nach einigen Minuten **Läuft**. Ohne Raumtemperatur läuft sie mit der Ersatzfrequenz aus Abschnitt 8.5.
3. Einige Minuten beobachten: steigende Wärmetauscher-Temperatur, kein dichter Rauch. Eine neue Heizung qualmt beim ersten Betrieb eine Weile.
4. **Stopp** drücken und den Nachlauf bis **Aus/Standby** abwarten. Er dauert je nach Heizung einige Minuten. Die Versorgung der Heizung dabei nicht abschalten.

Ein Fehlstart beim ersten Mal ist bei leerer Leitung normal. Die Heizung versucht es selbst erneut. Bleibt ein Fehlercode stehen, siehe Abschnitt 12.

## 12. Fehlersuche

### 12.1 Bus still

![Display bei stillem Bus](images/nachbau/display-betrieb-bus-still.png)

Antwortet die Heizung nicht, prüfe der Reihe nach:

1. Heizung hat Strom, Stecker sitzt.
2. Masse: schwarze Ader, GND am Pegelwandler und JP1 Pin 6 verbunden.
3. Spannungen am Pegelwandler gegen Masse: etwa 5 V an HV, 3,3 V an LV. In Ruhe außerdem etwa 5 V an HV1 und 3,3 V an LV1. Sind HV und LV vertauscht, fällt das hier auf.
4. Blaue Ader an HV1, JP1 Pin 8 und Pin 19 beide an LV1.
5. Original-Bedienteil abgezogen.
6. Stimmt das alles und bleibt der Bus still, spricht deine Heizung vermutlich ein anderes Protokoll (Abschnitt 1).

**Bus still bei brennender Heizung:** Die Steuerung sendet Stopp weiter, ob er ankommt, ist aber nicht sicher. Die Heizung nicht vom Strom trennen. Stattdessen den Stecker der Steuerung an der Heizung abziehen, das Original-Bedienteil anstecken und dort ausschalten. Den Nachlauf abwarten.

### 12.2 Fehlercodes der Heizung

Die Steuerung zeigt die Codes wie das Original-Bedienteil.

| Code | Bedeutung | Typische Ursache |
|---|---|---|
| E-01 | Unterspannung | Batterie schwach, Zuleitung zu dünn, schlechter Kontakt |
| E-02 | Überspannung | Ladegerät, falsche Betriebsspannung eingestellt |
| E-03 | Glühkerze | Glühkerze defekt oder nicht angeschlossen |
| E-04 | Kraftstoffpumpe | Pumpe oder deren Leitung |
| E-05 | Überhitzung | Luftansaugung oder Ausblasöffnung verdeckt |
| E-06 | Gebläsemotor | Gebläse blockiert, Drehzahlsensor (SN-1/SN-2) falsch |
| E-07 | Keine Verbindung zum Bedienteil | Datenleitung unterbrochen oder Steuerung neu gestartet |
| E-08 | Flamme erloschen | kein Kraftstoff, Luft in der Leitung, Tank leer |
| E-09 | Temperaturfühler | Fühler in der Heizung defekt |

E-07 kann nach einem Neustart der Steuerung oder einer kurzen Unterbrechung der Leitung angezeigt werden, obwohl jetzt alles läuft. Meldet die Steuerung **Bus OK**, ist nichts zu tun.

Nach zwei erfolglosen Startversuchen hintereinander nicht weiter probieren. Bei Zündproblemen sammelt sich Diesel in der Brennkammer. Erst die Ursache suchen.

### 12.3 Start geht nicht

Ein Start wird nur angenommen, wenn alle Bedingungen erfüllt sind:

- **Bus OK** und die Heizung steht (Aus/Standby)
- Tankinhalt bekannt und über 5 %
- kein Priming und kein Update aktiv, kein Nachlauf mehr
- bei eingeschalteter lokaler Automatik nehmen Taste, Webseite und MQTT keinen Start an, dann startet die Automatik selbst nach Temperatur

Die Weboberfläche zeigt den Grund meist direkt an.

### 12.4 Diagnose

Unter **Einstellungen**, Reiter **Mitschnitt**, lassen sich die letzten Meldungen und der Datenverkehr mit der Heizung ansehen und als ZIP herunterladen. Der Mitschnitt geht bei einem Neustart verloren; nur die letzten Meldungen davor bleiben erhalten und liegen im ZIP, außer nach einem Stromausfall.

## 13. Updates und Rückbau

**Update über WLAN:** Heizung ausschalten und den Nachlauf abwarten. Dann **Einstellungen**, Reiter **Wartung**, **Firmware aktualisieren**, die Datei `firmware/build/dieselheizung-fw.bin` aus deinem neuen Build auswählen und die PIN eingeben. Die Steuerung nimmt ein Update nur im Stillstand an. Alle Einstellungen bleiben erhalten. Startet die neue Fassung nicht vollständig, fällt das Gerät auf die vorige zurück.

**Update per USB:** `idf.py -p PORT flash` mit abgezogenem Heizungsanschluss. Die Einstellungen bleiben dabei erhalten, solange du den Speicher nicht löschst (`erase-flash`).

**Zurück zum Original-Bedienteil:** Heizung über die Steuerung stoppen, Nachlauf abwarten, Heizung stromlos machen, Kabelstrang der Steuerung abziehen, Original-Bedienteil anstecken. Hast du in der Steuerung Heizungswerte geändert, hat die Heizung sie gespeichert. Das Original-Bedienteil mit LCD sendet laut Protokollbeschreibung aber wieder seine eigenen Werte, und die Heizung übernimmt sie. Prüfe sie dort im geschützten Menü.
