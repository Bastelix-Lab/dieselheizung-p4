#pragma once
#include <stddef.h>
#include "esp_err.h"
typedef int nvs_handle;
#define NVS_READONLY 0
#define NVS_READWRITE 1
esp_err_t nvs_open(const char *space, int mode, nvs_handle *h);
esp_err_t nvs_get_blob(nvs_handle h, const char *key, void *out, size_t *size);
esp_err_t nvs_set_blob(nvs_handle h, const char *key, const void *in, size_t size);
esp_err_t nvs_commit(nvs_handle h);
void nvs_close(nvs_handle h);
