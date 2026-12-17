#pragma once
#include "scale_core.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

typedef struct {
    bool enabled;
    char host[64];
    uint16_t port;
    char username[64];
    char password[128];
    char discovery_prefix[48];
} tw_mqtt_config_t;

typedef struct {
    char name[24];
    char ssid[33];
    char password[65];
    char host[64];
    char p4_id[7];
    char bssid[13];
    tw_calibration_t cal;
    bool zero_captured;
    uint32_t revision;
    tw_mqtt_config_t mqtt;
} tw_config_t;

typedef struct {
    bool wifi;
    bool heater_ap;
    bool selected;
    bool target_verified;
    bool post_ok;
    int64_t last_post_us;
    char ip[16];
    char gateway[16];
    char note[64];
} tw_link_t;

esp_err_t tw_config_init(void);
void tw_config_get(tw_config_t *out);
uint32_t tw_config_revision(void);
void tw_config_mqtt_get(tw_mqtt_config_t *out, char name[24]);
bool tw_config_mqtt_enabled(void);
bool tw_config_calibrated(void);
esp_err_t tw_config_save(tw_config_t *cfg, uint32_t expected_revision);
bool tw_config_valid(const tw_config_t *cfg);
const char *tw_admin_key(void);
const char *tw_node_id(void);
const char *tw_ap_ssid(void);
void tw_identity_init(void);
void tw_measure_init(void);
void tw_measure_push(int32_t raw, int64_t now);
void tw_measure_fault(void);
tw_sample_t tw_measure_get(void);
void tw_link_get(tw_link_t *out);
void tw_link_network(bool up, const char *ip);
void tw_link_route(bool heater_ap, const char *gateway);
void tw_link_sender(bool verified, bool selected, bool posted, const char *note);
/* Form decoding is strict and never silently truncates credentials/values. */
bool tw_form_value(const char *body, const char *key, char *out, size_t capacity);
