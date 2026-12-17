#include "wifi_manager.h"
#include "network_core.h"
#include "scale_config.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "esp_event.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "tcpip_adapter.h"
#include "freertos/task.h"
#include "lwip/inet.h"

#if defined(__has_include) && !defined(TW_TEST_DEFAULTS) && !defined(TW_IGNORE_DEVICE_CONFIG)
#if __has_include("device_config.h")
#include "device_config.h"
#endif
#endif
/* Must match APP_AP_PASS of the P4 firmware. Set it in device_config.h. */
#ifndef TW_HEATER_AP_PASSWORD
#define TW_HEATER_AP_PASSWORD "heizung12"
#endif
_Static_assert(sizeof(TW_HEATER_AP_PASSWORD)-1>=8 && sizeof(TW_HEATER_AP_PASSWORD)-1<=63,
               "WPA2 needs a password of 8 to 63 characters");

static const char *TAG="tank_wifi";
static const char HEATER_SSID[]="Dieselheizung";
static tw_network_t s_network;
static wifi_config_t s_home;
static size_t s_home_len;
static atomic_int s_mode;
static atomic_bool s_failed,s_switching;

static bool target_matches(const uint8_t *ssid,size_t length) {
    const tw_net_mode_t mode=(tw_net_mode_t)atomic_load(&s_mode);
    if(mode==TW_NET_HEATER)return length==sizeof(HEATER_SSID)-1&&!memcmp(ssid,HEATER_SSID,length);
    return mode==TW_NET_HOME&&length==s_home_len&&!memcmp(ssid,s_home.sta.ssid,length);
}
static void event(void *unused,esp_event_base_t base,int32_t id,void *data) {
    (void)unused;
    if(base==WIFI_EVENT&&id==WIFI_EVENT_STA_DISCONNECTED){
        if(s_switching)return;
        const wifi_event_sta_disconnected_t *e=data;
        // Disconnection from the old SSID can arrive after switching targets.
        if(e->ssid_len&&!target_matches(e->ssid,e->ssid_len))return;
        wifi_ap_record_t ap;
        if(esp_wifi_sta_get_ap_info(&ap)==ESP_OK&&target_matches(ap.ssid,strnlen((const char*)ap.ssid,sizeof(ap.ssid))))return;
        tw_link_network(false,NULL);s_failed=true;
    }else if(base==IP_EVENT&&id==IP_EVENT_STA_LOST_IP){
        tcpip_adapter_ip_info_t current;
        if(tcpip_adapter_get_ip_info(TCPIP_ADAPTER_IF_STA,&current)==ESP_OK&&current.ip.addr)return;
        tw_link_network(false,NULL);s_failed=true;
    }else if(base==IP_EVENT&&id==IP_EVENT_STA_GOT_IP){
        wifi_ap_record_t ap;
        if(esp_wifi_sta_get_ap_info(&ap)!=ESP_OK||!target_matches(ap.ssid,strnlen((const char*)ap.ssid,sizeof(ap.ssid))))return;
        const ip_event_got_ip_t *e=data;
        tcpip_adapter_ip_info_t current;
        if(tcpip_adapter_get_ip_info(TCPIP_ADAPTER_IF_STA,&current)!=ESP_OK || !current.ip.addr || !current.gw.addr ||
            current.ip.addr!=e->ip_info.ip.addr || current.gw.addr!=e->ip_info.gw.addr)return;
        char ip[16],gateway[16];
        snprintf(ip,sizeof(ip),IPSTR,IP2STR(&current.ip));
        snprintf(gateway,sizeof(gateway),IPSTR,IP2STR(&current.gw));
        tw_link_route(atomic_load(&s_mode)==TW_NET_HEATER,gateway);
        tw_link_network(true,ip);
        ESP_LOGI(TAG,"WLAN connected (%s)",atomic_load(&s_mode)==TW_NET_HEATER ? "P4 hotspot fallback" : "configured WLAN");
    }
}
static int hex(char c) { return c<='9' ? c-'0' : (c>='a' ? c-'a'+10 : c-'A'+10); }
void tw_wifi_start(void) {
    tcpip_adapter_init();ESP_ERROR_CHECK(esp_event_loop_create_default());
    wifi_init_config_t init=WIFI_INIT_CONFIG_DEFAULT();ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));tw_identity_init();
    tw_config_t c;tw_config_get(&c);s_home_len=strlen(c.ssid);
    memcpy(s_home.sta.ssid,c.ssid,s_home_len);memcpy(s_home.sta.password,c.password,strlen(c.password));
    s_home.sta.scan_method=WIFI_ALL_CHANNEL_SCAN;
    if(*c.bssid){s_home.sta.bssid_set=true;for(unsigned i=0;i<6;i++)s_home.sta.bssid[i]=(uint8_t)(hex(c.bssid[i*2])*16+hex(c.bssid[i*2+1]));}
    tw_network_init(&s_network,s_home_len!=0);
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT,ESP_EVENT_ANY_ID,event,NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT,ESP_EVENT_ANY_ID,event,NULL));
    wifi_config_t ap={0};strlcpy((char*)ap.ap.ssid,tw_ap_ssid(),sizeof(ap.ap.ssid));ap.ap.ssid_len=strlen(tw_ap_ssid());
    strlcpy((char*)ap.ap.password,tw_admin_key(),sizeof(ap.ap.password));
    ap.ap.channel=1;ap.ap.max_connection=2;ap.ap.authmode=WIFI_AUTH_WPA2_PSK;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));ESP_ERROR_CHECK(esp_wifi_set_config(ESP_IF_WIFI_AP,&ap));
    tcpip_adapter_ip_info_t ip={0};
    IP4_ADDR(&ip.ip,192,168,7,1);IP4_ADDR(&ip.gw,192,168,7,1);IP4_ADDR(&ip.netmask,255,255,255,0);
    ESP_ERROR_CHECK(tcpip_adapter_dhcps_stop(TCPIP_ADAPTER_IF_AP));
    ESP_ERROR_CHECK(tcpip_adapter_set_ip_info(TCPIP_ADAPTER_IF_AP,&ip));
    ESP_ERROR_CHECK(tcpip_adapter_dhcps_start(TCPIP_ADAPTER_IF_AP));
    ESP_ERROR_CHECK(esp_wifi_start());ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
    ESP_LOGI(TAG,"Setup SSID: %s ; http://192.168.7.1",tw_ap_ssid());
    ESP_LOGI(TAG,"Setup key (AP password + configuration): %s",tw_admin_key());
    tw_wifi_poll();
}
void tw_wifi_poll(void) {
    tw_link_t link;tw_link_get(&link);
    taskENTER_CRITICAL();bool failed=atomic_load(&s_failed);atomic_store(&s_failed,false);taskEXIT_CRITICAL();
    const tw_net_action_t action=tw_network_step(&s_network,esp_timer_get_time(),link.wifi,failed);
    if(action==TW_NET_IDLE)return;
    s_switching=true;tw_link_network(false,NULL);
    atomic_store(&s_mode,s_network.mode);tw_link_route(s_network.mode==TW_NET_HEATER,NULL);
    esp_wifi_disconnect();
    wifi_config_t target=s_home;
    if(s_network.mode==TW_NET_HEATER){
        memset(&target,0,sizeof(target));strcpy((char*)target.sta.ssid,HEATER_SSID);strcpy((char*)target.sta.password,TW_HEATER_AP_PASSWORD);
        target.sta.scan_method=WIFI_ALL_CHANNEL_SCAN;
    }
    // Retry must reapply the desired profile after a previous SDK failure.
    // Connecting with an old profile would never satisfy target_matches().
    if(esp_wifi_set_config(ESP_IF_WIFI_STA,&target)!=ESP_OK)s_failed=true;
    else if(esp_wifi_connect()!=ESP_OK)s_failed=true;
    s_switching=false;
}
