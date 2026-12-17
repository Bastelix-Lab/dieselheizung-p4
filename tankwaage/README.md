# Tankwaage direkt am P4

Eigenständige Firmware für eine Tankwaage aus einem ESP8266 und einem HX711. Der Dieseltank steht auf einer Wägeplattform, die Waage sendet das **Bruttogewicht in kg direkt an einen ausdrücklich ausgewählten P4**. Das Bedienteil rechnet daraus den Tankvorrat. Optional sendet die Waage zusätzlich **selbst per MQTT an Home Assistant**, unabhängig davon, ob sie am P4 ausgewählt ist. Ohne eingerichtete MQTT-Verbindung bleibt diese Funktion aus.

Die Waage ist optional. Ohne sie verwaltest du den Tankinhalt am Bedienteil von Hand. Die Firmware ist ein eigenes Programm und braucht keine Tasmota-Firmware.

## Hardware

Gemeint ist kein bestimmtes Fertiggerät, sondern dieser Aufbau:

- ESP8266-Modul mit ESP8266EX und 4 MiB Flash (Flash DOUT, 40 MHz, CPU 80 MHz)
- HX711-Wägezellenverstärker, Kanal A mit Verstärkung 128
- Wägeplattform mit Wägezellen am HX711. Die Firmware lässt einen Bruttobereich von 0 bis 200 kg zu.

| Anschluss | ESP8266 |
| --- | --- |
| HX711 DOUT / DAT | GPIO4 |
| HX711 PD_SCK / CLK | GPIO5 |
| Kanal / Verstärkung | A / 128 |

Das sind GPIO-Nummern, keine aufgedruckten D-Nummern eines Entwicklungsboards. Die GPIO-Signale müssen zu 3,3 V passen. Den ESP8266 nicht mit einem 5-V-Datenausgang verbinden. Die Waage hat keine Verbindung zur Verkabelung der Heizung.

Der HX711-Treiber ist selbst implementiert. Er liest das native 24-Bit-Zweierkomplement. Der gesamte Taktpuls-Pfad liegt im internen RAM und nutzt direkt GPIO-Register sowie eine kurze CCOUNT-Warteschleife. Zu lange HIGH-Pulse werden erkannt und die Messung verworfen. Nach Start oder Sensorfehler werden vier Wandlungen verworfen. Ein Fenster aus neun Messungen prüft Median, Streuung und Alter. Gesättigte, veraltete, unruhige oder unkalibrierte Werte sind ungültig.

## Gewicht und Kalibrierung

- Die Waage liefert **Tank + Aufbauten + Diesel**. Das Leergewicht des Behälters gehört ausschließlich ins P4 (Beispiel: 1,3 kg). Den eigenen Wert selbst wiegen.
- Es gibt **keine automatische Tara**, weder beim Start noch bei einem Verbindungsfehler. Einen gefüllten Tank niemals als Nullpunkt speichern.
- Ein generischer Build startet ohne Kalibrierung. Er meldet ausdrücklich `gueltig:false` und `gewicht_kg:null`, bis die Kalibrierung bestätigt wurde.
- Wer eine bereits verifizierte Kalibrierung und Zugangsdaten fest einbauen will, kopiert `firmware/main/device_config.example.h` nach `firmware/main/device_config.h` und trägt dort die Werte ein. Die Datei ist von Git ausgeschlossen. Ihre Werte werden nur beim allerersten Start in ein leeres NVS übernommen. Die Beispieldatei enthält keine gültige Kalibrierung.
- Eine vorhandene gespeicherte Konfiguration hat Vorrang vor diesen Build-Vorgaben. Eine absichtlich deaktivierte Kalibrierung wird nach einem Neustart nicht wieder aktiviert. Ein beschädigter oder fremder Datensatz löst **kein automatisches Löschen oder Nachkalibrieren** aus.

**Neue Kalibrierung** auf der Einrichtungsseite unter **Kalibrierung → Neue Kalibrierung mit Referenzgewicht**: Tank vollständig von der Waage nehmen, die **leere Messplattform** ausdrücklich als Nullpunkt erfassen, anschließend ein bekanntes Referenzgewicht auflegen und dessen kg-Wert bestätigen.

**Vorhandene Werte importieren** unter **Vorhandene, geprüfte Kalibrierdaten importieren**: Kennst du für genau diese Waage den ADC-Nullpunkt der leeren Plattform und die ADC-Zählschritte pro kg, kannst du beide eintragen. Die Firmware rechnet:

```text
brutto_kg = (adc_wert - nullpunkt) / zaehlschritte_pro_kg
```

Ein Nullpunkt lässt sich nicht zuverlässig aus einer gerundeten Gewichtsangabe zurückrechnen.

## Bauen und testen

Abhängigkeiten: **Espressif ESP8266_RTOS_SDK Tag v3.4**, die dazugehörige Xtensa-LX106-Toolchain **GCC 8.4.0 / esp-2020r3**, CMake/Ninja und die Python-Abhängigkeiten des SDK. Getestet mit Python 3.10, click 7.1.2 und pyparsing 2.3.1. Die ESP-IDF-Installation für den P4 oder den ESP32-C3 lässt sich nicht als ESP8266-Ziel benutzen.

```sh
sh tankwaage/tests/run.sh
export IDF_PATH=/pfad/zum/ESP8266_RTOS_SDK
export PATH=/pfad/zur/xtensa-lx106-elf/bin:/pfad/zum/sdk-python-venv/bin:$PATH
cd tankwaage/firmware
python "$IDF_PATH/tools/idf.py" -B /tmp/tankwaage-build build
```

Ohne `device_config.h` ist der Build generisch. Für einen ausdrücklich generischen Build trotz vorhandener eigener Datei:

```sh
python "$IDF_PATH/tools/idf.py" -B /tmp/tankwaage-build-generic \
  -D TANKWAAGE_GENERIC_BUILD=ON build
```

Das Projekt verwendet nur seine angegebenen Komponenten einschließlich der gepinnten Apache-2.0-Komponente `esp-mqtt`. CoAP ist ausgeschlossen. CMake bindet automatisch eine per SHA256 geprüfte, korrigierte Kopie der SDK-Datei `esp_http_client.c` aus dem Buildverzeichnis ein. Die SDK-Quelldatei bleibt unverändert. Die Korrektur verschiebt die Umleitungssperre in die Behandlung tatsächlicher Weiterleitungen: HTTP 200 wird akzeptiert, Weiterleitungen werden weiterhin nicht verfolgt. Eine unbekannte Fassung der SDK-Quelldatei bricht den Build ab.

Die Hosttests (`tests/run.sh`, brauchen einen C-Compiler mit ASan/UBSan, Python 3 und die OpenSSL-Entwicklungsdateien) verwenden echte Produktionsfunktionen: ADC-Dekodierung, Filter, Kalibrierung, Alter und Grenzen, Nutzlast- und Antwortparser, NVS-Wiederherstellung und Schreibfehler, Revisionsschutz sowie den GET-/ID-/Auswahl-/POST-Pfad mit fragmentierten, unvollständigen und überlangen Antworten. Dazu kommen die WLAN-Zustandsmaschine mit Heimnetzverlust und -rückkehr, MQTT-Discovery als echtes JSON, das Verhalten bei Sensorausfall und Brokerverlust, die MQTT-Pause im P4-Fallback, der Kennwortschutz der Web-API und die OTA-Prüfungen. Die Tests verbinden sich mit keinem Gerät und keinem Broker.

## Erstinstallation per USB

Die erste Installation geht nur per USB und schreibt Bootloader, Partitionstabelle und App dieses Builds zusammen. Der Flash wird vorher gelöscht:

```sh
python "$IDF_PATH/tools/idf.py" -B /tmp/tankwaage-build -p /dev/ttyUSB0 erase_flash flash
```

Läuft auf dem Modul bisher eine andere Firmware (zum Beispiel Tasmota), ist das **kein OTA-Wechsel**. ESP8266_RTOS_SDK verwendet ein anderes Boot- und Partitionslayout, und alte Daten dürfen nicht als gültiges NVS interpretiert werden. Vorher die bisherige Konfiguration, möglichst ein komplettes Flashabbild, die genaue Kalibrierung und die Verdrahtung sichern.

Das Layout gilt für einen ESP8266 mit 4 MiB Flash:

| Bereich | Adresse | Größe |
| --- | --- | --- |
| NVS (Einstellungen, Kalibrierung, Schlüssel) | `0x9000` | `0x6000` |
| PHY | `0xf000` | `0x1000` |
| USB-Basisversion (`factory`) | `0x10000` | `0xf0000` |
| OTA-Auswahl (`otadata`) | `0x100000` | `0x2000` |
| Updatebereich `ota_0` | `0x110000` | `0xf0000` |
| Updatebereich `ota_1` | `0x210000` | `0xf0000` |

Bei einem späteren USB-Update einer bereits eingerichteten Waage **kein `erase_flash`** verwenden und nur die App schreiben (`app-flash`, Adresse `0x10000`). So bleiben WLAN, MQTT, Kalibrierung und Einrichtungsschlüssel im NVS erhalten.

## Einrichtung

1. Nach dem Flashen das Startprotokoll mit 74880 Baud lesen. Die Baudrate zum Flashen ist davon unabhängig. Dort stehen der geräteeigene Einrichtungsschlüssel und `Tankwaage-xxxxxx` als WLAN-Name. Den Schlüssel als Gerätekennwort sicher aufbewahren.
2. Dieses WLAN mit dem Einrichtungsschlüssel verbinden und `http://192.168.7.1/` öffnen. Der gleiche Schlüssel entsperrt die Einrichtungsseite. Er wird nicht in die Webseite eingebaut und dort nicht dauerhaft gespeichert.
3. Unter **Verbindung** WLAN-Name, WLAN-Kennwort, **P4-Adresse** und **Erwartete P4-ID** mit genau sechs Hex-Zeichen eintragen. Die P4-ID zeigt das P4 im Browser unter `http://<P4-Adresse>/api/tankwaage` im Feld `p4_id`. Gibt es mehrere gleichnamige WLAN-Zugangspunkte, kann zusätzlich die BSSID festgelegt werden.
4. Bevorzugt die Waage ins gemeinsame Heim-WLAN bringen und die feste LAN-Adresse des P4 eintragen. Ohne eingetragenes Heim-WLAN versucht die Waage automatisch den P4-Hotspot `Dieselheizung` mit dem Kennwort aus `TW_HEATER_AP_PASSWORD`. Vorgabe ist das Werkskennwort `heizung12`. Hast du am P4 ein eigenes Hotspot-Kennwort (`APP_AP_PASS`), kopiere vor dem Bauen `firmware/main/device_config.example.h` nach `firmware/main/device_config.h` und trage es dort ein. Auf der Einrichtungsseite lässt es sich nicht ändern. Die erwartete P4-ID bleibt auch dafür Pflicht. Ein leeres Kennwortfeld behält das gespeicherte Kennwort. Zum bewussten Löschen gibt es ein eigenes Häkchen.
5. **Speichern**, **Waage neu starten** und kalibrieren (siehe oben).
6. Am P4 unter **Einstellungen → Tank & Verbrauch → Tank und Waage** als **Vorratsquelle** die **Direktwaage** wählen, die Waage auswählen und **Leergewicht des Behälters (kg)** sowie **Maximaler Tankinhalt (l)** eintragen und speichern.
7. Auf der Waagenseite gültiges Bruttogewicht und bestätigte Übertragung prüfen. Am P4 Leergewicht, Tankinhalt und Füllstand prüfen. Für diese Prüfung muss die Heizung nicht laufen.

Das eigene Einrichtungs-WLAN der Waage bleibt dauerhaft erreichbar, damit sich falsche WLAN-Daten korrigieren lassen. Es verwendet deshalb einen anderen Adressbereich als der P4-Hotspot. Der Einrichtungsbereich `192.168.7.0/24` darf nicht zugleich dein Heim-LAN sein.

Der Einrichtungsschlüssel ist geräteeigen und wird einmalig im NVS gespeichert. Die Konfigurations-API verlangt ihn bei jedem Zugriff. Kennwörter werden nie von der API zurückgegeben. Das lokale Protokoll ist HTTP ohne TLS: nur im vertrauenswürdigen WLAN verwenden und nicht als Internetdienst freigeben. Die P4-ID verhindert versehentliches Senden an einen anderen P4, sie ist keine kryptografische Authentisierung.

## Heimnetz und automatischer P4-Fallback

Ein eingetragenes Heim-WLAN hat immer Vorrang. Solange es verbunden ist, bleibt die Waage darin, **auch wenn das P4 ausgeschaltet ist**. MQTT kann dann weiter an Home Assistant melden. Ist der P4 eingeschaltet und hat die Waage ausgewählt, bekommt er die Werte gleichzeitig direkt per HTTP an seine gespeicherte LAN-Adresse. Ein Ausfall von Home Assistant unterbricht diesen direkten Weg nicht.

Ist kein Heim-WLAN eingetragen oder kommt innerhalb von 30 Sekunden keine Verbindung zustande, versucht die Waage automatisch den P4-Hotspot. In diesem Modus wird das **tatsächlich per DHCP erhaltene Gateway** als P4-Adresse verwendet, nicht die gespeicherte Adresse aus dem Heimnetz. Die eingetragene P4-ID wird weiterhin vor jedem Messwert geprüft. MQTT wird während dieses Fallbacks gestoppt und verwendet dort keine Broker-Zugangsdaten.

Bei eingetragenem Heim-WLAN macht die Waage ungefähr alle fünf Minuten einen begrenzten Heimnetzversuch. Kommt das Heimnetz zurück, folgen LAN-Direktübertragung und MQTT wieder dem Heimnetz. Andernfalls kehrt die Waage nach höchstens 30 Sekunden zum P4-Hotspot zurück. Das Einrichtungs-WLAN bleibt in beiden Modi bestehen. WLAN-Änderungen über die Webseite werden nach einem Neustart übernommen.

## Optional selbst an Home Assistant senden

Auf der Einrichtungsseite unter **Home Assistant / MQTT (optional)** **MQTT aktivieren** und Broker-Adresse, Broker-Port, Benutzername, Kennwort und gegebenenfalls den Discovery-Präfix eintragen. Vorgabe sind Port `1883` und Präfix `homeassistant`. Die Firmware verwendet **lokales MQTT über TCP ohne TLS**. Ein leeres Kennwortfeld behält das gespeicherte Broker-Kennwort, das gesonderte Löschfeld entfernt es ausdrücklich. Der Status zeigt nur an, ob ein Kennwort hinterlegt ist. Weder API noch Protokollausgabe geben es zurück.

Der Broker muss aus dem eingetragenen Heim-WLAN erreichbar sein. Für P4 und Home Assistant gemeinsam gilt: Waage ins Heim-WLAN, P4 über seine LAN-Adresse, Broker im LAN. Der isolierte P4-Hotspot `192.168.4.x` bietet **keine Weiterleitung ins Heim-LAN**. Die Firmware baut keinen Router oder NAT-Dienst auf und pausiert MQTT im P4-Fallback. Eine erfolglose Brokerverbindung beeinflusst Messung und Direktübertragung zum P4 nicht.

Discovery legt ein Gerät mit Hersteller **Bastelix-Lab**, Modell **Diesel tank scale ESP8266**, Firmwareversion und der stabilen zwölfstelligen MAC-ID an. Dazu gehören:

| Entität | Inhalt |
| --- | --- |
| Bruttogewicht | kg, Geräteklasse `weight`, Zustandsklasse `measurement` |
| Kalibrierung gültig | Diagnose, ob eine bestätigte Kalibrierung vorliegt |

Es entstehen **eigene neue Entitäten** in Home Assistant. Entitäten einer früheren Firmware auf demselben Modul behalten ihre IDs nicht. Dashboards und Automationen gegebenenfalls umstellen. Eine Automation zum Weiterreichen an den P4 ist für den direkten Weg nicht nötig.

Messzustände werden etwa alle 10 Sekunden **nicht retained** und mit **QoS 0** gesendet. Es gibt keine Warteschlange für ältere Messwerte. Ein Fehler oder eine fehlende Kalibrierung liefert `gewicht_kg:null` und `gueltig:false`, das Gewicht wird in Home Assistant zusätzlich unavailable. Discovery und Verfügbarkeit sind retained. Den Verlust von Broker oder Gerät zeigt der Last Will `offline` an, alle Messentitäten haben zusätzlich 35 Sekunden Ablaufzeit. Vor einem absichtlichen MQTT-Stopp wird `offline` ausdrücklich gesendet. Die Wiederverbindung erfolgt bei vorhandenem Heimnetz nach 10 Sekunden und sendet Discovery erneut. MQTT läuft in einer eigenen Arbeitsschleife, damit Netzwerkwartezeiten weder den HX711 noch HTTP zum P4 anhalten.

Die Basis-Topics heißen `bastelix/tankwaage/<MAC>/state`, `/status` und `/availability`. Der Zustand enthält neben Bruttogewicht und Gültigkeit auch den ADC-Rohwert, soweit frisch vorhanden. Er enthält keine Zugangsdaten.

## Direkte Schnittstelle

Vor **jedem** Messwert-POST prüft die Waage mit einem GET Identität und Auswahl:

```http
GET /api/tankwaage?id=aabbccddeeff&name=Tankwaage
```

```json
{"ok":true,"p4_id":"abcdef","ausgewaehlt":true,"uebernommen":false,"intervall_s":10}
```

Nur bei passender eingetragener P4-ID und Auswahl folgt:

```http
POST /api/tankwaage
Content-Type: application/json
```

```json
{"id":"aabbccddeeff","name":"Tankwaage","gewicht_kg":8.671,"gueltig":true}
```

Bei Sensorfehler, abgelaufenen oder unkalibrierten Daten wird kein leerer Tank vorgetäuscht:

```json
{"id":"aabbccddeeff","name":"Tankwaage","gewicht_kg":null,"gueltig":false}
```

`uebernommen:true` bestätigt eine angenommene Meldung, auch die ausdrückliche Ungültig-Meldung. Die Waage meldet sich bei Auswahl alle 10 Sekunden, sonst alle 30 Sekunden nur mit ihrer Identität. Ein falsches Ziel, HTTP-Umleitungen, unvollständige Antworten oder Antworten über 256 Byte sperren den Messwertversand. WLAN und HTTP laufen getrennt von der Messschleife, HTTP-Wartezeit blockiert den HX711 nicht.

Die Gegenstelle im Bedienteil beschreibt die [API-Dokumentation](../docs/API.md).

## Update per WLAN (OTA)

Auf der Einrichtungsseite unter **Firmware aktualisieren** die **Firmware-Datei** auswählen, die **SHA256-Prüfsumme der Firmware** eintragen und mit **Firmware prüfen und aufspielen** starten. Die Datei ist die App aus deinem Build (`tankwaage.bin` im Buildverzeichnis), die Prüfsumme liefert zum Beispiel `sha256sum tankwaage.bin`. Ein komplettes Flash-Backup, ein Bootloader, ein Abbild für den P4 oder eine fremde Firmware ist keine OTA-App. Der Upload wird in kleinen Blöcken verarbeitet, die ganze Datei wird nicht im RAM gehalten.

`POST /api/ota` verlangt den Header `X-Setup-Key`, `Content-Type: application/octet-stream` und `X-Firmware-SHA256` mit 64 Hex-Zeichen. Vor der Auswahl zum Booten werden Länge, ESP8266-Appstruktur einschließlich Speicherbereichen, Firmware-Kennung, SDK-Prüfsumme, angehängter SHA256-Hash und die Upload-Prüfsumme kontrolliert. Fehler, Abbruch und unvollständige Dateien wählen kein neues Bootziel. Die laufende App wird nicht überschrieben. Der geschützte Status enthält Version, laufenden Bereich, Uploadgrenze, Updatezustand und den kleinsten bisher freien HTTP-Taskstack in Bytes.

**Keine automatische Rückkehr bei einem Absturz der neu gestarteten App:** Das gepinnte ESP8266-SDK besitzt keine Startbestätigung mit Rollback. Solange die Webseite erreichbar ist, startet **Basisversion wiederherstellen** (`POST /api/ota/factory` mit gültigem Schlüssel und Formularfeld `confirm=1`) die per USB installierte Basisversion. Das ändert weder Kalibrierung noch Einstellungen. Eine defekte neue App ohne erreichbare Webseite kann einen Eingriff per USB erfordern.

## Grenzen

- Am Gerät geprüft sind Bruttomessung, WLAN, paralleles MQTT, die direkte Übertragung zum P4 sowie OTA in beide Updatebereiche und die Rückkehr zur Basisversion. Das ersetzt keine Langzeitmessung.
- Freier Heap und Stackreserven unter WLAN- und MQTT-Last über lange Zeit sind nicht vermessen.
- HTTP und MQTT laufen ohne TLS.
- Die SDK-Version ist ein bewusst festgelegter Buildstand, keine Aussage über aktuelle Sicherheitswartung.
- Kein automatisches Rollback nach einem OTA-Update.

## Herkunft und Lizenz

Der eigene Anwendungscode und der HX711-Treiber wurden für dieses Projekt neu geschrieben. Für den eigenen Code gilt wie im Hauptprojekt die [PolyForm Noncommercial License 1.0.0](../LICENSE.md). Das ist keine Open-Source-Lizenz im Sinne der OSI. Es wurde kein Laufzeitcode fremder Waagen-Firmware und kein Arduino-HX711-Treiber eingebunden.

ESP8266_RTOS_SDK und seine tatsächlich verlinkten Bestandteile behalten ihre eigenen Lizenzen, unter anderem Apache-2.0, BSD- und MIT-Lizenzen sowie die Laufzeitausnahmen der Toolchain. Ein fertiges Abbild ist deshalb nicht pauschal „MIT“ oder „lizenzfrei“. Die Lizenzprüfung des P4-Builds gilt nicht automatisch für dieses zusätzliche Gerät. Den Stand dazu beschreibt [LICENSE-STATUS.md](../LICENSE-STATUS.md).

## English

Standalone firmware for a fuel tank scale built from an ESP8266 and an HX711 load-cell amplifier. The tank sits on a weighing platform. The scale sends the gross weight in kg directly to one explicitly selected P4 control unit over HTTP, which derives the fuel level. Optionally it also publishes to Home Assistant via local MQTT (TCP, no TLS) with discovery. It is its own firmware and needs no Tasmota.

**Hardware:** ESP8266EX module with 4 MiB flash, HX711 on channel A with gain 128. HX711 DOUT on GPIO4, PD_SCK on GPIO5 (GPIO numbers, not board "D" labels). 3.3 V logic only. Accepted gross range 0 to 200 kg.

**Build:** Espressif ESP8266_RTOS_SDK v3.4 with the xtensa-lx106 toolchain GCC 8.4.0 (esp-2020r3). Run `sh tankwaage/tests/run.sh` for host tests, then `idf.py build` in `tankwaage/firmware`. First installation is a full USB flash after erasing the flash. Later updates go over Wi-Fi (app image plus SHA256) or as app-only USB flash, which keeps settings and calibration.

**Setup:** Read the device setup key from the boot log at 74880 baud, join the `Tankwaage-xxxxxx` Wi-Fi with that key and open `http://192.168.7.1/`. Enter your home Wi-Fi, the P4 address and the six-digit hex P4 ID (field `p4_id` at `http://<P4 address>/api/tankwaage`), then calibrate: zero the empty platform, place a known reference weight and confirm it. Without home Wi-Fi the scale falls back to the P4 hotspot. If you changed the hotspot password on the P4, set the same one as `TW_HEATER_AP_PASSWORD` in `firmware/main/device_config.h` before building. On the P4 select the scale as fuel level source and enter the empty container weight there.

**Limits:** No automatic tare, never zero with a filled tank. The tare of the container is applied on the P4 only. No TLS. No automatic rollback after OTA. Long-term stability has not been measured. Own code is under PolyForm Noncommercial 1.0.0, SDK parts keep their own licenses.
