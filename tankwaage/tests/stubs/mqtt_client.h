#pragma once
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>
typedef void *esp_mqtt_client_handle_t;
#define MQTT_EVENT_CONNECTED 1
#define MQTT_EVENT_DISCONNECTED 2
#define MQTT_EVENT_ERROR 3
#define MQTT_TRANSPORT_OVER_TCP 1
typedef struct { int event_id; } esp_mqtt_event_t;
typedef esp_mqtt_event_t *esp_mqtt_event_handle_t;
typedef struct {
    const char *host,*username,*password,*client_id,*lwt_topic,*lwt_msg;
    uint32_t port;
    int transport,lwt_qos,lwt_retain,keepalive,reconnect_timeout_ms,buffer_size,out_buffer_size,task_prio,task_stack;
    bool disable_auto_reconnect;
    esp_err_t (*event_handle)(esp_mqtt_event_handle_t);
} esp_mqtt_client_config_t;
esp_mqtt_client_handle_t esp_mqtt_client_init(const esp_mqtt_client_config_t *config);
esp_err_t esp_mqtt_client_start(esp_mqtt_client_handle_t client);
esp_err_t esp_mqtt_client_stop(esp_mqtt_client_handle_t client);
esp_err_t esp_mqtt_client_destroy(esp_mqtt_client_handle_t client);
esp_err_t esp_mqtt_client_reconnect(esp_mqtt_client_handle_t client);
int esp_mqtt_client_publish(esp_mqtt_client_handle_t client, const char *topic, const char *data, int size, int qos, int retain);
