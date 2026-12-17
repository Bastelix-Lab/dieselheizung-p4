#!/bin/sh
set -eu
base=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
build=$(mktemp -d)
trap 'rm -rf "$build"' EXIT
cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
 -I"$base/firmware/main" "$base/tests/test_core.c" "$base/firmware/main/scale_core.c" -lm -o "$build/core"
"$build/core"
if ! pkg-config --exists openssl; then
    echo "ERROR: OTA integrity tests need host OpenSSL development files (libssl-dev and pkg-config)." >&2
    exit 1
fi
cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
 -I"$base/tests/stubs" -I"$base/firmware/main" \
 "$base/tests/test_ota.c" $(pkg-config --cflags --libs openssl) -o "$build/ota"
"$build/ota"
python3 "$base/tests/test_ota_image.py"
cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
 -I"$base/firmware/main" "$base/tests/test_network.c" "$base/firmware/main/network_core.c" -o "$build/network"
"$build/network"
cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
 -DTW_TEST_DEFAULTS -DTW_HEATER_AP_PASSWORD='"own-hotspot-key"' \
 -D_POSIX_C_SOURCE=200809L -include "$base/tests/compat.h" \
 -I"$base/tests/stubs" -I"$base/firmware/main" \
 "$base/tests/test_wifi.c" "$base/firmware/main/network_core.c" -o "$build/wifi"
"$build/wifi"
cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
 -DTW_TEST_DEFAULTS -DTW_FIRMWARE_VERSION='"test-ota"' -D_POSIX_C_SOURCE=200112L -Dasm=__asm__ -include "$base/tests/compat.h" \
 -I"$base/tests/stubs" -I"$base/firmware/main" \
 "$base/tests/test_config_transport.c" "$base/firmware/main/scale_config.c" \
 "$base/firmware/main/scale_core.c" -lm -o "$build/test_config_transport"
"$build/test_config_transport"
cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -g \
 -DTW_TEST_TASK_DELAY -DTW_FIRMWARE_VERSION='"test-mqtt"' \
 -I"$base/tests/stubs" -I"$base/firmware/main" \
 "$base/tests/test_mqtt.c" "$base/firmware/main/mqtt_core.c" \
 "$base/firmware/main/scale_core.c" -lm -o "$build/test_mqtt"
"$build/test_mqtt" > "$build/mqtt-output"
python3 - "$build/mqtt-output" <<'PY'
import json,sys
rows=open(sys.argv[1]).read().splitlines()
payloads=[json.loads(row) for row in rows if row.startswith('{')]
assert len(payloads)==2
for payload in payloads:
 assert payload['device']['manufacturer']=='Bastelix-Lab'
 assert payload['device']['sw_version']=='test-mqtt'
 assert payload['origin']['name']=='Bastelix-Lab'
 assert payload['expire_after']==35
 assert payload['device']['identifiers']==['bastelix_tankwaage_aabbccddeeff']
assert payloads[0]['device_class']=='weight' and payloads[0]['unit_of_measurement']=='kg'
assert payloads[0]['availability_mode']=='all' and len(payloads[0]['availability'])==2
print(rows[-1])
PY
if [ -n "${TANKWAAGE_SDK_ROOT:-}" ]; then
    python3 "$base/tests/test_sdk_http_redirect.py" "$TANKWAAGE_SDK_ROOT"
else
    python3 "$base/tests/test_sdk_http_redirect.py"
fi
