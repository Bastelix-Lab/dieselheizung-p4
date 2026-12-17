#include "scale_mqtt.h"
#include "scale_config.h"
#include "mqtt_core.h"
#include <stdio.h>
#include <string.h>
#include <stdatomic.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include "mqtt_client.h"

#ifndef TW_FIRMWARE_VERSION
#define TW_FIRMWARE_VERSION "unknown"
#endif
static const char *TAG = "tank_mqtt";
static bool s_started;
static atomic_bool s_connected, s_announce;
static int64_t s_last_attempt;

bool tw_mqtt_connected(void) { return s_connected; }
static esp_err_t event(esp_mqtt_event_handle_t e) {
    if (e->event_id == MQTT_EVENT_CONNECTED) { s_connected = true; s_announce = true; }
    else if (e->event_id == MQTT_EVENT_DISCONNECTED || e->event_id == MQTT_EVENT_ERROR) s_connected = false;
    return ESP_OK;
}
static bool same_config(const tw_mqtt_config_t *a, const tw_mqtt_config_t *b) {
    return a->enabled == b->enabled && a->port == b->port && !strcmp(a->host,b->host) &&
        !strcmp(a->username,b->username) && !strcmp(a->password,b->password) && !strcmp(a->discovery_prefix,b->discovery_prefix);
}
static bool publish(esp_mqtt_client_handle_t client, const char *topic, const char *body, bool retain) {
    // QoS0 only: never enqueue historical scale values while disconnected.
    return s_connected && esp_mqtt_client_publish(client,topic,body,0,0,retain ? 1 : 0) >= 0;
}
static esp_mqtt_client_handle_t start_client(const tw_mqtt_config_t *m, const char *client_id, const char *status_topic) {
    const esp_mqtt_client_config_t config = {.host=m->host, .port=m->port,
        .username=*m->username ? m->username : NULL, .password=*m->password ? m->password : NULL,
        .client_id=client_id, .transport=MQTT_TRANSPORT_OVER_TCP, .event_handle=event,
        .lwt_topic=status_topic, .lwt_msg="offline", .lwt_qos=1, .lwt_retain=1,
        .disable_auto_reconnect=true,
        .keepalive=20, .reconnect_timeout_ms=10000, .buffer_size=512, .out_buffer_size=1280,
        .task_prio=3, .task_stack=4096};
    esp_mqtt_client_handle_t client=esp_mqtt_client_init(&config);
    if (client && esp_mqtt_client_start(client) != ESP_OK) { esp_mqtt_client_destroy(client); client=NULL; }
    return client;
}
static void worker(void *unused) {
    (void)unused;
    esp_mqtt_client_handle_t client=NULL;
    tw_mqtt_config_t active={0};
    char active_name[24]={0};
    char client_id[40], status_topic[64], weight_availability[64], state_topic[64];
    snprintf(client_id,sizeof(client_id),"bastelix_tankwaage_%s",tw_node_id());
    snprintf(status_topic,sizeof(status_topic),"bastelix/tankwaage/%s/status",tw_node_id());
    snprintf(weight_availability,sizeof(weight_availability),"bastelix/tankwaage/%s/availability",tw_node_id());
    snprintf(state_topic,sizeof(state_topic),"bastelix/tankwaage/%s/state",tw_node_id());
    int64_t last_state=0,last_discovery=0;
    bool last_valid=false,last_calibrated=false;
    for (;;) {
        tw_mqtt_config_t config;
        char name[24];
        tw_config_mqtt_get(&config,name);
        tw_link_t link;
        tw_link_get(&link);
        const bool home_network=link.wifi&&!link.heater_ap;
        const int64_t now=esp_timer_get_time();
        if (client && (!home_network || !same_config(&active,&config) ||
            (!s_connected && now-s_last_attempt >= INT64_C(10000000)))) {
            // Graceful MQTT stop sends DISCONNECT, so publish offline explicitly.
            publish(client,weight_availability,"offline",true);
            publish(client,status_topic,"offline",true);
            esp_mqtt_client_stop(client); esp_mqtt_client_destroy(client); client=NULL;
            s_connected=false; s_announce=false;
        }
        if (config.enabled && home_network && !client && now-s_last_attempt >= INT64_C(10000000)) {
            active=config; memcpy(active_name,name,sizeof(active_name)); s_last_attempt=now;
            client=start_client(&active,client_id,status_topic);
            if (!client) ESP_LOGW(TAG,"MQTT could not start; local sensing and P4 continue");
        }
        // SDK v3.4 terminates its task after a failure when automatic
        // reconnect is disabled. Recreate/start above; reconnect() alone
        // cannot restart that UNKNOWN state. No broker retry outside HOME.
        if (client && s_connected) {
            char body[1024], topic[128];
            bool announce=s_announce || strcmp(active_name,name) || now-last_discovery >= INT64_C(60000000);
            if (announce) {
                s_announce=false; memcpy(active_name,name,sizeof(active_name));
                bool good=true;
                for (unsigned entity=0;entity<2;entity++) {
                    int n=tw_mqtt_discovery(body,sizeof(body),topic,sizeof(topic),(tw_mqtt_entity_t)entity,
                        active.discovery_prefix,tw_node_id(),name,TW_FIRMWARE_VERSION);
                    if (n<0 || !publish(client,topic,body,true)) { good=false; break; }
                }
                if (good) last_discovery=now; else s_announce=true;
            }
            tw_sample_t sample=tw_measure_get();
            if (announce || sample.valid!=last_valid || sample.calibrated!=last_calibrated || now-last_state >= INT64_C(10000000)) {
                const int n=tw_mqtt_payload(body,sizeof(body),&sample);
                bool good=n>0 && (size_t)n<sizeof(body) && publish(client,state_topic,body,false);
                // A sensor may fail while the MQTT socket write waits. Recheck
                // before advertising that its weight is currently available.
                const tw_sample_t fresh=tw_measure_get();
                if (sample.valid && !fresh.valid) {
                    sample=fresh;
                    tw_mqtt_payload(body,sizeof(body),&sample);
                    good=publish(client,state_topic,body,false) && good;
                }
                good=publish(client,weight_availability,good && sample.valid ? "online" : "offline",true) && good;
                good=publish(client,status_topic,"online",true) && good;
                if (good) { last_state=now; last_valid=sample.valid; last_calibrated=sample.calibrated; }
            }
        }
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
void tw_mqtt_start_if_enabled(void) {
    if (s_started || !tw_config_mqtt_enabled()) return;
    const int64_t now=esp_timer_get_time();
    if (s_last_attempt && now-s_last_attempt < INT64_C(30000000)) return;
    s_last_attempt=now-INT64_C(10000000);
    if (xTaskCreate(worker,"tank_mqtt",5120,NULL,2,NULL)==pdPASS) s_started=true;
    else { s_last_attempt=now; ESP_LOGW(TAG,"No memory for optional MQTT; P4/sensor continue"); }
}
