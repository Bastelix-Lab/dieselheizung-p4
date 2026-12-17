#pragma once
#include <stddef.h>
#include "esp_err.h"
typedef void *httpd_handle_t;
typedef struct { size_t content_len,read; const char *body,*key,*type; } httpd_req_t;
typedef struct { unsigned stack_size,max_open_sockets,max_uri_handlers,recv_wait_timeout,send_wait_timeout; } httpd_config_t;
#define HTTPD_DEFAULT_CONFIG() {0}
#ifndef HTTP_GET
#define HTTP_GET 0
#define HTTP_POST 1
#endif
typedef struct { const char *uri;int method;esp_err_t (*handler)(httpd_req_t *); } httpd_uri_t;
size_t httpd_req_get_hdr_value_len(httpd_req_t *r,const char *key);
esp_err_t httpd_req_get_hdr_value_str(httpd_req_t *r,const char *key,char *out,size_t size);
esp_err_t httpd_resp_set_status(httpd_req_t *r,const char *status);
esp_err_t httpd_resp_set_type(httpd_req_t *r,const char *type);
esp_err_t httpd_resp_set_hdr(httpd_req_t *r,const char *key,const char *value);
esp_err_t httpd_resp_send(httpd_req_t *r,const char *body,size_t size);
int httpd_req_recv(httpd_req_t *r,char *out,size_t size);
esp_err_t httpd_start(httpd_handle_t *out,const httpd_config_t *config);
esp_err_t httpd_stop(httpd_handle_t server);
esp_err_t httpd_register_uri_handler(httpd_handle_t server,const httpd_uri_t *handler);
