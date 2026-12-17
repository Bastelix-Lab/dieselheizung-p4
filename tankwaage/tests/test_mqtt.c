#include <assert.h>
#include <math.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include "scale_config.h"
#include "mqtt_core.h"
#include "mqtt_client.h"

static tw_mqtt_config_t config;
static tw_sample_t sample;
static tw_link_t network={.wifi=true};
static int64_t now_us=20000000;
static esp_mqtt_client_config_t client_config;
static unsigned publications,starts,stops,destroys,creates,step;
static char last_state[256],last_weight_avail[16],last_status[16];
static unsigned state_publications;
static bool lose_sensor_in_publish,publish_failed;
static bool client_task_alive;
static jmp_buf done;

void tw_config_mqtt_get(tw_mqtt_config_t *out,char name[24]) { *out=config;strcpy(name,"Tankwaage"); }
bool tw_config_mqtt_enabled(void) { return config.enabled; }
void tw_link_get(tw_link_t *out) { *out=network; }
const char *tw_node_id(void) { return "aabbccddeeff"; }
tw_sample_t tw_measure_get(void) { return sample; }
int64_t esp_timer_get_time(void) { return now_us; }
int xTaskCreate(void (*entry)(void *),const char *name,unsigned stack,void *ctx,unsigned priority,void *handle) {
    (void)entry;(void)name;(void)ctx;(void)priority;(void)handle;assert(stack==5120);creates++;return pdPASS;
}
esp_mqtt_client_handle_t esp_mqtt_client_init(const esp_mqtt_client_config_t *c) {
    assert(!strcmp(c->host,"192.0.2.30")&&c->port==1883);
    assert(!strcmp(c->client_id,"bastelix_tankwaage_aabbccddeeff"));
    assert(!strcmp(c->lwt_msg,"offline")&&c->lwt_qos==1&&c->lwt_retain==1&&strstr(c->lwt_topic,"/status"));
    assert(c->keepalive==20&&c->task_stack==4096&&c->out_buffer_size==1280&&c->disable_auto_reconnect);
    client_config=*c;return &client_config;
}
esp_err_t esp_mqtt_client_start(esp_mqtt_client_handle_t c) {
    (void)c;starts++;client_task_alive=true;esp_mqtt_event_t e={MQTT_EVENT_CONNECTED};client_config.event_handle(&e);return ESP_OK;
}
esp_err_t esp_mqtt_client_stop(esp_mqtt_client_handle_t c) { (void)c;stops++;bool running=client_task_alive;client_task_alive=false;return running ? ESP_OK : ESP_FAIL; }
esp_err_t esp_mqtt_client_destroy(esp_mqtt_client_handle_t c) { (void)c;destroys++;return ESP_OK; }
esp_err_t esp_mqtt_client_reconnect(esp_mqtt_client_handle_t c) { (void)c;assert(false);return ESP_FAIL; }
int esp_mqtt_client_publish(esp_mqtt_client_handle_t c,const char *topic,const char *body,int size,int qos,int retain) {
    (void)c;assert(qos==0&&size==0);publications++;
    if (strstr(topic,"/config")) {
        assert(retain&&strstr(body,"\"manufacturer\":\"Bastelix-Lab\"")&&strstr(body,"\"sw_version\":\"test-mqtt\""));
        assert(!strstr(body,"BrokerSecret"));
    } else if(strstr(topic,"/state")) {
        assert(!retain&&strlen(body)<sizeof(last_state));strcpy(last_state,body);state_publications++;
        if(lose_sensor_in_publish) { sample.valid=false;sample.raw_ready=false;lose_sensor_in_publish=false; }
    } else if(strstr(topic,"/availability")) { assert(retain);strcpy(last_weight_avail,body); }
    else if(strstr(topic,"/status")) { assert(retain);strcpy(last_status,body); }
    else assert(false);
    return publish_failed ? -1 : 0;
}

#include "../firmware/main/scale_mqtt.c"

void vTaskDelay(uint32_t ticks) {
    assert(ticks==1000);step++;now_us+=1000000;
    if(step==1) {
        assert(starts==1&&state_publications==1&&strstr(last_state,"8.671")&&!strcmp(last_weight_avail,"online"));
        sample.valid=false;sample.raw_ready=false;
    } else if(step==2) {
        assert(state_publications==2&&strstr(last_state,"\"gewicht_kg\":null")&&!strcmp(last_weight_avail,"offline"));
        esp_mqtt_event_t e={MQTT_EVENT_DISCONNECTED};event(&e);client_task_alive=false; // SDK disable_auto_reconnect ends in UNKNOWN.
    } else if(step==3) {
        assert(state_publications==2); // No offline queue and no cached weight publications.
        sample.valid=true;sample.raw_ready=true;sample.gross_kg=7.123;
        now_us+=10000000;lose_sensor_in_publish=true; // Only new init/start can recover UNKNOWN.
    } else if(step==4) {
        assert(state_publications==4&&strstr(last_state,"\"gewicht_kg\":null")&&!strcmp(last_weight_avail,"offline"));
        network.heater_ap=true;
    } else if(step==5) {
        assert(stops==2&&destroys==2&&!strcmp(last_status,"offline")&&!strcmp(last_weight_avail,"offline"));
        assert(starts==2);network.heater_ap=false;now_us+=10000000;
    } else if(step==6) {
        assert(starts==3&&s_connected);config.enabled=false;
    } else if(step==7) {
        assert(stops==3&&destroys==3&&!strcmp(last_status,"offline"));
        longjmp(done,1);
    }
}
int main(void) {
    config=(tw_mqtt_config_t){.port=1883};
    strcpy(config.host,"192.0.2.30");strcpy(config.discovery_prefix,"homeassistant");strcpy(config.password,"BrokerSecret");
    tw_mqtt_start_if_enabled();assert(!creates); // Unconfigured/disabled means no MQTT task.
    config.enabled=true;tw_mqtt_start_if_enabled();assert(creates==1);s_last_attempt=0;
    sample=(tw_sample_t){.valid=true,.calibrated=true,.raw_ready=true,.gross_kg=8.671,.raw=299441};
    if(!setjmp(done))worker(NULL);
    assert(publications>8&&!s_connected);
    char body[1024],topic[128];
    for(unsigned entity=0;entity<2;entity++) {
        int n=tw_mqtt_discovery(body,sizeof(body),topic,sizeof(topic),(tw_mqtt_entity_t)entity,"homeassistant","aabbccddeeff","Tank \"oben\"","test-mqtt");
        assert(n>0&&n<1024&&strstr(body,"Tank \\\"oben\\\""));
        puts(body); // Parsed as JSON by the shell test harness.
    }
    assert(tw_mqtt_discovery(body,10,topic,sizeof(topic),TW_MQTT_WEIGHT,"homeassistant","aabbccddeeff","Tank","test")<0);
    sample.valid=true;sample.calibrated=true;sample.gross_kg=NAN;tw_mqtt_payload(body,sizeof(body),&sample);assert(strstr(body,"null"));
    sample.gross_kg=2;sample.calibrated=false;tw_mqtt_payload(body,sizeof(body),&sample);assert(strstr(body,"\"gueltig\":false"));
    s_connected=false;unsigned n=publications;assert(!publish(NULL,"x","x",false)&&publications==n);
    puts("OK: optional MQTT worker, HA metadata, independent publishing, fresh/null values, disconnected gate, sensor-fault availability, graceful stop");
    return 0;
}
