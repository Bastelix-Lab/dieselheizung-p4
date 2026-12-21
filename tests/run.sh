#!/bin/sh
set -eu
hier=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
repo=$(dirname "$hier")
bau=$(mktemp -d)
trap 'rm -rf "$bau"' EXIT
# Die Tests brauchen die lokale Konfiguration; in einem frischen Klon aus der Vorlage anlegen.
if [ ! -f "$repo/firmware/main/app_config.h" ]; then
  cp "$repo/firmware/main/app_config.h.example" "$repo/firmware/main/app_config.h"
  echo "Hinweis: firmware/main/app_config.h aus der Vorlage angelegt."
fi
cc -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -fsanitize=undefined,address -g \
 -I"$repo/firmware/main" -I"$repo/firmware/components/bluewire/include" \
 "$hier/test_logik.c" "$repo/firmware/main/betriebslogik.c" "$repo/firmware/main/zeitplan_logik.c" -o "$bau/logik"
"$bau/logik"
cc -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -fsanitize=undefined,address -g \
 -I"$hier/stubs" -I"$repo/firmware/main" -I"$repo/firmware/components/bluewire/include" \
 "$hier/test_zeitplan.c" "$repo/firmware/main/zeitplan_logik.c" "$repo/firmware/main/language.c" -o "$bau/zeitplan"
"$bau/zeitplan"
cc -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,address -g -ffunction-sections -fdata-sections \
 -I"$hier/stubs" -I"$repo/firmware/main" -I"$repo/firmware/components/bluewire/include" \
 "$hier/test_settings.c" -Wl,--gc-sections -o "$bau/settings"
"$bau/settings"
cc -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,address -g \
 -I"$repo/firmware/main" "$hier/test_sanft_verbrauch.c" \
 "$repo/firmware/main/sanftregelung.c" "$repo/firmware/main/verbrauch.c" -lm -o "$bau/sanft"
"$bau/sanft"
cc -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,address -g \
 -I"$hier/stubs" -I"$repo/firmware/main" -I"$repo/firmware/components/bluewire/include" \
 "$hier/test_tankstand.c" "$repo/firmware/main/tankstand.c" "$repo/firmware/main/verbrauch.c" \
 "$repo/firmware/main/betriebslogik.c" -lm -o "$bau/tank"
"$bau/tank"
cc -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,address -g \
 -I"$repo/firmware/main" -I"$repo/firmware/components/bluewire/include" \
 "$hier/test_language.c" "$repo/firmware/main/language.c" "$repo/firmware/components/bluewire/bluewire.c" -o "$bau/language"
"$bau/language"
cc -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,address -g \
 -I"$repo/firmware/main" -I"$repo/firmware/components/bluewire/include" \
 "$hier/test_automatik.c" "$repo/firmware/main/automatik.c" "$repo/firmware/main/betriebslogik.c" -o "$bau/automatik"
"$bau/automatik"
cc -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,address -g \
 -I"$repo/firmware/main" "$hier/test_c6_ota_logic.c" \
 "$repo/firmware/main/c6_ota_logic.c" -o "$bau/c6_ota"
"$bau/c6_ota"
cc -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,address -g \
 -I"$repo/firmware/main" "$hier/test_c6_waechter.c" \
 "$repo/firmware/main/c6_waechter.c" -o "$bau/c6_waechter"
"$bau/c6_waechter"
# BTHome-Funkformat Raumfuehler -> Heizung (AES-CCM ueber die mbedtls des Hosts).
cc -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,address -g \
 -I"$repo/firmware/components/bthome/include" "$hier/test_bthome.c" \
 "$repo/firmware/components/bthome/bthome.c" -lmbedcrypto -o "$bau/bthome"
"$bau/bthome"
# Zustand und Kopplung zwischen P4 und nRF-Raumfuehler.
cc -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,address -g \
 -I"$repo/firmware/components/fuehlerfunk/include" "$hier/test_fuehlerfunk.c" \
 "$repo/firmware/components/fuehlerfunk/fuehlerfunk.c" -o "$bau/fuehlerfunk"
"$bau/fuehlerfunk"
# HCI-Bausteine des Raumfuehler-BLE-Melders.
cc -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,address -g \
 -I"$repo/raumfuehler/firmware/components/ble_melder/include" "$hier/test_ble_hci.c" \
 "$repo/raumfuehler/firmware/components/ble_melder/ble_hci.c" -o "$bau/ble_hci"
"$bau/ble_hci"
# Meldetakt des Raumfuehlers: BLE-/WLAN-Betrieb und Rueckfaelle.
cc -std=c11 -Wall -Wextra -Werror -fsanitize=undefined,address -g \
 -I"$repo/raumfuehler/firmware/components/meldetakt/include" "$hier/test_meldetakt.c" \
 "$repo/raumfuehler/firmware/components/meldetakt/meldetakt.c" -lm -o "$bau/meldetakt"
"$bau/meldetakt"
python3 "$hier/test_c6_update.py"
python3 "$repo/c6-wlan/test_build.py"
python3 "$hier/test_automatik_api.py"
python3 "$hier/test_automatik_display.py"
python3 "$hier/test_automatik_controller.py"
python3 "$hier/test_language_api.py"
python3 "$hier/test_soll_api.py"
python3 "$hier/test_logbuch.py"
python3 "$hier/test_language_catalog.py"
python3 "$hier/test_lvgl_cache_safe.py"
python3 "$hier/test_esp_hosted_sdio.py"
python3 "$hier/test_boot_video.py"
python3 "$hier/test_ota_probe.py"
python3 "$hier/test_wifi_watchdog.py"
python3 "$hier/test_tank_api.py"
python3 "$hier/test_tankwaage_api.py"
python3 "$hier/test_c3_response.py"
sh "$repo/tankwaage/tests/run.sh"
python3 "$hier/test_interner_sensor.py"
python3 "$hier/test_bus_anzeige.py"
python3 "$hier/test_tank_capacity_ui.py"
python3 "$hier/test_regel_anbindung.py"
python3 "$hier/test_ble_regelung.py"
python3 "$hier/test_ble_api.py"
python3 "$hier/test_state_json.py"
python3 "$hier/test_state_delivery.py"
python3 "$hier/test_mqtt_verbrauch.py"
sh "$repo/firmware/components/bluewire/test/run.sh"

# Optional: echter ESP-IDF-Treibercode fuer den UART/GPIO-Routing-Test.
if [ -n "${IDF_PATH:-}" ] || [ -f "$HOME/esp/esp-idf-5.5/components/esp_driver_gpio/src/gpio.c" ]; then
    python3 "$hier/test_uart_routing.py"
else
    echo "SKIP: UART/GPIO-Routing-Test braucht eine installierte ESP-IDF (IDF_PATH)."
fi

# ZIP-Download der Weboberflaeche (benoetigt Node.js >= 18 und Python 3).
if command -v node >/dev/null 2>&1; then
    node "$hier/test_diagnose_download.mjs"
    node "$hier/test_verbrauch_web.mjs"
    node "$hier/test_language_web.mjs"
    node "$hier/test_consumption_modal.mjs"
    node "$hier/test_c6_update_web.mjs"
    node "$hier/test_automatik_web.mjs"
    node "$hier/test_ble_web.mjs"
else
    echo "SKIP: Web-Diagnose-Test braucht Node.js >= 18."
fi
