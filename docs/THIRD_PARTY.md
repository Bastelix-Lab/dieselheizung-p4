# Herkunft und Drittbestandteile / Third-party materials

Der eigene Code steht unter der PolyForm Noncommercial License 1.0.0, die hier aufgeführten fremden Bestandteile behalten ihre Lizenzen. Siehe [Lizenzstatus](../LICENSE-STATUS.md).

## Lizenzprüfung des P4-Test7-Builds

Die [Lizenzprüfung für P4-Test7 einschließlich Bootloader](FIRMWARE-LIZENZPRUEFUNG.md) dokumentiert die tatsächlich verwendeten Versionen, zusätzliche Unterbibliotheken, Compiler-Laufzeiten und Grenzen der Prüfung. Für dieses Abbild wurde keine Pflicht gefunden, den eigenen Anwendungscode offenzulegen. Mbed TLS wird unter seiner Apache-2.0-Alternative betrachtet; bei GCC gilt die Runtime Library Exception 3.1.

Für die Weitergabe von Firmware-Abbildern liegt eine vollständige [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt) bereit. Diese muss zusammen mit der entsprechenden Firmware beim Empfänger ankommen. Neue Release-Builds und zusätzliche C6-/C3-Abbilder brauchen eine erneute beziehungsweise eigene Prüfung.

## Schriften

P4-Bitmaps `firmware/main/fonts/font_de_*.c` entstehen mit `lv_font_conv` aus Montserrat und Font Awesome. Die Generatorangaben stehen in den Dateien.

- **Montserrat:** Copyright 2011 The Montserrat Project Authors, SIL OFL 1.1. [Volltext](licenses/Montserrat-OFL-1.1.txt) · [Quelle](https://github.com/JulietaUla/Montserrat).
- **Font Awesome Free:** Fonticons, Inc.; die verwendeten Schriftdateien unter SIL OFL 1.1. [Vollständige Hinweise](licenses/Font-Awesome-Free.txt) · [Quelle](https://fontawesome.com/license/free).
- **DejaVu Sans:** Grundlage der E-Paper-Bitmaps `schrift_*.h`; Generator unter `raumfuehler/tools/`. [Vollständige DejaVu-/Bitstream-/Arev-Hinweise](licenses/DejaVu.txt) · [Quelle](https://dejavu-fonts.github.io/).

Die vollständigen Lizenzdateien stammen aus der lokal verwendeten LVGL-Komponente.

## Nachgeladene Abhängigkeiten

[ESP-IDF](https://github.com/espressif/esp-idf), [LVGL](https://github.com/lvgl/lvgl), die Espressif-Komponenten aus den IDF-Manifesten und Testabhängigkeiten aus `tests/package-lock.json` behalten ihre eigenen Lizenzen. Ihre Quellen werden separat geladen. Die [Bestandsaufnahme von Test7](research/library-inventory-test7.json) erfasst den geprüften P4-Build; reine Entwicklungs- und Testwerkzeuge werden darin vom ausgelieferten Laufzeitcode unterschieden.

## Display und Protokoll

- Panelparameter und Registersequenz stammen aus der [ESPHome-Pythondefinition](https://github.com/esphome/esphome/blob/9f62cf924338addcb1f677e58c41720d135216b2/esphome/components/mipi_dsi/models/guition.py). Die damalige [ESPHome-Lizenz](https://github.com/esphome/esphome/blob/9f62cf924338addcb1f677e58c41720d135216b2/LICENSE) ordnet Python-Dateien **MIT** zu; GPLv3 betrifft dort den C/C++-Laufzeitcode. 37 Kommandos mit 176 Parameterbytes wurden identisch übernommen. Unser P4-Build enthält keine ESPHome-Laufzeitkomponente. Vollständiger [MIT-Hinweis](licenses/ESPHome-MIT.txt) und [dokumentierter Herkunftsabgleich](ESPHome-HERKUNFT.md). Der frühere pauschale GPL-Hinweis für diese Übernahme war zu ungenau.
- Protokollquelle: Ray Jones, *Hacking the Chinese Diesel Heater Communications Protocol*, Revision 9, 21. Dezember 2018. Der eigene Blue-Wire-Kern und Referenz-Frames nennen die Herkunft. Das Word-Dokument und seine Textextraktion werden nicht mit exportiert.
- Lokale Hersteller-PDFs und Schaltplanausschnitte werden nicht exportiert. [Herstellerquelle](../hardware/guition-jc4880p443/README.md).

## Projektmedien

Logo und Animation sind Bastelix-Lab-Projektmedien. Die drei Fotos des Originalbedienteils sind eigene Aufnahmen des Autors; es wird keine freie Fotolizenz erteilt. Die P4-Screenshots zeigen die originale Projektoberfläche im PC-Simulator mit Demodaten und sind keine Fotos des physischen P4. Eine zusätzliche freie Medienlizenz wird nicht behauptet.

## English

Bundled font notices remain in force. Fetched dependencies retain their licenses. The copied ESPHome panel definition is Python source covered by MIT, not ESPHome's GPLv3 C/C++ runtime; the pinned license and byte-for-byte comparison are documented above. Ray Jones is the protocol source. Original controller photographs were taken by the project owner; no free photo license is granted. The P4 test7 audit found no requirement to disclose the original application source for the recorded build, subject to its documented conditions. The complete third-party notices belong with every copy of the firmware. Separate C6/C3 images and the Flutter app are outside this P4 audit.
