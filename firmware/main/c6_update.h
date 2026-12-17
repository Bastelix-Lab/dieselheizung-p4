#pragma once

#include <stdbool.h>
#include "esp_http_server.h"

void c6_update_init(void);  // Read previous attempt only. Never performs an update.
bool c6_update_busy(void);
esp_err_t c6_update_status_get(httpd_req_t *req);
esp_err_t c6_update_post(httpd_req_t *req);
