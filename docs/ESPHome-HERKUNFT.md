# ESPHome-Herkunft: konkreter Abgleich

Prüfung vom 1. November 2026. Der eigene Code steht unter der [PolyForm Noncommercial License 1.0.0](../LICENSE.md), die Firmware wird nicht verkauft. Der Abgleich bleibt als Herkunftsnachweis im Projekt.

## Ergebnis

**Ja:** Die Panel-Initialisierung und Timings wurden aus ESPHome übernommen. **Die konkrete Quelldatei ist jedoch MIT-lizenzierter Python-Code, nicht der GPLv3-C/C++-Laufzeitcode von ESPHome.** Der vorherige pauschale GPL-Hinweis im eigenen Treiber war dafür zu ungenau.

Für genau diese Übernahme erlaubt die gefundene MIT-Lizenz Nutzung und Weitergabe auch ohne Offenlegung des eigenen Quellcodes, sofern deren Copyright- und Lizenzhinweis erhalten bleibt. Das ist keine pauschale Lizenzfreigabe aller anderen Firmwarebestandteile und keine Aussage zur Lizenz unseres eigenen Codes.

## Quellen und Zeitstände

| Beleg | Fundstelle |
|---|---|
| Ursprünglicher Board-Support | [ESPHome PR #12068](https://github.com/esphome/esphome/pull/12068), Autor `23900`, übernommen am 24.11.2025 |
| Anfangsstand des Board-Supports | Commit `b4b98505baed1fea37c1e2e5da11c2c8ea7d2e26` |
| Referenz vor unserem ersten Display-Commit | [guition.py, Commit 9f62cf9 vom 11.07.2026](https://github.com/esphome/esphome/blob/9f62cf924338addcb1f677e58c41720d135216b2/esphome/components/mipi_dsi/models/guition.py) |
| Lizenz zur damaligen Referenz | [LICENSE im selben Commit](https://github.com/esphome/esphome/blob/9f62cf924338addcb1f677e58c41720d135216b2/LICENSE) |
| Lizenz schon beim Hinzufügen des Boards | [LICENSE im Board-Anfangscommit](https://github.com/esphome/esphome/blob/b4b98505baed1fea37c1e2e5da11c2c8ea7d2e26/LICENSE) |
| Eigener erster Display-Treiber | Lokaler Entwicklungscommit `693db6c` vom 24.07.2026; die Entwicklungshistorie liegt nicht in diesem Repository |

Beide überprüften ESPHome-Lizenzstände unterscheiden ausdrücklich zwischen GPLv3 für C/C++-Laufzeitdateien und MIT für Python sowie die übrigen Projektteile. Die übernommene Definition liegt in `esphome/components/mipi_dsi/models/guition.py`.

## Was genau übereinstimmt

Der Block `DsiDriverChip("JC4880P443", ...)` wurde als Python-AST gelesen, ohne den fremden Code auszuführen. Verglichen wurde er mit `s_init_cmds` in `firmware/components/display/display.c`.

- **37 Kommandos** mit **176 Parameterbytes** sind byteweise und in der Reihenfolge identisch.
- Auflösung 480 × 800, horizontal 42/12/42 und vertikal 8/2/166 stimmen überein.
- Pixeltakt 34 MHz, Datenrate 500 Mbps, RGB-Reihenfolge und Reset-GPIO5 stimmen überein.
- Unsere Tabelle fügt vier Standardbefehle hinzu: MADCTL, COLMOD, SLPOUT und DISPON, mit eigenen Verzögerungsangaben.
- Der eigene Registerblock ist gegenüber dem ersten lokalen Display-Commit unverändert.

Maschinenlesbare Zusammenfassung: [Vergleichsdaten](research/esphome-register-comparison.json).

Die Herkunft ist bereits im ersten eigenen Treiberkommentar angegeben. Ein Bytevergleich allein würde die zeitliche Herkunft nicht beweisen; gemeinsam mit Commitdatum und ursprünglichem Quellenhinweis belegt er die hier dokumentierte Übernahme.

## Was im geprüften P4-Build enthalten ist

Der aktuelle lokale Build nennt **123 Komponenten**. Keine davon heißt ESPHome. In **1.835 Compile-Command-Einträgen** gibt es keinen ESPHome-Quellpfad. Die P4-Abhängigkeiten werden über ESP-IDF-Manifeste geladen; kein ESPHome-Framework wird eingebunden.

Der eigentliche C-Treiber nutzt ESP-IDF-Funktionen für DSI, GPIO, PWM und Touch. Übernommen wurden die hier verglichenen Daten. In diesem Abgleich wurde kein aus ESPHome übernommener C/C++-Laufzeitblock gefunden. Die älteren ESPHome-YAML-Prüfwerkzeuge im Repository sind separate Werkzeuge und kein Bestandteil des P4-Firmware-Builds.

## Konsequenz für die Weitergabe der Firmware

- Die konkrete MIT-Übernahme verlangt keine Freigabe unseres eigenen Quellcodes.
- Den vollständigen [ESPHome-MIT-Hinweis](licenses/ESPHome-MIT.txt) beibehalten und bei späterer Firmwareweitergabe mitliefern, etwa in den zugehörigen Drittanbieterhinweisen. Ein bloßer Quellenlink ersetzt den Lizenztext nicht.
- Der Wechsel der Daten von einer Python-Definition in eine eigene C-Tabelle ändert nicht nachträglich die Lizenz der Ausgangsdatei zu ESPHomes GPLv3-Laufzeitlizenz.
- Die übrigen Abhängigkeiten sind gesondert bewertet, siehe [Lizenzprüfung](FIRMWARE-LIZENZPRUEFUNG.md). Eine Freigabe für eine kommerzielle Nutzung wird hier nicht erteilt.

## English

The panel data were copied from ESPHome, but the exact upstream file is Python source covered by MIT. This was verified in the board's initial commit and in a commit preceding our implementation. All 37 vendor commands and 176 parameter bytes match; our C driver adds four standard commands. No ESPHome runtime component appears in the examined P4 build. This specific MIT-derived part does not require publishing our own source, provided the copyright/license notice is retained and accompanies distribution. Other dependencies are reviewed separately. The firmware is not for sale.
