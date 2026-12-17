#include "scale_config.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "nvs.h"

#if defined(__has_include) && !defined(TW_TEST_DEFAULTS) && !defined(TW_IGNORE_DEVICE_CONFIG)
#if __has_include("device_config.h")
#include "device_config.h"
#endif
#endif
#ifndef TW_SEED_CALIBRATION_CONFIRMED
#include "device_config.example.h"
#endif
#ifndef TW_SEED_MQTT_ENABLED
#define TW_SEED_MQTT_ENABLED 0
#define TW_SEED_MQTT_HOST ""
#define TW_SEED_MQTT_PORT 1883
#define TW_SEED_MQTT_USER ""
#define TW_SEED_MQTT_PASSWORD ""
#define TW_SEED_MQTT_DISCOVERY_PREFIX "homeassistant"
#endif

static SemaphoreHandle_t s_config_lock, s_measure_lock, s_link_lock;
static tw_config_t s_config;
static tw_filter_t s_filter;
static tw_link_t s_link;
static char s_key[33], s_node[13], s_ap[25];
static const char *TAG = "tank_config";

typedef struct {
    char name[24], ssid[33], password[65], host[64], p4_id[7], bssid[13];
    tw_calibration_t cal;
    bool zero_captured;
    uint32_t revision;
} legacy_config_v1_t;
typedef struct {
    uint32_t version;
    legacy_config_v1_t config;
    char key[33];
} legacy_record_v1_t;
typedef struct {
    uint32_t version;
    tw_config_t config;
    char key[33];
} config_record_t;

static bool terminated(const char *s, size_t n) { return memchr(s, 0, n) != NULL; }
static bool stored_bool_valid(const bool *value) {
    const bool yes = true, no = false;
    return !memcmp(value, &yes, sizeof(*value)) || !memcmp(value, &no, sizeof(*value));
}
static bool printable(const char *s) {
    for (const unsigned char *p = (const unsigned char *)s; *p; ++p)
        if (*p < 32 || *p == 127) return false;
    return true;
}
bool tw_config_valid(const tw_config_t *c) {
    if (!c || !terminated(c->name, sizeof(c->name)) || !*c->name || !printable(c->name) ||
        !terminated(c->ssid, sizeof(c->ssid)) || !terminated(c->password, sizeof(c->password)) ||
        !terminated(c->host, sizeof(c->host)) || !terminated(c->p4_id, sizeof(c->p4_id)) ||
        !terminated(c->bssid, sizeof(c->bssid))) return false;
    size_t pw = strlen(c->password);
    if (pw && pw < 8) return false;
    if (pw == 64 && !tw_hex_id(c->password, 64)) return false;
    if (*c->host && !tw_host_valid(c->host)) return false;
    if (*c->p4_id && !tw_hex_id(c->p4_id, 6)) return false;
    if (*c->bssid && !tw_hex_id(c->bssid, 12)) return false;
    if (c->cal.known && !tw_calibration_valid(&c->cal)) return false;
    if (c->zero_captured && (c->cal.zero_raw <= -8388608 || c->cal.zero_raw >= 8388607)) return false;
    const tw_mqtt_config_t *m = &c->mqtt;
    if (!terminated(m->host, sizeof(m->host)) || !terminated(m->username, sizeof(m->username)) ||
        !terminated(m->password, sizeof(m->password)) || !terminated(m->discovery_prefix, sizeof(m->discovery_prefix))) return false;
    if ((*m->host && !tw_host_valid(m->host)) || (m->enabled && !*m->host) || !m->port ||
        !*m->discovery_prefix || !printable(m->username) || !printable(m->password)) return false;
    const size_t prefix_len = strlen(m->discovery_prefix);
    if (m->discovery_prefix[0] == '/' || m->discovery_prefix[prefix_len-1] == '/') return false;
    for (const unsigned char *p = (const unsigned char *)m->discovery_prefix; *p; ++p)
        if (!isalnum(*p) && *p != '_' && *p != '-' && *p != '/') return false;
    return true;
}

static esp_err_t store(const tw_config_t *c) {
    config_record_t record = {.version = 2, .config = *c};
    memcpy(record.key, s_key, sizeof(record.key));
    nvs_handle handle;
    esp_err_t err = nvs_open("tankwaage", NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;
    err = nvs_set_blob(handle, "config", &record, sizeof(record));
    if (err == ESP_OK) err = nvs_commit(handle);
    nvs_close(handle);
    return err;
}

esp_err_t tw_config_init(void) {
    s_config_lock = xSemaphoreCreateMutex();
    s_measure_lock = xSemaphoreCreateMutex();
    s_link_lock = xSemaphoreCreateMutex();
    if (!s_config_lock || !s_measure_lock || !s_link_lock) return ESP_ERR_NO_MEM;
    strcpy(s_config.name, "Tankwaage");
    strlcpy(s_config.ssid, TW_SEED_WIFI_SSID, sizeof(s_config.ssid));
    strlcpy(s_config.password, TW_SEED_WIFI_PASSWORD, sizeof(s_config.password));
    strlcpy(s_config.host, TW_SEED_P4_HOST, sizeof(s_config.host));
    strlcpy(s_config.p4_id, TW_SEED_P4_ID, sizeof(s_config.p4_id));
    s_config.revision = 1;
    s_config.cal = (tw_calibration_t){.known = TW_SEED_CALIBRATION_CONFIRMED,
        .zero_raw = TW_SEED_ZERO_RAW, .counts_per_kg = TW_SEED_COUNTS_PER_KG};
    s_config.mqtt = (tw_mqtt_config_t){.enabled = TW_SEED_MQTT_ENABLED, .port = TW_SEED_MQTT_PORT};
    strlcpy(s_config.mqtt.host, TW_SEED_MQTT_HOST, sizeof(s_config.mqtt.host));
    strlcpy(s_config.mqtt.username, TW_SEED_MQTT_USER, sizeof(s_config.mqtt.username));
    strlcpy(s_config.mqtt.password, TW_SEED_MQTT_PASSWORD, sizeof(s_config.mqtt.password));
    strlcpy(s_config.mqtt.discovery_prefix, TW_SEED_MQTT_DISCOVERY_PREFIX, sizeof(s_config.mqtt.discovery_prefix));
    if (!tw_config_valid(&s_config)) return ESP_ERR_INVALID_ARG;

    nvs_handle handle;
    esp_err_t err = nvs_open("tankwaage", NVS_READONLY, &handle);
    if (err == ESP_OK) {
        union { config_record_t current; legacy_record_v1_t old; } record;
        size_t size = 0;
        err = nvs_get_blob(handle, "config", NULL, &size);
        if (err == ESP_OK && size <= sizeof(record)) err = nvs_get_blob(handle, "config", &record, &size);
        else if (err == ESP_OK) err = ESP_ERR_INVALID_STATE;
        nvs_close(handle);
        if (err == ESP_OK) {
            bool migrate = false;
            tw_config_t restored = {0};
            const char *key = NULL;
            if (size == sizeof(legacy_record_v1_t) && record.old.version == 1 &&
                stored_bool_valid(&record.old.config.cal.known) && stored_bool_valid(&record.old.config.zero_captured)) {
                const legacy_config_v1_t *old = &record.old.config;
                // Preserve exact v1 values, including intentional invalid calibration.
                memcpy(restored.name, old->name, sizeof(restored.name));
                memcpy(restored.ssid, old->ssid, sizeof(restored.ssid));
                memcpy(restored.password, old->password, sizeof(restored.password));
                memcpy(restored.host, old->host, sizeof(restored.host));
                memcpy(restored.p4_id, old->p4_id, sizeof(restored.p4_id));
                memcpy(restored.bssid, old->bssid, sizeof(restored.bssid));
                restored.cal = old->cal; restored.zero_captured = old->zero_captured; restored.revision = old->revision;
                restored.mqtt.port = 1883;
                strcpy(restored.mqtt.discovery_prefix, "homeassistant");
                key = record.old.key; migrate = true;
            } else if (size == sizeof(config_record_t) && record.current.version == 2 &&
                stored_bool_valid(&record.current.config.cal.known) && stored_bool_valid(&record.current.config.zero_captured) &&
                stored_bool_valid(&record.current.config.mqtt.enabled)) {
                restored = record.current.config; key = record.current.key;
            }
            if (!key || !restored.revision || !tw_config_valid(&restored) ||
                !terminated(key, sizeof(s_key)) || !tw_hex_id(key, 32)) {
                // Never overwrite an unknown/broken record with device seed calibration.
                ESP_LOGE(TAG, "Saved configuration invalid; no automatic reset or calibration");
                return ESP_ERR_INVALID_STATE;
            }
            s_config = restored;
            memcpy(s_key, key, sizeof(s_key));
            return migrate ? store(&s_config) : ESP_OK;
        }
        if (err != ESP_ERR_NVS_NOT_FOUND) return err;
    } else if (err != ESP_ERR_NVS_NOT_FOUND) return err;

    // A key and an explicitly confirmed seed are written once, never per sample.
    for (size_t i = 0; i < 4; ++i) snprintf(s_key + i * 8, 9, "%08x", (unsigned)esp_random());
    return store(&s_config);
}

void tw_config_get(tw_config_t *out) {
    xSemaphoreTake(s_config_lock, portMAX_DELAY);
    *out = s_config;
    xSemaphoreGive(s_config_lock);
}
uint32_t tw_config_revision(void) {
    xSemaphoreTake(s_config_lock, portMAX_DELAY);
    uint32_t revision = s_config.revision;
    xSemaphoreGive(s_config_lock);
    return revision;
}
void tw_config_mqtt_get(tw_mqtt_config_t *out, char name[24]) {
    xSemaphoreTake(s_config_lock, portMAX_DELAY);
    *out = s_config.mqtt;
    if (name) memcpy(name, s_config.name, sizeof(s_config.name));
    xSemaphoreGive(s_config_lock);
}
bool tw_config_mqtt_enabled(void) {
    xSemaphoreTake(s_config_lock, portMAX_DELAY);
    const bool enabled = s_config.mqtt.enabled;
    xSemaphoreGive(s_config_lock);
    return enabled;
}
bool tw_config_calibrated(void) {
    xSemaphoreTake(s_config_lock, portMAX_DELAY);
    const bool calibrated = s_config.cal.known;
    xSemaphoreGive(s_config_lock);
    return calibrated;
}
esp_err_t tw_config_save(tw_config_t *c, uint32_t expected) {
    if (!tw_config_valid(c)) return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(s_config_lock, portMAX_DELAY);
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (s_config.revision == expected) {
        c->revision = expected == UINT32_MAX ? 1 : expected + 1;
        err = store(c);
        if (err == ESP_OK) s_config = *c;
    }
    xSemaphoreGive(s_config_lock);
    return err;
}
void tw_identity_init(void) {
    uint8_t mac[6];
    ESP_ERROR_CHECK(esp_wifi_get_mac(ESP_IF_WIFI_STA, mac));
    snprintf(s_node, sizeof(s_node), "%02x%02x%02x%02x%02x%02x", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    snprintf(s_ap, sizeof(s_ap), "Tankwaage-%.6s", s_node + 6);
}
const char *tw_admin_key(void) { return s_key; }
const char *tw_node_id(void) { return s_node; }
const char *tw_ap_ssid(void) { return s_ap; }
void tw_measure_init(void) { tw_filter_init(&s_filter); }
void tw_measure_push(int32_t raw, int64_t now) {
    xSemaphoreTake(s_measure_lock, portMAX_DELAY);
    tw_filter_push(&s_filter, raw, now);
    xSemaphoreGive(s_measure_lock);
}
void tw_measure_fault(void) {
    xSemaphoreTake(s_measure_lock, portMAX_DELAY);
    tw_filter_fault(&s_filter);
    xSemaphoreGive(s_measure_lock);
}
tw_sample_t tw_measure_get(void) {
    xSemaphoreTake(s_config_lock, portMAX_DELAY);
    const tw_calibration_t cal = s_config.cal;
    xSemaphoreGive(s_config_lock);
    xSemaphoreTake(s_measure_lock, portMAX_DELAY);
    tw_sample_t s = tw_filter_sample(&s_filter, &cal, esp_timer_get_time());
    xSemaphoreGive(s_measure_lock);
    return s;
}
void tw_link_get(tw_link_t *out) {
    xSemaphoreTake(s_link_lock, portMAX_DELAY); *out = s_link; xSemaphoreGive(s_link_lock);
}
void tw_link_network(bool up, const char *ip) {
    xSemaphoreTake(s_link_lock, portMAX_DELAY);
    s_link.wifi = up;
    strlcpy(s_link.ip, ip ? ip : "", sizeof(s_link.ip));
    if (!up) { s_link.post_ok = false; s_link.target_verified = false; s_link.selected = false; s_link.gateway[0]=0; }
    xSemaphoreGive(s_link_lock);
}
void tw_link_route(bool heater_ap, const char *gateway) {
    xSemaphoreTake(s_link_lock,portMAX_DELAY);
    s_link.heater_ap=heater_ap;strlcpy(s_link.gateway,gateway ? gateway : "",sizeof(s_link.gateway));
    xSemaphoreGive(s_link_lock);
}
void tw_link_sender(bool verified, bool selected, bool posted, const char *note) {
    xSemaphoreTake(s_link_lock, portMAX_DELAY);
    s_link.target_verified = verified; s_link.selected = selected; s_link.post_ok = posted;
    if (posted) s_link.last_post_us = esp_timer_get_time();
    strlcpy(s_link.note, note, sizeof(s_link.note));
    xSemaphoreGive(s_link_lock);
}

static int hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
bool tw_form_value(const char *body, const char *key, char *out, size_t size) {
    bool found = false;
    const size_t keylen = strlen(key);
    if (!body || !size) return false;
    for (const char *p = body; *p;) {
        const char *end = strchr(p, '&');
        if (!end) end = p + strlen(p);
        const char *eq = memchr(p, '=', (size_t)(end - p));
        if (eq && (size_t)(eq - p) == keylen && !memcmp(p, key, keylen)) {
            if (found) return false;
            found = true;
            size_t n = 0;
            for (const char *v = eq + 1; v < end; ++v) {
                unsigned char c = (unsigned char)*v;
                if (c == '+') c = ' ';
                else if (c == '%') {
                    if (end - v < 3 || hex(v[1]) < 0 || hex(v[2]) < 0) return false;
                    c = (unsigned char)((hex(v[1]) << 4) | hex(v[2])); v += 2;
                }
                if (!c || c < 32 || c == 127 || n + 1 >= size) return false;
                out[n++] = (char)c;
            }
            out[n] = 0;
        }
        p = *end ? end + 1 : end;
    }
    return found;
}
