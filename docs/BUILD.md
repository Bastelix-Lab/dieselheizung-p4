# Bauen und testen / Build and test

Diese Seite ist die Kurzreferenz für Build, Tests und Updates. Den ganzen Weg vom Teilekauf bis zum ersten Start beschreibt die [Nachbau-Anleitung](NACHBAU.md).

## Voraussetzungen

- ESP-IDF **5.5.5** mit Werkzeugen für `esp32p4`, optional `esp32c3`.
- Git und für den ersten Komponentenabruf Internetzugang.
- C-Compiler, Python 3, Node.js **24** und npm für Hosttests.

`firmware/dependencies.lock` legt die Versionen der verwalteten Komponenten fest. Sie werden beim ersten Build geladen. Wer Versionen ändert, muss Display, Speicherbedarf und das Zusammenspiel mit dem WLAN-Chip (C6) neu prüfen.

## P4-Firmware

```sh
. /pfad/zu/esp-idf/export.sh
cp firmware/main/app_config.h.example firmware/main/app_config.h
cd firmware
export IDF_COMPONENT_CHECK_NEW_VERSION=0
idf.py build
```

Unter Windows setzt du die Variable in der Eingabeaufforderung mit `set IDF_COMPONENT_CHECK_NEW_VERSION=0`, in der PowerShell mit `$env:IDF_COMPONENT_CHECK_NEW_VERSION = "0"`.

`IDF_COMPONENT_CHECK_NEW_VERSION=0` ist nötig. Ohne die Variable fragt der Komponentenmanager die Registry nach neueren Versionen. Dabei stößt er auf Bedingungen mit Kconfig-Optionen (`ESP_HOSTED_HOST_USB_*`), die es im Projekt nicht gibt, und die Konfiguration bricht mit „Missing required kconfig option after retry“ ab. Das passiert auch in einem frischen Buildordner. Die gepinnten Versionen aus `dependencies.lock` bleiben davon unberührt.

`sdkconfig.defaults` legt Target, Board-Einstellungen und die Chip-Revision fest (ESP32-P4 unter v3, getestet mit v1.3; für v3.x siehe Kommentar in der Datei). Eine bereits vorhandene lokale `sdkconfig` hat Vorrang. Für einen reproduzierbaren Erstaufbau einen frischen Checkout verwenden. Wer eine `sdkconfig` von vor dem 21.12.2026 hat, löscht sie einmal: Sonst bleibt `CONFIG_BT_SMP_CRYPTO_STACK_TINYCRYPT` gesetzt, und das Koppeln von Bluetooth-Fühlern scheitert am DHKey-Check (Fehler in ESP-IDF 5.5.5 auf dem P4, siehe Kommentar in `sdkconfig.defaults`). Die Einstellungen auf dem Gerät bleiben davon unberührt.

Du musst dafür nichts tun, nur zur Erklärung: Damit das Display beim Speichern und bei Updates nicht flackert, verwendet der Build `CONFIG_LCD_DSI_ISR_CACHE_SAFE=y` zusammen mit einer [LVGL-Port-Anpassung](../firmware/compat/patch_lvgl_cache_safe.py). Sie erzeugt eine angepasste Kopie der festgelegten Port-Version ausschließlich im Buildverzeichnis. Verwaltete Komponenten werden nicht verändert. Bei einer anderen Upstream-Prüfsumme bricht die Konfiguration bewusst ab; die Anpassung muss dann erneut geprüft werden. Die benötigte DMA-Option wird vom SDK ausgewählt. Statische FreeRTOS-Allokation bleibt eingeschaltet. Ein bloßes Einschalten des DSI-Schalters mit dem unveränderten alten Port reicht nicht.

Nach demselben Muster korrigiert [patch_esp_hosted_sdio.py](../firmware/compat/patch_esp_hosted_sdio.py) den SDIO-Treiber von ESP-Hosted 2.12.11: Der Zählerstand 0xFFFFF gilt dort fälschlich als Busfehler, danach bleiben WLAN und Bluetooth stehen. Ab ESP-Hosted 2.12.12 ist das im Original behoben, die Anpassung kann dann entfallen.

Ergebnis: `firmware/build/dieselheizung-fw.bin`. Erstes Aufspielen mit **abgezogenem Heizungsanschluss**:

```sh
idf.py -p /dev/ttyACM0 flash monitor
```

Den Port anpassen, etwa `COM5` unter Windows. `flash` schreibt auch Bootloader und Partitionstabelle; nur die App-Datei reicht für ein fabrikneues Board nicht aus.

Die [Bootanimation](../boot-animation/README.md) wird optional separat geschrieben. Die Bedienoberfläche funktioniert auch ohne eingespielte Animation.

## Einrichtung

Vor dem Bauen in `firmware/main/app_config.h` das Hotspot-Kennwort ändern. Einrichtung am Tisch, Heizungswerte, Verdrahtung und erster Start stehen in der [Nachbau-Anleitung](NACHBAU.md) ab Abschnitt 8.

WLAN-Zugangsdaten, PIN und Einstellungen liegen im Speicher des Geräts (NVS), nicht in der Firmware. Die lokale `app_config.h` gehört nicht in Git.

## Tests am PC

Voraussetzungen: C-Compiler, Python 3, Node.js 24 mit npm.

```sh
npm ci --prefix tests
sh tests/run.sh
```

Die Tests prüfen Busframes, Verriegelungen, Zeitpläne, Regelung, Verbrauch, Tank, die Weboberfläche im simulierten Browser, die Sprachumschaltung, das C6-Update und die Unterprojekte. Sie sprechen kein Gerät an. Ist ESP-IDF aktiviert, kommen Prüfungen gegen den echten cJSON- und GPIO-Code der ESP-IDF hinzu. Fehlende optionale Bestandteile erscheinen als `SKIP`.

Die Tests ersetzen keinen Versuch an der Heizung. An der echten Heizung geprüft sind Start, Heizbetrieb, Stopp mit Nachlauf, Thermostat, sanfte Regelung und die lokale Automatik im wochenlangen Betrieb, außerdem Updates über WLAN und MQTT mit Home Assistant.

## Optionaler ESP32-C3-Raumfühler

Pinbelegung: `raumfuehler/firmware/main/pins.h`. Der C3 erhält sein eigenes Abbild:

```sh
. /pfad/zu/esp-idf/export.sh
cd raumfuehler/firmware
idf.py build
idf.py -p /dev/ttyACM1 flash monitor
```

Ergebnis: `raumfuehler/firmware/build/diesel-thermostat-fw.bin`. Bei geändertem Heizungs-Hotspot müssen die Fühlervorgaben dazu passen. Die Temperaturkorrektur erfolgt an der Heizung, nicht zusätzlich im Fühler.

## Optionaler nRF52840-Raumfühler

Fühler nur mit Bluetooth, gebaut mit Zephyr 4.3.0. Anschluss, Abbilder, Kopplung und Baubefehle stehen in [raumfuehler-nrf52840](../raumfuehler-nrf52840/README.md).

## OTA

Einstellungen → Wartung → Firmware aktualisieren verwendet die P4-App-Datei. Updates brauchen frisch bestätigten Stillstand und eine gesperrte Start-/Vorfüllstrecke. Erste Installation oder Änderungen der Partitionstabelle über USB durchführen.

## English

This page is the short reference for building, testing and updating. The full path from buying parts to the first heater start is in the [build guide](NACHBAU.en.md).

Activate ESP-IDF 5.5.5, copy `firmware/main/app_config.h.example` to `app_config.h`, change the hotspot password there, set `IDF_COMPONENT_CHECK_NEW_VERSION=0` (`set …` in the Windows Command Prompt, `$env:IDF_COMPONENT_CHECK_NEW_VERSION = "0"` in PowerShell; otherwise configuration fails with "Missing required kconfig option") and run `idf.py build` in `firmware/`. `sdkconfig.defaults` selects ESP32-P4 revisions below v3. Delete a local `sdkconfig` from before 21.12.2026 once, otherwise TinyCrypt stays selected and pairing Bluetooth sensors fails at the DHKey check. Disconnect the heater for the first USB flash. Host tests: `npm ci --prefix tests && sh tests/run.sh` (C compiler, Python 3, Node.js 24); they never contact a device. Build the optional C3 room sensor separately in `raumfuehler/firmware/`. OTA updates use `firmware/build/dieselheizung-fw.bin` under Settings → Maintenance and require a confirmed heater standstill.
