# Dieselheizung mit ESP32-P4

[English](README.en.md) · [Nachbau-Anleitung](docs/NACHBAU.md) · [Bedienung](docs/BEDIENUNG.md) · [Projektseite](https://bastelix-lab.com/project/dieselheizung)

Ein eigenes Bedienteil für eine chinesische Diesel-Luftheizung mit **Blue-Wire-Bus**: 4,3-Zoll-Touch-Display, Weboberfläche direkt vom Gerät, MQTT für Home Assistant und eine HTTP-Schnittstelle. Es ersetzt das Original-Bedienteil und läuft ohne Cloud.

| Original-Bedienteil (eigenes Foto) | Neue Touch-Oberfläche (am PC gerendert, Demodaten) |
|---|---|
| ![Original-Bedienteil mit beleuchteter Anzeige](docs/images/original-bedienteil-anzeige.jpg) | ![Betriebsseite der Touch-Oberfläche](docs/images/dieselheizung-p4-betrieb-demo-de.png) |

## Passt das zu meiner Heizung?

Nur, wenn deine Heizung das Blue-Wire-Protokoll spricht. Anhaltspunkte: drei Adern zwischen Bedienteil und Heizung (rot, schwarz, blau), ein Bedienteil mit LCD-Anzeige und geschütztem Menü über die PIN 1688, ein dreieckiger 3-poliger Stecker. Neuere Vevor-Heizungen und Geräte mit reiner App-Bedienung passen nicht. Wie du es vor dem Kauf prüfst, steht in der [Nachbau-Anleitung, Abschnitt 1](docs/NACHBAU.md#1-passt-deine-heizung).

Das ist **kein universelles Bedienteil für jede Dieselheizung**.

## Stand

Der erste Lauf an der echten Heizung war Ende Oktober 2026. Seit November läuft die Steuerung regelmäßig an einer einzelnen 12-V-Heizung, über mehrere Wochen auch unbeaufsichtigt mit lokaler Automatik und bei Frost. Getestet ist sie auf dem Board **Guition JC4880P443** mit ESP32-P4 Chip-Revision **v1.3**; Boards mit Revision v3.x, 24-V-Heizungen und andere Heizungen sind ungetestet.

Das hier ist ein laufender Entwicklungsstand aus einem Hobbyprojekt, keine abgenommene Version. Fertige Firmware-Dateien, fertige Geräte oder Bausätze gibt es nicht. Was sich zuletzt geändert hat, steht im [Änderungsverlauf](CHANGELOG.md).

## Sicherheit

Die Steuerung bedient eine Brennstoffheizung. Fehler in Verdrahtung oder Software können zu Brand, zu Abgasen im Innenraum oder zu Schäden an der Heizung führen. Dieses Bedienteil ist kein Sicherheitsbauteil. Nachbau und Betrieb erfolgen auf eigenes Risiko und ohne Gewähr. Ein CO-Melder im beheizten Raum ist Pflicht.

Die Weboberfläche hat keine Anmeldung: Wer im selben Netz ist, kann die Heizung starten und stoppen. Ändere vor dem Flashen das Hotspot-Kennwort und danach die PIN. Beide Werksvorgaben stehen öffentlich in diesem Repository. Die vollständigen Hinweise stehen in der [Nachbau-Anleitung, Abschnitt 2](docs/NACHBAU.md#2-sicherheit).

## Nachbau

Die [Nachbau-Anleitung](docs/NACHBAU.md) führt in dieser Reihenfolge durch:

1. Heizung prüfen und Heizungswerte am Original-Bedienteil ablesen
2. Teile besorgen (Display-Board, Pegelwandler, Verlängerungskabel, 5-V-Versorgung, CO-Melder)
3. ESP-IDF 5.5.5 einrichten und die Chip-Revision des Boards prüfen
4. Firmware bauen und per USB aufspielen
5. Am Tisch einrichten: WLAN, PIN, Heizungswerte, Tank
6. Verdrahten, anschließen, erster beaufsichtigter Start

Kurzfassung des Builds für alle, die ESP-IDF schon kennen:

```sh
. /pfad/zu/esp-idf/export.sh
cp firmware/main/app_config.h.example firmware/main/app_config.h   # Hotspot-Kennwort ändern
cd firmware
export IDF_COMPONENT_CHECK_NEW_VERSION=0
idf.py build
idf.py -p /dev/ttyACM0 flash monitor                               # Heizung dabei nicht angeschlossen
```

## Funktionen

- Touch-Oberfläche mit Seiten für Betrieb, Heizautomatik, Zeitschaltuhr, Einstellungen, Service und Übersicht, auf Deutsch und Englisch.
- Weboberfläche direkt vom Gerät, auch am Smartphone bedienbar.
- Thermostat, sanfte Regelung oder fest gewählte Pumpenfrequenz. Die sanfte Regelung arbeitet über einen Bereich von 4 °C und ändert die Anforderung höchstens um 0,1 Hz je 10 Sekunden.
- [Lokale Heizautomatik](docs/AUTOMATIK.md) mit Ein- und Ausschaltgrenze, Mindestlaufzeit und Mindestpause, ohne Home Assistant.
- Vier Wochenpläne mit batteriegepufferter Uhr (DS3231), alternativ Zeit aus dem Netzwerk oder vom Browser.
- Bei Ausfall aller Raumfühler läuft eine laufende Heizung mit einer eingestellten Ersatzfrequenz weiter, ohne Temperaturregelung.
- [MQTT mit Home Assistant Discovery](docs/HOME_ASSISTANT.md), [HTTP-API und WebSocket](docs/API.md).
- Verbrauchsschätzung je Heizungszyklus und geführter Tankvorrat, manuell oder mit Waage. Unter 5 % Tankinhalt sind neue Starts gesperrt.
- Sensor im Gerät (SHT3x oder SHT4x) für Temperatur und Luftfeuchte.
- Diagnose mit Protokoll und Busmitschnitt als ZIP, Firmware-Update über WLAN im Heizungsstillstand mit Rückfall auf die vorige Fassung.
- Optional: Funk-Raumfühler mit SHT40 und E-Paper, der per Bluetooth meldet, mit [nRF52840](raumfuehler-nrf52840/README.md) (nur Bluetooth) oder [ESP32-C3](raumfuehler/README.md).
- Optional: [Tankwaage](tankwaage/README.md) mit ESP8266 und HX711.

Weitere Ansichten: [Display- und Webansichten](docs/SCREENSHOTS.md) · [Fotos des Original-Bedienteils](docs/HARDWARE_PHOTOS.md)

## Hardware

| Bestandteil | Verwendeter Aufbau |
|---|---|
| Touch-Display | Guition JC4880P443, ESP32-P4 mit ESP32-C6, 4,3 Zoll, 800 × 480 quer |
| Heizungsbus | Blue-Wire, drei Adern, eine Datenleitung, UART mit 25.000 Baud |
| Pegelanpassung | ein Kanal eines bidirektionalen BSS138-Moduls, 3,3 V ↔ 5 V |
| Versorgung | eigene 5 V über USB-C, gemeinsame Masse mit der Heizung |
| Temperatur | Sensor im Gerät (SHT3x/SHT4x), Funk-Raumfühler oder MQTT |
| Uhr | DS3231 am I²C-Bus |

Das Guition-Board verwendet andere Pins als ähnlich aussehende Waveshare-Boards. Die 12-/24-V-Versorgung der Heizung gehört nicht an den Busadapter. Verdrahtung mit Foto und Pinbelegung: [Nachbau-Anleitung, Abschnitt 10](docs/NACHBAU.md#10-verdrahten).

## Aufbau des Repositorys

```text
firmware/         ESP-IDF-Firmware für das Bedienteil (ESP32-P4)
c6-wlan/          Firmware-Update für den WLAN-Chip des Boards (ESP32-C6)
raumfuehler/      optionaler Funk-Raumfühler (ESP32-C3)
raumfuehler-nrf52840/  Funk-Raumfühler nur mit Bluetooth (nRF52840)
tankwaage/        optionale Tankwaage (ESP8266, HX711)
esphome/          Sniffer und Heizungs-Emulator zum Prüfen des Protokolls
emulator/         einfaches Heizungsmodell für Emulator und Tests
tests/            Tests, die am PC laufen
tools/            Prüfskript für die Lizenz-Bestandsaufnahme
docs/             Nachbau, Bedienung, Schnittstellen, Bilder, Lizenzhinweise
boot-animation/   optionale Startanimation
home-assistant/   Beispiel für Home Assistant
hardware/         Quellen zu Board und Pinbelegung
```

Bezeichner und Kommentare im Code sowie Feldnamen der Schnittstelle sind überwiegend deutsch.

## Tests

```sh
npm ci --prefix tests
sh tests/run.sh
```

Die Tests laufen am PC und prüfen unter anderem Busframes, Verriegelungen, Zeitpläne, Regelung, Verbrauch, die Weboberfläche und die Sprachumschaltung. Voraussetzungen und Einzelheiten stehen in [docs/BUILD.md](docs/BUILD.md).

## Fragen und Mitmachen

Fehler und Fragen bitte als Issue in diesem Repository. Individuelle Anpassungen mache ich über Fiverr: https://de.fiverr.com/bastelixiot

Die Begleit-App, die dieselbe Schnittstelle nutzt, ist nicht veröffentlicht.

## Lizenz

Private, nicht-kommerzielle Nutzung, Änderung und Weitergabe sind erlaubt ([PolyForm Noncommercial 1.0.0](LICENSE.md)), kommerzielle Nutzung nicht. Das ist keine Open-Source-Lizenz im Sinne der OSI. Fremde Bestandteile und Schriften behalten ihre Lizenzen: [Lizenzstatus](LICENSE-STATUS.md) · [Herkunft und Drittbestandteile](docs/THIRD_PARTY.md).
