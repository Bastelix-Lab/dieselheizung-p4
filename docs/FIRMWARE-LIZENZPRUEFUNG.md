# Lizenzprüfung der P4-Firmware (Test7)

Stand: **1. November 2026** · Referenz: **2026.11.01-test7**.

**Nachtrag 16.12.2026:** Die Firmware wird nicht verkauft; der eigene Code steht unter der [PolyForm Noncommercial License 1.0.0](../LICENSE.md). Die Prüfung bleibt als Herkunftsnachweis für die fremden Bestandteile im Projekt. Ihre Ergebnisse zum geprüften Build sind unverändert.

## Ergebnis

Für das unten bezeichnete **P4-Anwendungsabbild einschließlich Bootloader** wurde bei dieser technischen Lizenzprüfung **keine Verpflichtung gefunden, den eigenen Anwendungscode offenzulegen**. Die geprüften Abhängigkeiten lassen sich unter ihren jeweiligen Bedingungen mit einer kommerziellen, geschlossenen Anwendung verbinden. Es musste dafür keine Bibliothek ausgetauscht und keine Gerätefunktion verändert werden.

Das ist eine auf diesen Build begrenzte Bewertung der vorgefundenen Lizenztexte und Herkunftsnachweise, keine anwaltliche Freigabe. Zum Zeitpunkt der Prüfung war für den eigenen Code noch keine Lizenz festgelegt; seit dem 16.12.2026 gilt die PolyForm Noncommercial License 1.0.0. Sie lässt die Rechte an den Drittbestandteilen unberührt.

Mit jeder Firmware-Kopie muss der Empfänger die vollständigen [Drittanbieterhinweise](THIRD_PARTY_NOTICES.txt) erhalten, beispielsweise als beiliegende Textdatei im Download-ZIP. Eine bloße Verlinkung auf das Repository reicht dafür nicht aus. Der Text enthält bereits die vollständigen Lizenztexte und die gesammelten Urheberhinweise; die einzelnen Originaltexte liegen zusätzlich unter [licenses/](licenses/).

## Welcher Stand wurde untersucht?

| Merkmal | Referenz |
|---|---|
| Anwendung | `dieselheizung-fw.bin`, 2.267.008 Bytes |
| SHA-256 Anwendung | `856f2bcab3a36f16f9bb200a0a672be29b9506fb05026555aa4c6de07a7447f9` |
| Bootloader | `bootloader.bin`, 23.136 Bytes |
| SHA-256 Bootloader | `55023983a95eb5b6214629387dd5869ce7cc0136ddd7a4da1b49848e6bd4e30e` |
| Ziel / Framework | ESP32-P4 / ESP-IDF **5.5.5** |
| ESP-IDF-Commit | `b774170ff46c393eeb5e495ea37936038d3f4f4f` |
| Compiler | GCC **14.2.0**, Espressif-Paket **esp-14.2.0_20260121** |
| C-Laufzeit | Newlib **4.3.0**, Ziel `riscv32-esp-elf` |

Die Binärdateien selbst werden durch diese Dokumentation weder veröffentlicht noch für eine kommerzielle Nutzung freigegeben. Die Bestandsaufnahme enthält Versionen, Komponentenprüfsummen, Herkunfts-Commits, ausgewählte Archivmitglieder und Lizenzdatei-Prüfsummen: [library-inventory-test7.json](research/library-inventory-test7.json).

Mit `python3 tools/check-license-inventory.py` lassen sich die gespeicherten Lizenztexte, `dependencies.lock` und vorhandene Referenz-Binärdateien auf unveränderte Prüfsummen prüfen. In einem sauberen Quelltext-Checkout fehlende Binärdateien werden ausdrücklich als `SKIP` gemeldet. Das Werkzeug erteilt keine Lizenzfreigabe für neue Quellen oder Build-Optionen.

## Bibliotheken und Entscheidung

| Bestandteil | Tatsächlich verwendeter Stand | Bedingungen für eine geschlossene Firmware |
|---|---|---|
| ESP-IDF und Espressif-Treiber | 5.5.5 | Überwiegend **Apache-2.0**; Lizenz und zutreffende Urheberhinweise mitliefern. Abweichende Quelltextlizenzen haben Vorrang und wurden separat berücksichtigt. |
| LVGL | **9.5.0** | **MIT**; vollständigen MIT-Hinweis erhalten. Kein Offenlegen des Anwendungscodes. |
| FreeRTOS | **10.5.1**, ESP-IDF-SMP-Anpassung | Kernel **MIT**, Espressif-Anteile zusätzlich Apache-2.0; Hinweise erhalten. |
| Mbed TLS / mbedcrypto / mbedx509 | **3.6.6** | Für dual lizenzierte Dateien wird ausdrücklich **Apache-2.0** aus `Apache-2.0 OR GPL-2.0-or-later` gewählt. Die GPL-Alternative wird für die Weitergabe nicht gewählt. |
| lwIP einschließlich SNTP | **2.2.0**, ESP-IDF-Port | **BSD-3-Clause**, zusätzliche Apache-Anteile; auch dateispezifische Urheberhinweise erhalten. |
| cJSON | **1.7.19** | **MIT**. |
| TLSF-Speicherverwaltung | **3.1**, Espressif-Fork | **BSD-3-Clause**, Copyright Matthew Conte. Die Erwähnung eines älteren GPL-TLSF-Verfahrens macht diese Implementierung nicht zur GPL-Bibliothek. |
| argtable3 | **3.2.2** | **BSD-3-Clause** und mitgelieferte BSD-/TCL-Unterbestandteile; vollständige gemischte `LICENSE` erhalten. |
| linenoise | ESP-IDF-Stand | **BSD-2-Clause**. |
| HTTP Parser | **2.7.0** | **MIT**, einschließlich der NGINX-/Joyent-Hinweise. |
| protobuf-c in ESP-Hosted | **1.4.1** | **BSD-2-Clause**. Diese eingebettete Bibliothek wird tatsächlich gelinkt; allein der Apache-Hinweis des übergeordneten Treibers wäre unvollständig. |
| ESP-MQTT | Commit `0e9ec171…` | **Apache-2.0** und **BSD-3-Clause** für `mqtt_msg.c` von Stephen Robinson. |
| SD/MMC-/SDIO-Ursprungsanteile | ESP-IDF-Stand | **ISC**, Anpassungen Apache-2.0; Uwe-Stuehler-Hinweise erhalten. |
| UBSAN-Ursprungsanteile | ESP-IDF-Stand | **BSD-2-Clause**; Linaro-/HelenOS-/Espressif-Hinweise erhalten. |
| Espressif-libc-Wrapper und RISC-V-Stringfunktionen | ESP-IDF-Stand | Teilweise **BSD-2-Clause-FreeBSD AND Apache-2.0**; beide Bedingungen berücksichtigen. Der ältere SPDX-Name entspricht BSD-2-Clause-Views. |
| Newlib `libc.a` / `libm.a` | **4.3.0** aus der tatsächlichen Toolchain | Mehrere freizügige BSD-/MIT-/ähnliche Lizenzen. Der vollständige Toolchain-Hinweis liegt bei. Die dort ausdrücklich auf Linux-Ziele begrenzten LGPL-Abschnitte 21/22 betreffen dieses Bare-Metal-RISC-V-Ziel nicht. |
| GCC `libgcc.a` / `libstdc++.a` | **14.2.0** | **GPLv3 mit GCC Runtime Library Exception 3.1**. Die Ausnahme gestattet die Verbindung unabhängiger proprietärer Programme nach einem geeigneten Kompiliervorgang. Kein pauschaler GPL-Ausschluss und keine Pflicht, den eigenen Anwendungscode deshalb offenzulegen. |
| Parallel-STL-Header der Toolchain | GCC-14.2.0-Stand | **Apache-2.0 mit LLVM-Ausnahme**; vollständiger Header-Lizenztext liegt bei. |
| ESPHome-Paneldefinition | Python-Datei, Commit `9f62cf92…` | **MIT**, kein eingebundener ESPHome-C/C++-Laufzeitcode. [Separat belegter Herkunftsabgleich](ESPHome-HERKUNFT.md). |
| Montserrat / Font Awesome Free | eigene `font_de_*`-Konvertierungen und LVGL-Standardschrift | **SIL OFL 1.1** für Schriftdateien/-daten. Mit Firmware gebündelter Verkauf ist möglich; die Schriftanteile bleiben unter OFL. Daraus entsteht keine Veröffentlichungspflicht für den Anwendungscode. Font Awesome wurde als Schrift, nicht als SVG-/JS-Icons übernommen. |

Die tatsächlich gelinkten GCC-Laufzeitarchive wurden berücksichtigt; die GPL-Lizenz des Compilerprogramms wurde nicht versehentlich auf seinen gesamten Output übertragen. Die Build-Befehle verwenden normalen GCC und enthalten keine `-fplugin`-Option. Die Voraussetzungen der Runtime-Ausnahme müssen auch bei späteren Änderungen am Build erfüllt bleiben. Separat veränderte oder ausgelieferte GCC-Laufzeitbibliotheken benötigen eine neue Bewertung.

### Vom Komponentenmanager geladene Pakete

| Paket | Version | Lizenz / im P4-Link ausgewählt |
|---|---|---|
| `espressif/avi_player` | 2.0.0 | Apache-2.0 / ja |
| `espressif/cmake_utilities` | 1.1.1 | Apache-2.0 / Build-Hilfe, kein ausgewähltes Laufzeitarchiv |
| `espressif/eppp_link` | 1.1.5 | Apache-2.0 / nein |
| `espressif/esp_hosted` | 2.12.11 | Apache-2.0; zusätzlich protobuf-c BSD / ja |
| `espressif/esp_lcd_touch` | 1.2.1 | Apache-2.0 / ja |
| `espressif/esp_lcd_touch_gt911` | 1.2.0~3 | Apache-2.0 / ja |
| `espressif/esp_lvgl_port` | 2.8.0~1 | Apache-2.0 / ja, Archiv heißt `liblvgl_port_lib.a` |
| `espressif/esp_serial_slave_link` | 1.1.2 | Apache-2.0 / kein eigenes ausgewähltes Archiv |
| `espressif/esp_wifi_remote` | 1.6.3 | Apache-2.0 / ja |
| `espressif/mdns` | 1.11.3 | Apache-2.0 / ja |
| `espressif/wifi_remote_over_eppp` | 0.3.3 | Apache-2.0 laut Paketmanifest / nein |
| `lvgl/lvgl` | 9.5.0 | MIT; Schriftlizenzen zusätzlich / ja |

Die vollständigen Herkunfts-Commits und Komponentenprüfsummen stehen in der maschinenlesbaren Bestandsaufnahme. Nicht ausgewählte Pakete wurden auf ihre vorgefundenen Lizenzen geprüft; sie wurden nicht deshalb zu ausgeliefertem Laufzeitcode erklärt.

## Prüfweg und Grenzen der Werkzeuge

1. Die 123 konfigurierten P4-Komponenten, `dependencies.lock` und 1.835 Compiler-Einträge wurden mit den tatsächlichen Quelltexten abgeglichen. Fehlende SPDX-Kennzeichnungen wurden nicht automatisch als fehlende Lizenz gewertet; unter anderem cJSON, lwIP und protobuf-c enthalten herkömmliche Lizenztexte.
2. Der Linkerbericht wählt Mitglieder aus **72 Anwendungsarchiven** und **11 Bootloaderarchiven** aus. Die Prüfung berücksichtigt diese ausgewählten Objektdateien und deren vom Compiler erfasste Quelltext-/Header-Abhängigkeiten. Das ist bewusst konservativ: Einzelne Abschnitte dieser Objekte können später vom Linker entfernt werden.
3. Zusätzlich wurde Espressifs offizielles Werkzeug **esp-idf-sbom 1.5.0** mit `--rem-unused --rem-config --file-tags --format spdx-json` ausgeführt: **74 Pakete** für die Anwendung und **12** für den Bootloader. Die [bereinigte Ergebnisübersicht](research/sbom-summary-test7.json) enthält keine lokalen Benutzerpfade.
4. Das automatische Werkzeug allein reicht nicht: Bei umbenannten Archiven und CMake-Unterbibliotheken fehlen unter anderem `esp_lvgl_port` und Teile von Mbed TLS in seiner Auswahl. Diese sind im Linkerbericht vorhanden und wurden zusätzlich manuell bewertet. Auch GCC-Runtime-Ausnahmen und alte Textlizenzen werden nicht zuverlässig allein aus SPDX-Tags erkannt.
5. Die gesammelten [Quelltext-/Headerhinweise](licenses/Source-Attributions-test7.txt) erhalten zusätzliche Urheber- und Lizenzangaben. Sie enthalten Kommentare und normalisierte Dateinamen, keine Funktionsimplementierungen. Die vollständigen Lizenzen liegen jeweils zusätzlich bei.

Nicht als ausgeführter P4-Code gewertet wurden bloß gebaute, aber nicht ausgewählte LVGL-Drittbibliotheken sowie das generierte CA-Bundle-Objekt. Das aktive LVGL-Archiv enthält hier keinen FreeType-, GLAD-, GIF- oder LodePNG-Decoder. Im Anwendungscode der Weboberfläche werden keine externen JavaScript-/CSS-Bibliotheken nachgeladen.

## Was diese Prüfung nicht freigibt

- **ESP32-C6-Funkfirmware:** Der P4-Hosttreiber ist geprüft, das separate, bereits auf dem C6 befindliche Funkabbild nicht. Sobald ein C6-Abbild mitgeliefert oder als Update angeboten wird, braucht genau dieses Abbild eine eigene Bestandsaufnahme. Aus dem P4-Linkerbericht lässt sich seine Lizenz nicht ableiten.
- **Optionaler C3-Raumfühler und Flutter-App:** eigenständige Firmware beziehungsweise Anwendung, keine Bestandteile des geprüften P4-Abbilds. Die vorhandenen DejaVu-Hinweise für den C3 liegen vorsorglich bei; das ist keine vollständige Prüfung seines Firmware-Abbilds.
- **Entwicklungswerkzeuge:** Node-/Python-Testpakete, Simulator und der Compiler selbst werden nicht mit der P4-Firmware weitergegeben. Ihre Verwendung als Werkzeug macht den eigenen Output nicht automatisch zu Open Source. Eingebundene Compiler-Runtimes wurden dagegen ausdrücklich geprüft.
- **Eigener Code und Medien:** Die Bibliotheksprüfung ersetzt weder die Lizenz des eigenen Codes (seit 16.12.2026 PolyForm Noncommercial 1.0.0) noch die Prüfung der Rechte an zusätzlich übernommenem Code oder Medien. Für die Originalfotos hat der Autor eigene Urheberschaft angegeben; sie werden nicht Teil des Firmware-Lizenzpakets.
- **Andere Fragen der Weitergabe:** Keine Patent-, Marken-, Produktsicherheits- oder Vertragsprüfung. Ein geschlossenes Binärabbild ist außerdem kein technischer Kopierschutz.

## Vorgehen bei der Weitergabe von Firmware-Abbildern

1. Der eigene Code steht unter der PolyForm Noncommercial License 1.0.0. Fremde Bibliotheken und Schriftanteile behalten ihre hier dokumentierten Rechte; die eigene Lizenz darf diese nicht überdecken.
2. Den tatsächlich weitergegebenen Stand bauen, Abhängigkeiten festhalten und die Bestandsaufnahme aktualisieren. Nach neuen Bibliotheken, fremden Quelltextübernahmen, anderen Build-Optionen, neuer Toolchain oder einem zusätzlichen C6-/C3-Abbild erneut prüfen.
3. Die vollständige `THIRD_PARTY_NOTICES.txt` zusammen mit jeder Firmware-Kopie ausliefern. Die Datei darf unabhängig vom Repository mit ausgeliefert werden.
4. Dieser Bericht dokumentiert die technische Prüfung und ersetzt keine Rechtsberatung.

## Maßgebliche Primärquellen

- [ESP-IDF 5.5.5: Urheberrechte und Vorrang dateispezifischer Hinweise](https://github.com/espressif/esp-idf/blob/v5.5.5/docs/en/COPYRIGHT.rst)
- [Mbed TLS: konkrete duale Lizenz dieses Quellstands](https://github.com/Mbed-TLS/mbedtls/blob/9d669eadb1955d348986b9280156710aaaadf79f/LICENSE)
- [GCC: vollständige Runtime Library Exception und Bedingungen](https://gcc.gnu.org/onlinedocs/libstdc%2B%2B/manual/license.html)
- [LVGL 9.5.0: MIT-Lizenz](https://github.com/lvgl/lvgl/blob/v9.5.0/LICENCE.txt)
- [Open Font License: kommerzielle Bündelung und proprietäre Anwendungen](https://openfontlicense.org/ofl-faq/)
- [Espressif SBOM-Werkzeug](https://github.com/espressif/esp-idf-sbom)

## English summary

No requirement to disclose the original application's source was identified for the exact P4 application and bootloader recorded above. Mbed TLS is used under its Apache-2.0 alternative; GCC runtime libraries are covered by the GCC Runtime Library Exception 3.1. Preserve and deliver the complete third-party notices with every firmware copy. Fonts retain their own licenses. This technical assessment is limited to the recorded build, excludes any separate C6 radio image, optional C3 image and Flutter app, and is not legal certification. This audit dates from when a sale was considered. The firmware is not for sale; since 16 Dec 2026 the original code is licensed under PolyForm Noncommercial 1.0.0.
