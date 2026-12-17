# ESPHome-Werkzeuge: Sniffer und Heizungs-Emulator

Zwei Hilfsmittel aus der Zeit, in der das Protokoll untersucht wurde. Beide laufen mit [ESPHome](https://esphome.io) auf einem gewöhnlichen ESP32-Entwicklungsboard (`esp32dev`), nicht auf dem Display-Board. Für den Betrieb der Steuerung brauchst du sie nicht.

| Datei | Zweck |
|---|---|
| `sniffer-diagnose.yaml` | liest die Datenleitung nur mit und schreibt die Rohbytes ins Log |
| `heizung-emulator.yaml` | spielt am Tisch eine Heizung, um ein Bedienteil ohne Brenner zu prüfen |
| `secrets.yaml.example` | Vorlage für die WLAN-Zugangsdaten beider Dateien |

## Sniffer: spricht meine Heizung Blue-Wire?

Das Original-Bedienteil bleibt angeschlossen und in Betrieb. Der Sniffer hört nur mit, es wird nichts aufgetrennt.

**Aufbau.** Die Datenleitung (blau) führt etwa 5 V, der ESP32 verträgt 3,3 V. Deshalb über einen Spannungsteiler an GPIO33:

```text
blaue Leitung --- 680 Ω --- 10 kΩ ---+--- GPIO33
                                     |
                                   20 kΩ
                                     |
Masse der Heizung -------------------+--- GND des ESP32
```

Statt des Teilers geht auch ein fertiger Pegelwandler. Die gemeinsame Masse ist Pflicht. Den ESP32 über USB oder über einen Abwärtswandler von 12 V auf 5 V versorgen. Niemals die Bordspannung der Heizung direkt an den ESP32 legen.

**Aufspielen.**

```sh
cd esphome
cp secrets.yaml.example secrets.yaml      # eigene WLAN-Daten eintragen
esphome run sniffer-diagnose.yaml
```

Das zweite WLAN in der Vorlage ist optional. Wenn du es nicht brauchst, trag dort dieselben Werte wie beim ersten ein.

**Auswerten.** Im Log erscheint bei jedem Datenpaket eine Zeile `Burst … Bytes: …`.

- **Blue-Wire:** fortlaufend Pakete von 48 Bytes, etwa eines pro Sekunde. Die ersten 24 Bytes sind der Frame des Bedienteils und beginnen mit `76 16` oder `78 16`. Direkt danach folgen 24 Bytes Antwort der Heizung, beginnend mit `76 16`. Diese Heizung passt zum Projekt.
- **Nur Unsinn oder nichts:** In der YAML-Datei `baud_rate` auf 4800 stellen und `inverted: true` aktivieren. Beginnen die Frames dann mit `AA`, ist es das neuere Vevor-Protokoll. Das unterstützt dieses Projekt nicht.

**Heizungswerte aus dem Frame des Bedienteils.** Die Zählung beginnt bei Byte 0.

| Byte | Inhalt | Beispiel |
|---|---|---|
| 5 | Pumpe, untere Grenze in 0,1 Hz | `10` = 16 = 1,6 Hz |
| 6 | Pumpe, obere Grenze in 0,1 Hz | `37` = 55 = 5,5 Hz |
| 7, 8 | Gebläse, untere Grenze in U/min, höherwertiges Byte zuerst | `06 90` = 1680 |
| 9, 10 | Gebläse, obere Grenze in U/min | `11 94` = 4500 |
| 11 | Betriebsspannung in 0,1 V | `78` = 120 = 12 V |
| 12 | Drehzahlsensor | `01` = SN-1 |
| 16 | Glühkerzenstufe | `05` = PF-5 |

Die Werte stehen im Log hexadezimal. Sie müssen zu dem passen, was das geschützte Menü des Original-Bedienteils anzeigt (siehe [Nachbau-Anleitung, Abschnitt 4](../docs/NACHBAU.md#4-heizungswerte-am-original-bedienteil-ablesen)).

## Heizungs-Emulator

Der Emulator antwortet einem Bedienteil auf jeden Frame mit einem gültigen Antwort-Frame und spielt die Zustände Start, Vorglühen, Zünden, Läuft und Nachlauf durch. Damit lässt sich ein Bedienteil oder die eigene Steuerung am Tisch prüfen, ohne dass etwas brennt. Die Verdrahtung steht im Kopf von `heizung-emulator.yaml`. Das einfache Heizungsmodell liegt in `../emulator/regelung.h` und wird auch von den Tests verwendet.

Der Emulator gehört an den Tisch und nie zusammen mit einer echten Heizung an denselben Bus.

## Herkunft des Protokolls

Grundlage ist die Beschreibung von Ray Jones, *Hacking the Chinese Diesel Heater Communications Protocol*, Revision 9. Siehe [Herkunft und Drittbestandteile](../docs/THIRD_PARTY.md).

## English

Two ESPHome helper configurations for a plain ESP32 dev board. `sniffer-diagnose.yaml` passively logs the raw bytes on the heater's blue data wire (through a voltage divider to GPIO33, common ground required) while the original controller stays connected. A Blue-Wire heater shows packets of 48 bytes, about one per second: a 24-byte controller frame starting with `76 16` or `78 16`, followed by the heater's 24-byte reply starting with `76 16`. Bytes 5 to 12 and byte 16 of the controller frame carry the pump and fan limits, supply voltage, fan sensor setting and glow plug level. If you only get garbage at 25,000 baud, try 4,800 baud inverted; frames starting with `AA` are the newer Vevor protocol, which this project does not support. `heizung-emulator.yaml` simulates a heater on the bench.
