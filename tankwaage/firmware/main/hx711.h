#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
esp_err_t tw_hx711_init(void);
bool tw_hx711_ready(void);
bool tw_hx711_read(int32_t *raw);
