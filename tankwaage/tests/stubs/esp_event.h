#pragma once
#include "esp_err.h"
#include "tcpip_adapter.h"
typedef const char *esp_event_base_t;
#define WIFI_EVENT ((const char *)1)
#define IP_EVENT ((const char *)2)
#define ESP_EVENT_ANY_ID (-1)
#define WIFI_EVENT_STA_DISCONNECTED 5
#define IP_EVENT_STA_GOT_IP 1
#define IP_EVENT_STA_LOST_IP 2
typedef struct { tcpip_adapter_ip_info_t ip_info; } ip_event_got_ip_t;
esp_err_t esp_event_loop_create_default(void);
esp_err_t esp_event_handler_register(esp_event_base_t base,int32_t id,void (*callback)(void *,esp_event_base_t,int32_t,void *),void *arg);
