# P4-Firmware

Firmware für das Bedienteil auf dem Guition JC4880P443 (ESP32-P4 mit ESP32-C6 als WLAN-Modul). Referenz: **ESP-IDF 5.5.5**.

- [Projektübersicht](../README.md)
- [Nachbau: Verdrahtung und Einrichtung](../docs/NACHBAU.md)
- [Bauen, Flashen und Einrichten](../docs/BUILD.md)
- [Bedienung](../docs/BEDIENUNG.md)
- [HTTP und WebSocket](../docs/API.md)
- [Home Assistant](../docs/HOME_ASSISTANT.md)
- [Abhängigkeiten und Schriften](../docs/THIRD_PARTY.md)
- [Firmware für das WLAN-Modul (C6)](../c6-wlan/README.md)
- [Optionale Startanimation](../boot-animation/README.md)

## Codeübersicht

| Bereich | Aufgabe |
|---|---|
| `main/controller.c` | Bus-Master und Zustandsführung |
| `main/betriebslogik.c` | Verriegelungen für Start, Stopp, Vorfüllen und Updates |
| `main/sanftregelung.c` | sanfte Temperaturregelung |
| `main/automatik.c` | lokale Ein-/Ausschaltregelung (automatisches Heizen) als reine Zustandslogik |
| `main/raumtemp.c` | Raumtemperatur als Regelgröße: nimmt Werte aller Quellen an und entscheidet, welcher gilt |
| `main/ble_empfang.c` | Empfang der BTHome-Pakete des Raumfühlers über den Bluetooth-Controller im C6 |
| `main/heater_state.c` | gemeinsamer Anzeigezustand, Tankwerte und Verbrauch |
| `main/tankstand.c` | Tankvorrat aus manueller Angabe oder Waage, Startsperre bei Reserve |
| `main/verbrauch.c` | Verbrauchsschätzung aus erfassten Pumpenimpulsen |
| `main/ui.c`, `main/language.c` | LVGL und Deutsch/Englisch |
| `main/boot_video.c` | optionale Startanimation aus der Partition `video` |
| `main/webserver.c`, `main/web/index.html` | HTTP, WebSocket und Weboberfläche |
| `main/wifi.c`, `main/captive.c` | WLAN über den C6 (Heim-WLAN und eigener Hotspot), Captive Portal zum Einrichten |
| `main/c6_waechter.c` | Wächter für das WLAN-Modul: erkennt einen hängenden C6 und entscheidet über den Neuaufbau |
| `main/c6_update.c`, `main/c6_ota_logic.c` | getrenntes C6-Update mit Dateifreigabe und Stillstandsverriegelung |
| `main/mqtt.c` | Home Assistant Discovery und Zustandsmeldungen |
| `main/zeit.c`, `main/zeitplan.c`, `main/zeitplan_logik.c` | RTC/NTP und Wochenpläne |
| `main/settings.c` | dauerhafte Einstellungen im NVS |
| `main/logbuch.c` | Log- und Bus-Ringpuffer |
| `components/bluewire/` | portabler Protokollkern und Referenztests |
| `components/bthome/` | BTHome-v2-Funkformat, gemeinsam mit dem Raumfühler |
| `components/display/` | Guition-Panel und GT911-Touch |
| `components/board_i2c/`, `ds3231/`, `sht_sensor/` | gemeinsamer Bus und Sensoren |

`main/app_config.h.example` enthält die dokumentierten Werksvorgaben, keine persönlichen WLAN-/MQTT-Daten. Die lokale Kopie `app_config.h` bleibt außerhalb von Git.

Keine großen lokalen JSON-Puffer in zyklischen Tasks anlegen: Auf dem P4 teilen sich Display, LVGL und WLAN/C6 den internen Speicher. Die Zustandsausgabe nutzt Heap-Puffer; Prüfungen zu Länge und Lebensdauer stehen unter `../tests/`.
