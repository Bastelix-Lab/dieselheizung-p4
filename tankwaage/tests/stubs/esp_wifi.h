#pragma once
#include <stdint.h>
#include "esp_err.h"
#define ESP_IF_WIFI_STA 0
#define ESP_IF_WIFI_AP 1
#define WIFI_STORAGE_RAM 0
#define WIFI_MODE_APSTA 3
#define WIFI_ALL_CHANNEL_SCAN 1
#define WIFI_AUTH_WPA2_PSK 3
#define WIFI_PS_NONE 0
typedef struct { int value; } wifi_init_config_t;
#define WIFI_INIT_CONFIG_DEFAULT() {0}
typedef union {
    struct { uint8_t ssid[32],password[64],bssid[6];bool bssid_set;int scan_method; } sta;
    struct { uint8_t ssid[32],password[64];unsigned ssid_len,channel,max_connection,authmode; } ap;
} wifi_config_t;
typedef struct { uint8_t ssid[33]; } wifi_ap_record_t;
typedef struct { uint8_t ssid[32],ssid_len; } wifi_event_sta_disconnected_t;
esp_err_t esp_wifi_get_mac(int interface, uint8_t *mac);
esp_err_t esp_wifi_init(const wifi_init_config_t *config);
esp_err_t esp_wifi_set_storage(int mode);
esp_err_t esp_wifi_set_mode(int mode);
esp_err_t esp_wifi_set_config(int interface,const wifi_config_t *config);
esp_err_t esp_wifi_start(void);
esp_err_t esp_wifi_set_ps(int mode);
esp_err_t esp_wifi_connect(void);
esp_err_t esp_wifi_disconnect(void);
esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t *ap);
