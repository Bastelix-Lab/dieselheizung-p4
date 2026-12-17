#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "esp_http_server.h"

esp_err_t tw_ota_handle(httpd_req_t *request);
esp_err_t tw_ota_factory(httpd_req_t *request);
void tw_ota_poll(void);
bool tw_ota_busy(void);
const char *tw_ota_identity(void);
const char *tw_ota_running_label(void);
size_t tw_ota_max_size(void);
