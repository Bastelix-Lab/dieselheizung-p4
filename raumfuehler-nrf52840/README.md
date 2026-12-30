# Raumfühler mit nRF52840 (diymore Pro Micro)

Nachfolger des [ESP32-C3-Raumfühlers](../raumfuehler/README.md). SHT40 und Waveshare-E-Paper werden weiterverwendet. Der Fühler hat kein WLAN. Er spricht nur Bluetooth mit der Steuerung (P4), in beide Richtungen:

- **Fühler → Heizung:** jede Minute Temperatur, Feuchte und Akkuspannung, verschlüsselt als BTHome v2.
- **Heizung → Fühler:** Solltemperatur, Laufzustand, Fehlercode, Fühlername und ob nach diesem Fühler geregelt wird. Das steht auf dem E-Paper.

**Stand 30.12.2026:** Der Fühler ist seit dem 23.12. an der Heizung gekoppelt und regelt sie, versorgt aus einer LiFePO4-Zelle. In dieser Woche kamen rund 60 % der Minutenmeldungen an (Signal um −70 dBm). Fehlen Meldungen länger als zehn Minuten, regelt der Sensor im Bedienteil weiter. Das kam dreimal vor und dauerte jeweils höchstens vier Minuten. Offen sind die Ursache der Verluste, die Reichweite und die Akkulaufzeit.

## Koppeln

Voraussetzung ist P4-Firmware ab `2026.12.20-dev`.

1. Fühler mit Strom versorgen. Ungekoppelt zeigt er Temperatur und Feuchte, in der Heizungszeile **nicht gekoppelt** und unten **Heizung: Fühler koppeln**. Das Bild erneuert er jede Minute.
2. Am P4-Display unter **Einstellungen** oder auf der Webseite unter **Einstellungen → Heizung → Bluetooth-Fühler** auf **Fühler koppeln** tippen. Das P4 sucht bis zu eine Minute und nimmt den nächstgelegenen Fühler.
3. Fühler, Display und Webseite zeigen denselben sechsstelligen Code. Stimmt er überein, innerhalb von 28 Sekunden an einer der beiden Stellen **Code stimmt** wählen. Sonst **Code stimmt nicht**.
4. Der Fühler zeigt danach seine Messwerte und **Heizung verbunden per Bluetooth**.

Der neue Fühler wird Regelfühler, wenn bisher keiner eingestellt ist oder der eingestellte seit zehn Minuten schweigt. Sonst auf **Regelfühler** umstellen. Das P4 merkt sich bis zu vier Fühler.

**Entfernen:** Webseite, **Bluetooth-Fühler → Entfernen**. Der Fühler verschwindet sofort aus der Liste und regelt nicht mehr. Abgemeldet wird er bei seiner nächsten Meldung, also innerhalb etwa einer Minute, dann zeigt er wieder **Heizung: Fühler koppeln**. Dafür muss er in Reichweite sein. Das P4 versucht es eine halbe Stunde lang, auch über einen Neustart. Erreicht es ihn so lange nicht, löscht es ihn trotzdem. Er hält sich dann weiter für gekoppelt und muss mit `usb-entkoppeln.uf2` zurückgesetzt werden.

## Was der Fühler anzeigt

| Anzeige | Bedeutung |
|---|---|
| Heizung: Fühler koppeln | Noch an keine Heizung gekoppelt. Er misst und zeigt trotzdem, sendet aber nichts |
| Heizung verbunden per Bluetooth | Das P4 empfängt ihn und regelt nach ihm |
| meldet, regelt aber nicht | Ein anderer Fühler ist Regelfühler |
| Heizung meldet sich nicht | Seit 25 Minuten kein Zustand vom P4 |
| Akku schwach, bitte laden | Akkuspannung unter 3,0 V. Die Webseite zeigt es ebenfalls |
| Akkusymbol oben neben der Kennung | Nur am Akku. Drei Balken ab 3,3 V, zwei ab 3,2 V, einer ab 3,1 V. LiFePO4 bleibt lange bei 3,3 V: Das Symbol ist lange voll und leert sich erst gegen Ende |

Das Bild wechselt nur bei Änderungen: ab 0,2 °C Unterschied, bei neuem Zustand der Heizung, sonst spätestens nach zehn Minuten.

## Verdrahtung

Der Plan gilt für das verbreitete SuperMini-/nice!nano-v2-Layout. Vor dem Löten mit dem [Referenz-Pinout](https://nicekeyboards.com/docs/nice-nano/pinout-schematic/) und der [SuperMini-Pintabelle](https://github.com/somik123/Adafruit_nRF52_Arduino_ProMicro#pinout) abgleichen.

| Leitung | Bisher am C3 | Am nRF | Funktion |
|---|---|---|---|
| SHT40 VIN und HAT VCC | 3V3 | VCC (3,3 V) | wird zwischen den Messungen abgeschaltet |
| Beide GND | GND | GND | gemeinsame Masse |
| SHT40 SDA | GPIO6 | P0.17 | I²C-Daten |
| SHT40 SCL | GPIO7 | P0.20 | I²C-Takt, 100 kHz |
| HAT DIN | GPIO10 | P0.08 | SPI MOSI |
| HAT CLK | GPIO4 | P0.22 | SPI SCK |
| HAT CS | GPIO5 | P0.06 | Chipauswahl |
| HAT DC | GPIO1 | P0.11 | Daten/Kommando |
| HAT RST | GPIO0 | P1.04 | Panel-Reset |
| HAT BUSY | GPIO20 | P1.06 | Rückmeldung vom Panel |

Auf dem Board steht die Pinnummer dreistellig unter dem jeweiligen Pad. CS und DIN liegen oben links auf 006 und 008. Am ersten Board kam an den Pads 024 und 100 nichts an, obwohl der Chip die Pins schaltete. Deshalb bleiben diese beiden frei.

Auf dem HAT V4 schaltet RST auch die Versorgung von Panel und Pegelwandler. 3,3 V am VCC-Stecker allein heißen also noch nicht, dass das Panel Strom hat.

Der BS-Schalter des HAT bleibt auf 0 (Vierdraht-SPI). Hat das SHT40-Breakout keine Pull-ups, SDA und SCL über je 4,7 kΩ an VCC legen.

## Akku

Der Akku kommt an B+ und B−. RAW am Stiftsockel ist dieselbe Leitung. Nicht an VCC anschließen, das ist der Ausgang des 3,3-V-Reglers. Polung mit dem Multimeter prüfen, die Stecker sind nicht einheitlich. Zuerst ohne Akku über USB testen.

Der Lader auf diesen Boards (TP4054/LTH7R) lädt B+ auf 4,2 V, sobald USB steckt. Er liefert etwa 100 mA.

- **LiFePO4, zum Beispiel 18650 (so im Gartenhaus):** Die Zelle über einen Stecker anschließen. **Erst den Akku abziehen, dann USB anstecken.** Der Lader würde sie sonst über 3,65 V laden. Geladen wird extern. Ohne USB tut der Lader der Zelle nichts. Ein paar Minuten USB mit Zelle schaden bei 100 mA nicht, Stunden schon.
- **Li-Ion oder Li-Po mit 3,7 V:** Die Zelle darf am Board bleiben und wird über USB geladen. Sie sollte eine Schutzschaltung haben und mindestens 100 mAh fassen.

Die Warnung „Akku schwach“ kommt unter 3,0 V. Bei LiFePO4 ist die Zelle dann fast leer, bei Li-Ion ebenso. Die Spannung steht auch auf der Webseite der Heizung und in Home Assistant (Gerät „Raumfühler Dieselheizung“, Entitäten **Akku** und **Akku schwach**).

**Boards vor April 2024:** Manche Chargen haben einen 5,6-kΩ-Widerstand an der VCC-Abschaltung. Sie ziehen bei abgeschaltetem VCC rund 0,7 mA, das leert den Akku in Wochen statt Monaten. Auf solchen Boards `raumfuehler-vcc-dauernd.uf2` verwenden oder den Widerstand entfernen. Ob dein Board betroffen ist, zeigt die Strommessung: Zwischen zwei Meldungen sollte deutlich weniger als 0,1 mA fließen.

## Aufspielen

Das Board braucht den Adafruit-nRF52-UF2-Bootloader mit SoftDevice S140 v6 (App-Start 0x26000).

1. Per USB-Datenkabel anschließen und RST zweimal kurz mit GND verbinden. Es erscheint ein USB-Laufwerk.
2. Dort in `INFO_UF2.TXT` nachsehen: Board-ID mit nRF52840 und `SoftDevice: S140 6.x`. Bei 7.x nicht aufspielen.
3. Das passende Abbild auf das Laufwerk kopieren. Der Fühler startet von selbst.

| Abbild | Zweck |
|---|---|
| [raumfuehler.uf2](abbilder/raumfuehler.uf2) | Normalbetrieb |
| [raumfuehler-vcc-dauernd.uf2](abbilder/raumfuehler-vcc-dauernd.uf2) | Normalbetrieb für Boards mit 5,6-kΩ-Widerstand, VCC bleibt an |
| [usb-entkoppeln.uf2](abbilder/usb-entkoppeln.uf2) | löscht die Kopplung, danach wieder das Betriebsabbild aufspielen |

Ein Update mit dem Betriebsabbild erhält die Kopplung.

## Prüfen am Aufbau

1. Über USB ohne Akku: Temperatur und Feuchte erscheinen, unten **Heizung: Fühler koppeln**.
2. Koppeln, dazu einmal bewusst **Code stimmt nicht** wählen. Der Fühler zeigt danach wieder **Heizung: Fühler koppeln**.
3. Temperatur mit einem zweiten Thermometer vergleichen, Feuchte ebenso.
4. Solltemperatur ändern. Nach höchstens einer Minute steht sie am Fühler.
5. Fühler stromlos machen und wieder einschalten. Er meldet sich ohne neue Kopplung.
6. Am vorgesehenen Platz auf der Webseite den Empfang ansehen. Schlechter als etwa −90 dBm gehen Meldungen verloren.
7. Strom am Akku messen, Mittelwert über mehrere Minuten. Erst daraus ergibt sich die Laufzeit.

## Selbst bauen

Zephyr 4.3.0 als west-Workspace ([Anleitung](https://docs.zephyrproject.org/latest/develop/getting_started/index.html)). Das Projekt braucht den ganzen Quellbaum, weil Funkformat und Bildaufbau mit P4 und C3-Fühler gemeinsam sind.

```sh
app=/pfad/zum/projekt/raumfuehler-nrf52840/firmware
west build -b promicro_nrf52840/nrf52840/uf2 -d build-raum "$app"
west build -b promicro_nrf52840/nrf52840/uf2 -d build-vcc  "$app" -- -DCONFIG_RAUM_VCC_ABSCHALTEN=n
west build -b promicro_nrf52840/nrf52840/uf2 -d build-entkoppeln "$app" -- -DRAUM_USB_ENTKOPPELN=ON
west build -b promicro_nrf52840/nrf52840/uf2 -d build-diagnose "$app" -- \
  -DCONFIG_BOARD_SERIAL_BACKEND_CDC_ACM=y -DCONFIG_RAUM_DIAGNOSE=y -DCONFIG_LOG=y
```

Das Diagnoseabbild ist nur für den Tischtest gedacht. Es meldet Start, Messwerte und Displayfehler über die USB-Konsole. Ungekoppelt misst es einmal nach dem Start. USB bleibt eingeschaltet und kostet Strom.

Das Ergebnis liegt jeweils in `zephyr/zephyr.uf2`. Mit `-b nrf52_bsim` entsteht der Fühler als Linux-Programm für die Funksimulation BabbleSim, mit nachgebildetem Sensor und Display.

## Funkvereinbarung

Gemeinsame Quelle für beide Seiten: [fuehlerfunk.h](../firmware/components/fuehlerfunk/include/fuehlerfunk.h).

| Schritt | Ablauf |
|---|---|
| Entdecken | Ungekoppelt sendet der Fühler die Dienst-UUID `c1326200-167b-4ac7-b605-bdf94798e43a` |
| Koppeln | LE Secure Connections mit Zahlenvergleich und Bonding, kein Legacy Pairing |
| Schlüssel | Characteristic `c1326201-…`, 16 Byte BTHome-Schlüssel, nur über die bestätigte Verbindung lesbar |
| Abschluss | Das P4 schreibt den ersten Zustand. Kommt er nicht, verwirft der Fühler die Kopplung |
| Messwerte | BTHome v2 mit AES-CCM, jede Minute rund 0,5 s lang alle 20 ms |
| Rückweg | Dieselben Pakete sind verbindbar, aber nur für das gekoppelte P4. Es verbindet sich bei geändertem Zustand, sonst alle zehn Minuten, und schreibt `c1326202-…` |
