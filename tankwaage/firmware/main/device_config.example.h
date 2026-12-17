#pragma once
/* Copy to ignored device_config.h only for YOUR device. Never auto-tare a
 * loaded tank. Generic builds deliberately start without valid calibration. */
#define TW_SEED_CALIBRATION_CONFIRMED 0
#define TW_SEED_ZERO_RAW 0
#define TW_SEED_COUNTS_PER_KG 0.0
/* P4 hotspot password for the automatic fallback. Must match APP_AP_PASS in
 * the P4's app_config.h. Compiled in, so changing it needs a new build. */
#define TW_HEATER_AP_PASSWORD "heizung12"
#define TW_SEED_P4_HOST ""
#define TW_SEED_P4_ID ""
#define TW_SEED_WIFI_SSID ""
#define TW_SEED_WIFI_PASSWORD ""
#define TW_SEED_MQTT_ENABLED 0
#define TW_SEED_MQTT_HOST ""
#define TW_SEED_MQTT_PORT 1883
#define TW_SEED_MQTT_USER ""
#define TW_SEED_MQTT_PASSWORD ""
#define TW_SEED_MQTT_DISCOVERY_PREFIX "homeassistant"
