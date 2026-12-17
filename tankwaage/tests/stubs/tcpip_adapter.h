#pragma once
#include <stdint.h>
#include "esp_err.h"
typedef struct { uint32_t addr; } ip4_addr_t;
typedef struct { ip4_addr_t ip,gw,netmask; } tcpip_adapter_ip_info_t;
#define TCPIP_ADAPTER_IF_AP 1
#define TCPIP_ADAPTER_IF_STA 0
void tcpip_adapter_init(void);
esp_err_t tcpip_adapter_dhcps_stop(int interface);
esp_err_t tcpip_adapter_dhcps_start(int interface);
esp_err_t tcpip_adapter_set_ip_info(int interface,const tcpip_adapter_ip_info_t *ip);
esp_err_t tcpip_adapter_get_ip_info(int interface,tcpip_adapter_ip_info_t *ip);
