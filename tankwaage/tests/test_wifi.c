#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "scale_config.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "tcpip_adapter.h"
#include "lwip/inet.h"

static tw_config_t config;
static tw_link_t link;
static tcpip_adapter_ip_info_t actual_ip;
static wifi_ap_record_t actual_ap;
static wifi_config_t applied;
static int64_t now_us;
static unsigned connects,set_calls,ap_set_calls;
static bool fail_set,associated;

size_t strlcpy(char *d,const char *s,size_t n){size_t len=strlen(s);if(n){size_t c=len<n-1?len:n-1;memcpy(d,s,c);d[c]=0;}return len;}
void tw_config_get(tw_config_t *out){*out=config;}
void tw_identity_init(void){}
const char *tw_ap_ssid(void){return "Tankwaage-test";}
const char *tw_admin_key(void){return "0123456789abcdef0123456789abcdef";}
void tw_link_get(tw_link_t *out){*out=link;}
void tw_link_network(bool up,const char *ip){link.wifi=up;strlcpy(link.ip,ip?ip:"",sizeof(link.ip));if(!up)link.gateway[0]=0;}
void tw_link_route(bool fallback,const char *gateway){link.heater_ap=fallback;strlcpy(link.gateway,gateway?gateway:"",sizeof(link.gateway));}
int64_t esp_timer_get_time(void){return now_us;}
void tcpip_adapter_init(void){}
esp_err_t tcpip_adapter_dhcps_stop(int interface){assert(interface==TCPIP_ADAPTER_IF_AP);return ESP_OK;}
esp_err_t tcpip_adapter_dhcps_start(int interface){assert(interface==TCPIP_ADAPTER_IF_AP);return ESP_OK;}
esp_err_t tcpip_adapter_set_ip_info(int interface,const tcpip_adapter_ip_info_t *ip){assert(interface==TCPIP_ADAPTER_IF_AP);assert(ntohl(ip->ip.addr)==0xc0a80701);return ESP_OK;}
esp_err_t tcpip_adapter_get_ip_info(int interface,tcpip_adapter_ip_info_t *ip){assert(interface==TCPIP_ADAPTER_IF_STA);*ip=actual_ip;return ESP_OK;}
esp_err_t esp_event_loop_create_default(void){return ESP_OK;}
esp_err_t esp_event_handler_register(esp_event_base_t base,int32_t id,void (*cb)(void *,esp_event_base_t,int32_t,void *),void *arg){assert((base==IP_EVENT||base==WIFI_EVENT)&&id==ESP_EVENT_ANY_ID&&cb);(void)arg;return ESP_OK;}
esp_err_t esp_wifi_init(const wifi_init_config_t *c){(void)c;return ESP_OK;}
esp_err_t esp_wifi_set_storage(int mode){assert(mode==WIFI_STORAGE_RAM);return ESP_OK;}
esp_err_t esp_wifi_set_mode(int mode){assert(mode==WIFI_MODE_APSTA);return ESP_OK;}
esp_err_t esp_wifi_set_config(int interface,const wifi_config_t *c){
    if(interface==ESP_IF_WIFI_AP){ap_set_calls++;return ESP_OK;}
    set_calls++;if(fail_set)return ESP_FAIL;applied=*c;return ESP_OK;
}
esp_err_t esp_wifi_start(void){return ESP_OK;}
esp_err_t esp_wifi_set_ps(int mode){assert(mode==WIFI_PS_NONE);return ESP_OK;}
esp_err_t esp_wifi_connect(void){connects++;return ESP_OK;}
esp_err_t esp_wifi_disconnect(void){associated=false;memset(&actual_ip,0,sizeof(actual_ip));return ESP_OK;}
esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t *ap){if(!associated)return ESP_FAIL;*ap=actual_ap;return ESP_OK;}

#include "../firmware/main/wifi_manager.c"

static void got(const char *ssid,unsigned third){
    associated=true;strlcpy((char*)actual_ap.ssid,ssid,sizeof(actual_ap.ssid));
    IP4_ADDR(&actual_ip.ip,192,168,third,33);IP4_ADDR(&actual_ip.gw,192,168,third,1);
    ip_event_got_ip_t e={.ip_info=actual_ip};event(NULL,IP_EVENT,IP_EVENT_STA_GOT_IP,&e);
}
int main(void){
    strcpy(config.ssid,"HomeWiFi");strcpy(config.password,"HomePassword");
    fail_set=true;tw_wifi_start();assert(ap_set_calls==1&&set_calls==1&&!connects);
    fail_set=false;now_us=1000000;tw_wifi_poll();assert(!connects);
    now_us=6000000;tw_wifi_poll();assert(connects==1&&set_calls==2&&!strcmp((char*)applied.sta.ssid,"HomeWiFi"));
    got("HomeWiFi",10);assert(link.wifi&&!link.heater_ap&&!strcmp(link.gateway,"192.168.10.1"));
    now_us=7000000;tw_wifi_poll();assert(connects==1); // P4 presence never changes home selection.
    actual_ip.ip.addr=actual_ip.gw.addr=0;event(NULL,IP_EVENT,IP_EVENT_STA_LOST_IP,NULL);assert(!link.wifi);
    now_us=8000000;tw_wifi_poll();
    now_us=38000000;fail_set=true;tw_wifi_poll();assert(link.heater_ap&&!link.wifi&&connects==1);
    fail_set=false;now_us=39000000;tw_wifi_poll();now_us=44000000;tw_wifi_poll();
    assert(connects==2&&!strcmp((char*)applied.sta.ssid,"Dieselheizung")); // Retry reapplies failed target.
    assert(!strcmp((char*)applied.sta.password,"own-hotspot-key")); // Build setting, not the factory default.
    got("HomeWiFi",10);assert(!link.wifi); // Late old-SSID GOT_IP cannot restore old route.
    got("Dieselheizung",4);assert(link.wifi&&link.heater_ap&&!strcmp(link.gateway,"192.168.4.1"));
    wifi_event_sta_disconnected_t old={.ssid_len=8};memcpy(old.ssid,"HomeWiFi",8);
    event(NULL,WIFI_EVENT,WIFI_EVENT_STA_DISCONNECTED,&old);assert(link.wifi); // Late old disconnect ignored.
    ip_event_got_ip_t stale={0};IP4_ADDR(&stale.ip_info.ip,192,168,10,33);IP4_ADDR(&stale.ip_info.gw,192,168,10,1);
    event(NULL,IP_EVENT,IP_EVENT_STA_GOT_IP,&stale);assert(!strcmp(link.gateway,"192.168.4.1"));
    now_us=338000000;tw_wifi_poll();assert(!link.wifi&&!link.heater_ap&&!strcmp((char*)applied.sta.ssid,"HomeWiFi"));
    got("HomeWiFi",10);assert(link.wifi&&!link.heater_ap);
    puts("OK: real WiFi manager profile failures/retries, persistent setup AP, home priority, current gateway, stale events, lost IP and home recovery");
    return 0;
}
