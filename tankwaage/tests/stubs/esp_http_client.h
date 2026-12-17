#pragma once
#include <stdbool.h>
#include "esp_err.h"
typedef void *esp_http_client_handle_t;
#define HTTP_EVENT_ON_DATA 4
typedef struct { int event_id; void *data; int data_len; void *user_data; } esp_http_client_event_t;
typedef struct {
    const char *url;
    int method;
    int timeout_ms;
    bool disable_auto_redirect;
    int buffer_size,buffer_size_tx;
    esp_err_t (*event_handler)(esp_http_client_event_t *);
    void *user_data;
} esp_http_client_config_t;
#define HTTP_METHOD_GET 0
#define HTTP_METHOD_POST 1
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *config);
esp_err_t esp_http_client_set_header(esp_http_client_handle_t client,const char *key,const char *value);
esp_err_t esp_http_client_set_post_field(esp_http_client_handle_t client,const char *data,int size);
esp_err_t esp_http_client_perform(esp_http_client_handle_t client);
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t client);
int esp_http_client_get_status_code(esp_http_client_handle_t client);
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t client);
