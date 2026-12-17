# Optionaler Raumfühler

Ein kleiner, akkubetriebener Funkfühler für den Raum, den die Heizung wärmen soll. Er misst Temperatur und Luftfeuchte, meldet sie an das P4-Bedienteil und zeigt Messwert, Sollwert und Heizungszustand auf einem E-Paper an. Das Bedienteil regelt dann nach diesem Wert statt nach seinem eingebauten Sensor.

Der Fühler ist optional. Ohne ihn regelt die Heizung nach dem Sensor im Bedienteil oder nach einem Wert aus MQTT.

Die Firmware ist ein eigenständiges ESP-IDF-Projekt für den ESP32-C3. Das Abbild des P4 gehört nicht auf den C3.

## Hardware und Anschluss

- ESP32-C3 SuperMini (4 MB Flash)
- SHT40 (I²C)
- Waveshare 2,13-Zoll-E-Paper HAT V4 (SSD1680), angeschlossen über den 8-poligen Stecker mit den beschrifteten Adern. Die Raspberry-Pi-Leiste bleibt unbenutzt. Der Lötjumper BS bleibt auf 0 (4-Draht-SPI).
- Versorgung mit 3,3 V, zum Beispiel aus einer LiFePO4-Zelle (18650) direkt an 3V3

| Funktion | GPIO |
|---|---|
| SHT40 SDA / SCL | 6 / 7 |
| E-Paper DIN / CLK | 10 / 4 |
| E-Paper CS / DC | 5 / 1 |
| E-Paper RST / BUSY | 0 / 20 |
| Versorgung | 3,3 V und GND |

Die vollständige Belegung mit Begründung steht in `firmware/main/pins.h`. GPIO2, GPIO8 und GPIO9 bleiben frei, weil sie beim Start mitreden (Strapping). Die Konsole läuft über den nativen USB-Serial-JTAG-Anschluss des C3.

Für lange Laufzeit am Akku die rote Strom-LED des SuperMini auslöten. Die Akkuspannung wird nicht gemessen. GPIO3 ist dafür nur vorgesehen.

## Verhalten

**Verbindung zur Heizung.** Der Fühler braucht keine Eingabe. Er meldet sich am Hotspot des Bedienteils an, den dieses dauerhaft betreibt (im Heim-WLAN-Betrieb mit versteckter SSID). Die Werksvorgaben des Hotspots (SSID „Dieselheizung“, Kennwort „heizung12“) stehen in `firmware/components/wlan/include/wlan.h`. Hast du sie am Bedienteil geändert, müssen sie dort vor dem Bauen angepasst werden. Dein Heimnetz und einen MQTT-Broker kennt der Fühler nicht. Das Bedienteil reicht seine Werte an Home Assistant weiter.

**Messen und Melden am Akku.** Zwischen den Messungen liegt der C3 im Tiefschlaf.

- Jede Minute wacht er kurz auf, misst und sendet die Messung als verschlüsseltes BTHome-v2-Paket per BLE: 300 ms lang alle 20 ms ein Advertising. Gesendet wird direkt über den Bluetooth-Controller des C3 (`firmware/components/ble_melder`), ohne Host-Stack.
- Per WLAN meldet er sich nach jedem Einschalten und danach nur noch selten. Dabei übergibt er seine BLE-Adresse und den Schlüssel an das Bedienteil (`/api/raumtemp`) und holt Sollwert, Heizungszustand und seinen Namen für die Anzeige (`/api/state`).
- Antwortet das Bedienteil mit `"ble_empfang": true` (es hat in den letzten 150 s ein gültiges Paket von diesem Fühler empfangen), regelt es ab dann nach den BLE-Paketen. Der Fühler geht nur noch alle 15 min ins WLAN. Das Bedienteil kann einen anderen Abstand zwischen 240 s und 3600 s vorgeben. Die Fußzeile der Anzeige zeigt „Heizung verbunden per Bluetooth“.
- Ändert sich die Messung zwischen zwei WLAN-Kontakten um mindestens 0,2 °C, wird nur die Anzeige neu gezeichnet, ohne WLAN.

**Rückfall auf WLAN.** Meldet das Bedienteil `"ble_empfang": false`, kennt seine Firmware den BLE-Empfang nicht, oder scheitert das Senden per BLE dreimal hintereinander, meldet der Fühler wieder per WLAN: bei mindestens 0,2 °C Änderung, spätestens nach 240 s. Das Bedienteil verwirft Fühlerwerte nach 600 s, eine einzelne ausgefallene Meldung bleibt also folgenlos. Der Wechsel geschieht in beide Richtungen ohne Eingriff. Die Fußzeile zeigt dann „Heizung verbunden“.

**Wenn die Heizung nicht erreichbar ist.**

- Scheitert ein WLAN-Versuch, startet innerhalb derselben Frist sofort der nächste. Der versteckte Hotspot antwortet nur auf gezielte Anfragen, und eine davon kann verloren gehen.
- Im BLE-Betrieb behält die Anzeige nach einem einzelnen WLAN-Aussetzer Sollwert und Zustand vom letzten Kontakt. Ab dem zweiten Aussetzer in Folge zeigt sie „keine Verbindung“.
- Nach fünf erfolglosen WLAN-Anläufen in Folge wird gespart. Im BLE-Betrieb versucht der Fühler WLAN nur noch stündlich, die BLE-Pakete gehen weiter jede Minute raus. Im WLAN-Betrieb schläft er jeweils 600 s.

**Weitere Einzelheiten.**

- BLE-Schlüssel: 16 Zufallsbytes, beim ersten Senden im NVS angelegt. Der Paketzähler liegt im RTC-Speicher, im NVS nur eine Reserve in 1000er-Schritten.
- Das Funkformat ist dieselbe Komponente wie im Bedienteil (`../firmware/components/bthome`). Das Bedienteil zählt unter `GET /api/ble` mit, wie viele BLE-Pakete ankommen.
- Die Entscheidung, wann wie gefunkt wird, liegt in `firmware/components/meldetakt` (reines C). Der Host-Test dazu ist `../tests/test_meldetakt.c`.
- Stromsparen beim vollen Aufwachen: Schnellanmeldung über den im RTC-Speicher gemerkten Kanal samt BSSID, WLAN aus vor dem Bildaufbau, Panelstart nur bei geändertem Bild.
- Nach jedem Kaltstart läuft einmal ein Reinigungslauf des E-Papers (schwarz, weiß) gegen Bildreste nach langem Stillstand.
- Am USB-Kabel läuft der Fühler gesprächiger und mit längeren Fristen. Findet er dort kein Netz, bietet er die Eingabe über die serielle Konsole an.

## Bauen und Flashen

ESP-IDF 5.5.5 verwenden und den Port anpassen.

```sh
. /pfad/zu/esp-idf/export.sh
cd raumfuehler/firmware
idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

Ergebnis: `firmware/build/diesel-thermostat-fw.bin`.

Für ein späteres Update reicht die App allein. Name, Schlüssel und übrige Einstellungen im NVS bleiben dabei erhalten:

```sh
idf.py -p /dev/ttyACM0 app-flash
```

Hinweise zum USB-Anschluss:

- Im Tiefschlaf verschwindet der USB-Anschluss. Den Port beim nächsten Aufwachen abpassen oder BOOT halten und RESET drücken.
- Rufst du esptool direkt auf, braucht jeder Aufruf `--before default_reset`. Ohne Reset antwortet der Chip nach einem vorherigen Aufruf nicht mehr.
- Hängt ein Akku direkt an 3V3, ihn vor dem USB-Anschluss abklemmen. Sonst lädt ihn der Spannungsregler des Boards.

## Einrichtung

1. Bedienteil einschalten. Sein Hotspot muss laufen (Werksvorgabe).
2. Fühler mit Strom versorgen. Er meldet sich von selbst an. Die Fußzeile zeigt „Heizung verbunden“, sonst „Hotspot der Heizung nicht gefunden“.
3. In der Weboberfläche des Bedienteils unter **Einstellungen → Heizung → Fühler benennen und einmessen** erscheint der Fühler mit seinem Werksnamen und den letzten Stellen seiner MAC. Dort Raumnamen und bei Bedarf eine Korrektur eintragen. Den Namen bekommt der Fühler beim nächsten WLAN-Kontakt zurück.
4. Unter **Regelfühler** auswählen, nach welchem Fühler geregelt wird.
5. Nach dem nächsten WLAN-Kontakt wechselt die Fußzeile auf „Heizung verbunden per Bluetooth“, sofern das Bedienteil die BLE-Pakete empfängt.

Name, Auswahl des Regelfühlers und Temperaturkorrektur werden am Bedienteil verwaltet. Im Fühler keine zweite Korrektur einbauen.

Die Einrichtung des Bedienteils selbst beschreibt die [Nachbau-Anleitung](../docs/NACHBAU.md).

## Grenzen

- Die reale Akkulaufzeit ist noch nicht ermittelt.
- Die Akkuspannung wird nicht gemessen, es gibt also keine Warnung vor einem leeren Akku.
- Der Fühler hat kein OTA. Updates gehen per USB.
- Die WLAN-Meldung ist HTTP ohne TLS im Hotspot des Bedienteils.
- Die Reichweite von WLAN und BLE hängt vom Aufstellort ab.

## Herkunft und Lizenz

Die Bitmap-Schriften stammen aus DejaVu. Die Herkunftsangaben stehen unter [Drittbestandteile](../docs/THIRD_PARTY.md). `tools/` enthält den Schriftgenerator und eine Anzeigevorschau. Für den eigenen Code gilt die [PolyForm Noncommercial License 1.0.0](../LICENSE.md).

## English

Optional battery-powered room sensor for the heater. An ESP32-C3 SuperMini reads an SHT40 and shows temperature, humidity, target temperature and heater state on a Waveshare 2.13" e-paper HAT V4 (SSD1680). The P4 control unit can use this reading as its control temperature.

**Wiring (GPIO):** SHT40 SDA 6, SCL 7. E-paper DIN 10, CLK 4, CS 5, DC 1, RST 0, BUSY 20. Supply 3.3 V and GND, for example a LiFePO4 cell directly on 3V3. Disconnect such a cell before plugging in USB. See `firmware/main/pins.h`.

**Behaviour:** The sensor sleeps, wakes every minute, measures and sends an encrypted BTHome v2 advertisement over BLE. Wi-Fi is used after power-up and then only about every 15 minutes, to register the BLE address and key with the control unit and to fetch the target temperature, heater state and sensor name. If the control unit does not confirm BLE reception, or BLE sending fails three times in a row, the sensor falls back to reporting over Wi-Fi on a 0.2 °C change or after 240 s at the latest. No setup is needed on the sensor: it joins the control unit's own hotspot (factory defaults SSID `Dieselheizung`, password `heizung12`, defined in `firmware/components/wlan/include/wlan.h`).

**Build:** ESP-IDF 5.5.5, then `idf.py build` and `idf.py -p PORT flash monitor` in `raumfuehler/firmware`. Use `app-flash` for later updates to keep the stored name and key.

**Setup:** Power the sensor, then name it and select it as control sensor in the control unit's web interface under Settings → Heater. Name and temperature correction are managed on the control unit only.

**Limits:** Real battery life has not been determined yet. Battery voltage is not measured. No OTA, updates go over USB.
