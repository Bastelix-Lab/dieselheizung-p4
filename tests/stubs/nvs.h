#pragma once
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"
typedef int nvs_handle_t;
#define NVS_READWRITE 1
#define NVS_READONLY 0
esp_err_t nvs_open(const char*, int, nvs_handle_t*);
esp_err_t nvs_get_blob(nvs_handle_t,const char*,void*,size_t*);
esp_err_t nvs_set_blob(nvs_handle_t,const char*,const void*,size_t);
esp_err_t nvs_get_i64(nvs_handle_t,const char*,int64_t*);
esp_err_t nvs_set_i64(nvs_handle_t,const char*,int64_t);
esp_err_t nvs_commit(nvs_handle_t);
void nvs_close(nvs_handle_t);

esp_err_t nvs_get_u8(nvs_handle_t,const char*,uint8_t*);
esp_err_t nvs_set_u8(nvs_handle_t,const char*,uint8_t);
esp_err_t nvs_get_u16(nvs_handle_t,const char*,uint16_t*);
esp_err_t nvs_set_u16(nvs_handle_t,const char*,uint16_t);
esp_err_t nvs_get_i16(nvs_handle_t,const char*,int16_t*);
esp_err_t nvs_set_i16(nvs_handle_t,const char*,int16_t);
esp_err_t nvs_get_str(nvs_handle_t,const char*,char*,size_t*);
esp_err_t nvs_set_str(nvs_handle_t,const char*,const char*);
esp_err_t nvs_erase_key(nvs_handle_t,const char*);
