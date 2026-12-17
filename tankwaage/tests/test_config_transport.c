#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "scale_config.h"
#include "esp_http_client.h"
#include "nvs.h"
#include "esp_http_server.h"

static unsigned char blob[1024];
static size_t blob_size;
static unsigned writes;
static bool fail_commit;
static int64_t now_us = 1;
static esp_http_client_config_t http;
static char last_body[256];
static char last_url[224];
static unsigned requests,posts;
static const char *response_id = "abcdef";
static bool selected = true, ack_ok = true, complete = true, corrupt = false, huge = false;
static bool change_config_in_get, lose_sensor_in_get;
static bool change_route_in_get;
static int http_status = 200;
static char web_status[40],web_body[2048];
static unsigned ota_calls, factory_calls;
static bool ota_busy_test, web_alloc_fail;
esp_err_t tw_ota_handle(httpd_req_t *r) {(void)r;ota_calls++;return ESP_OK;}
esp_err_t tw_ota_factory(httpd_req_t *r) {(void)r;factory_calls++;return ESP_OK;}
void tw_ota_poll(void) {}
bool tw_ota_busy(void) {return ota_busy_test;}
const char *tw_ota_identity(void) {return "test-ota-identity";}
const char *tw_ota_running_label(void) {return "factory";}
size_t tw_ota_max_size(void) {return 0xeffff;}

size_t strlcpy(char *d, const char *s, size_t n) {
    size_t size = strlen(s);
    if (n) { size_t c = size < n-1 ? size : n-1; memcpy(d,s,c); d[c]=0; }
    return size;
}
uint32_t esp_random(void) { static uint32_t counter = 0x12345678; return counter += 0x12345; }
uint32_t esp_get_free_heap_size(void) { return 30000; }
void esp_restart(void) { abort(); }
bool tw_mqtt_connected(void) { return false; }
int xTaskCreate(void (*entry)(void *),const char *name,unsigned stack,void *context,unsigned priority,void *handle) {
    (void)entry;(void)name;(void)stack;(void)context;(void)priority;(void)handle;return pdPASS;
}
int64_t esp_timer_get_time(void) { return now_us; }
esp_err_t esp_wifi_get_mac(int interface, uint8_t *mac) {
    (void)interface; const uint8_t id[]={0xaa,0xbb,0xcc,0xdd,0xee,0xff}; memcpy(mac,id,6); return ESP_OK;
}
esp_err_t nvs_open(const char *space, int mode, nvs_handle *h) {
    assert(!strcmp(space,"tankwaage")); (void)mode; *h=1; return ESP_OK;
}
esp_err_t nvs_get_blob(nvs_handle h,const char *key,void *out,size_t *size) {
    (void)h; assert(!strcmp(key,"config"));
    if (!blob_size) return ESP_ERR_NVS_NOT_FOUND;
    if (!out) { *size = blob_size; return ESP_OK; }
    if (*size < blob_size) return ESP_FAIL;
    memcpy(out,blob,blob_size); *size=blob_size; return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle h,const char *key,const void *in,size_t size) {
    (void)h; assert(!strcmp(key,"config")&&size<=sizeof(blob)); writes++;
    // Simulate NVS atomic commit: a failed commit retains the previous blob.
    if (!fail_commit) { memcpy(blob,in,size); blob_size=size; }
    return ESP_OK;
}
esp_err_t nvs_commit(nvs_handle h) { (void)h; return fail_commit ? ESP_FAIL : ESP_OK; }
void nvs_close(nvs_handle h) { (void)h; }
esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *c) {
    assert(c->disable_auto_redirect&&c->timeout_ms<=5000&&c->buffer_size==512); http=*c; requests++;
    strlcpy(last_url,c->url,sizeof(last_url));
    if (c->method == HTTP_METHOD_GET) assert(strstr(c->url,"/api/tankwaage?id=aabbccddeeff&name="));
    else { assert(strstr(c->url,"/api/tankwaage")&&!strchr(c->url,'?')); posts++; }
    return &http;
}
esp_err_t esp_http_client_set_header(esp_http_client_handle_t c,const char *k,const char *v) {
    (void)c;(void)k;(void)v;return ESP_OK;
}
esp_err_t esp_http_client_set_post_field(esp_http_client_handle_t c,const char *s,int n) {
    (void)c; assert(n>0&&n<256);memcpy(last_body,s,(size_t)n+1);return ESP_OK;
}
esp_err_t esp_http_client_perform(esp_http_client_handle_t c) {
    (void)c; char body[300];
    if (huge) { memset(body,' ',sizeof(body)); body[sizeof(body)-1]=0; }
    else if (corrupt) strcpy(body,"<html>not json</html>");
    else snprintf(body,sizeof(body),"{\"ok\":%s,\"p4_id\":\"%s\",\"ausgewaehlt\":%s,\"uebernommen\":%s,\"intervall_s\":10}",ack_ok?"true":"false",response_id,selected?"true":"false",http.method==HTTP_METHOD_POST?"true":"false");
    // Deliberately exercise fragmented TCP/chunk callbacks.
    for (size_t offset=0;offset<strlen(body);) {
        size_t n=strlen(body)-offset;
        if(n>7)n=7;
        esp_http_client_event_t event={HTTP_EVENT_ON_DATA,body+offset,(int)n,http.user_data};
        if(http.event_handler(&event)!=ESP_OK)return ESP_FAIL;
        offset+=n;
    }
    if (http.method==HTTP_METHOD_GET&&lose_sensor_in_get) tw_measure_fault();
    if (http.method==HTTP_METHOD_GET&&change_route_in_get) tw_link_route(false,"192.0.2.1");
    if (http.method==HTTP_METHOD_GET&&change_config_in_get) {
        tw_config_t next;tw_config_get(&next);strcpy(next.p4_id,"012345");
        assert(tw_config_save(&next,next.revision)==ESP_OK);
    }
    return ESP_OK;
}
bool esp_http_client_is_complete_data_received(esp_http_client_handle_t c) { (void)c;return complete; }
int esp_http_client_get_status_code(esp_http_client_handle_t c) { (void)c;return http_status; }
esp_err_t esp_http_client_cleanup(esp_http_client_handle_t c) { (void)c;return ESP_OK; }

static const char *header(httpd_req_t *r,const char *key) { return !strcmp(key,"X-Setup-Key") ? r->key : r->type; }
size_t httpd_req_get_hdr_value_len(httpd_req_t *r,const char *key) { const char *v=header(r,key);return v ? strlen(v) : 0; }
esp_err_t httpd_req_get_hdr_value_str(httpd_req_t *r,const char *key,char *out,size_t size) {
    const char *v=header(r,key);if(!v||strlen(v)>=size)return ESP_FAIL;strcpy(out,v);return ESP_OK;
}
esp_err_t httpd_resp_set_status(httpd_req_t *r,const char *s) { (void)r;strlcpy(web_status,s,sizeof(web_status));return ESP_OK; }
esp_err_t httpd_resp_set_type(httpd_req_t *r,const char *s) { (void)r;(void)s;return ESP_OK; }
esp_err_t httpd_resp_set_hdr(httpd_req_t *r,const char *key,const char *value) { (void)r;(void)key;(void)value;return ESP_OK; }
esp_err_t httpd_resp_send(httpd_req_t *r,const char *body,size_t size) { (void)r;assert(size<sizeof(web_body));memcpy(web_body,body,size);web_body[size]=0;return ESP_OK; }
int httpd_req_recv(httpd_req_t *r,char *out,size_t size) {
    size_t n=r->content_len-r->read;if(n>size)n=size;if(n>7)n=7;
    memcpy(out,r->body+r->read,n);r->read+=n;return (int)n;
}
esp_err_t httpd_start(httpd_handle_t *out,const httpd_config_t *c) { assert(c->stack_size>=5120&&c->max_uri_handlers==8);*out=(void*)1;return ESP_OK; }
esp_err_t httpd_stop(httpd_handle_t server) { (void)server;return ESP_OK; }
esp_err_t httpd_register_uri_handler(httpd_handle_t server,const httpd_uri_t *handler) { (void)server;assert(handler->uri&&handler->handler);return ESP_OK; }
const unsigned char setup_start[] asm("_binary_setup_html_start")={0};
const unsigned char setup_end[] asm("_binary_setup_html_end")={0};

// Include production transport to test its actual GET-before-POST decision.
#include "../firmware/main/transport.c"
static void *web_malloc(size_t size) {return web_alloc_fail?NULL:malloc(size);}
#define malloc web_malloc
#include "../firmware/main/web.c"
#undef malloc

static tw_config_t configure(void) {
    tw_config_t c;tw_config_get(&c);
    strcpy(c.ssid,"MyNetwork");strcpy(c.password,"testpass123");strcpy(c.host,"192.0.2.10");strcpy(c.p4_id,"abcdef");
    c.cal=(tw_calibration_t){true,100000,23000};
    assert(tw_config_save(&c,c.revision)==ESP_OK);return c;
}
static void valid_sample(void) {
    tw_measure_init();
    for(unsigned i=0;i<13;i++){now_us+=100000;tw_measure_push(299441,now_us);}
}
static void flags_reset(void) {
    response_id="abcdef"; selected=ack_ok=complete=true;
    corrupt=huge=change_config_in_get=lose_sensor_in_get=change_route_in_get=false;
    http_status=200; requests=posts=0;last_body[0]=0;
}
int main(void) {
    assert(tw_config_init()==ESP_OK&&writes==1);
    assert(tw_hex_id(tw_admin_key(),32));
    tw_config_t c;tw_config_get(&c);
    assert(!c.cal.known&&!*c.host&&!*c.ssid&&!*c.p4_id);
    unsigned n=writes;assert(tw_config_init()==ESP_OK&&writes==n);
    tw_identity_init();assert(!strcmp(tw_node_id(),"aabbccddeeff"));
    assert(!strcmp(tw_ap_ssid(),"Tankwaage-ddeeff"));
    c=configure();assert(tw_config_init()==ESP_OK);tw_config_get(&c);
    assert(c.cal.known&&c.cal.zero_raw==100000&&c.cal.counts_per_kg==23000);
    const uint32_t revision=c.revision;
    assert(tw_config_save(&c,revision-1)==ESP_ERR_INVALID_STATE);
    c.cal.counts_per_kg=0;assert(tw_config_save(&c,revision)==ESP_ERR_INVALID_ARG);
    tw_config_get(&c);strcpy(c.name,"New name");fail_commit=true;
    assert(tw_config_save(&c,c.revision)==ESP_FAIL);fail_commit=false;
    tw_config_get(&c);assert(strcmp(c.name,"New name")&&c.revision==revision);
    // A corrupt/foreign version must never import defaults or erase NVS.
    unsigned char saved[1024];memcpy(saved,blob,blob_size);blob[0]=99;n=writes;
    assert(tw_config_init()==ESP_ERR_INVALID_STATE&&writes==n);
    memcpy(blob,saved,blob_size);assert(tw_config_init()==ESP_OK);
    // Validate raw bool representations before loading potentially foreign NVS.
    struct layout { uint32_t version; tw_config_t config; char key[33]; };
    const size_t known_offset = offsetof(struct layout, config) + offsetof(tw_config_t, cal) + offsetof(tw_calibration_t, known);
    blob[known_offset]=2;n=writes;
    assert(tw_config_init()==ESP_ERR_INVALID_STATE&&writes==n);
    memcpy(blob,saved,blob_size);assert(tw_config_init()==ESP_OK);
    tw_config_get(&c);c.cal=(tw_calibration_t){0};
    assert(tw_config_save(&c,c.revision)==ESP_OK&&tw_config_init()==ESP_OK);
    tw_config_get(&c);assert(!c.cal.known); // Explicit invalidation survives reboot.
    // Exact old v1 schema: migration must preserve key, calibration, WiFi and
    // revision, and must NOT enable MQTT from a newly built device seed.
    struct legacy_config {
        char name[24],ssid[33],password[65],host[64],p4_id[7],bssid[13];
        tw_calibration_t cal;bool zero_captured;uint32_t revision;
    };
    struct legacy_record { uint32_t version;struct legacy_config config;char key[33]; } old={.version=1};
    strcpy(old.config.name,"Old tank");strcpy(old.config.ssid,"Old network");strcpy(old.config.password,"OldPass123");
    strcpy(old.config.host,"192.0.2.77");strcpy(old.config.p4_id,"abcdef");strcpy(old.config.bssid,"001122334455");
    old.config.cal=(tw_calibration_t){true,123456,-45678};old.config.revision=91;
    strcpy(old.key,tw_admin_key());
    memcpy(blob,&old,sizeof(old));blob_size=sizeof(old);n=writes;
    assert(tw_config_init()==ESP_OK&&writes==n+1);tw_config_get(&c);
    assert(c.revision==91&&!strcmp(c.name,"Old tank")&&!strcmp(c.ssid,"Old network")&&!strcmp(c.password,"OldPass123"));
    assert(!strcmp(c.bssid,"001122334455")&&c.cal.known&&c.cal.zero_raw==123456&&c.cal.counts_per_kg==-45678);
    assert(!strcmp(tw_admin_key(),old.key)&&!c.mqtt.enabled&&!*c.mqtt.host&&c.mqtt.port==1883&&!strcmp(c.mqtt.discovery_prefix,"homeassistant"));
    n=writes;assert(tw_config_init()==ESP_OK&&writes==n); // Migration writes once.
    tw_config_get(&c);c.mqtt.enabled=true;assert(!tw_config_valid(&c)); // Broker required only if enabled.
    strcpy(c.mqtt.host,"192.0.2.30");strcpy(c.mqtt.username,"ScaleUser");strcpy(c.mqtt.password,"BrokerSecret");
    assert(tw_config_save(&c,c.revision)==ESP_OK&&tw_config_init()==ESP_OK);tw_config_get(&c);
    assert(c.mqtt.enabled&&!strcmp(c.mqtt.password,"BrokerSecret")&&!strcmp(c.mqtt.username,"ScaleUser"));
    strcpy(c.mqtt.discovery_prefix,"homeassistant/#");assert(!tw_config_valid(&c));
    char value[40];
    assert(tw_form_value("name=Tank+oben%22%5C&x=1","name",value,sizeof(value))&&!strcmp(value,"Tank oben\"\\"));
    assert(tw_form_value("x=&name=","name",value,sizeof(value))&&!strcmp(value,""));
    assert(!tw_form_value("name=a&name=b","name",value,sizeof(value)));
    assert(!tw_form_value("name=%00","name",value,sizeof(value)));
    assert(!tw_form_value("name=%0a","name",value,sizeof(value)));
    assert(!tw_form_value("name=%1","name",value,sizeof(value)));
    assert(!tw_form_value("name=abcd","name",value,4));
    assert(!tw_form_value("x=1","name",value,sizeof(value)));

    c=configure();tw_link_network(true,"192.0.2.20");valid_sample();flags_reset();
    assert(send_once(&c)==10&&requests==2&&posts==1&&strstr(last_body,"8.671"));
    flags_reset();tw_link_route(true,"192.0.2.99");
    assert(send_once(&c)==10&&posts==1&&strstr(last_url,"http://192.0.2.99/api/tankwaage"));
    flags_reset();change_route_in_get=true;assert(send_once(&c)==1&&!posts);
    flags_reset();tw_link_route(false,NULL);
    flags_reset();response_id="012345";assert(send_once(&c)==30&&requests==1&&!posts);
    flags_reset();selected=false;assert(send_once(&c)==30&&requests==1&&!posts);
    flags_reset();complete=false;assert(send_once(&c)==30&&!posts);
    flags_reset();huge=true;assert(send_once(&c)==30&&!posts);
    flags_reset();corrupt=true;assert(send_once(&c)==30&&!posts);
    // Every redirect/error status is rejected, with no follow-up request and
    // no measurement POST. The separate real-SDK regression executes the
    // lower-level disabled-redirect guard that the original mock omitted.
    const int rejected_statuses[]={204,301,302,303,307,308,400,401,403,404,500,503};
    for(unsigned i=0;i<sizeof(rejected_statuses)/sizeof(*rejected_statuses);i++) {
        flags_reset();http_status=rejected_statuses[i];
        assert(send_once(&c)==30&&requests==1&&!posts);
    }
    flags_reset();lose_sensor_in_get=true;
    assert(send_once(&c)==10&&posts==1&&strstr(last_body,"\"gewicht_kg\":null")&&strstr(last_body,"\"gueltig\":false"));
    flags_reset();valid_sample();now_us+=TW_SAMPLE_MAX_AGE_US+1;
    assert(send_once(&c)==10&&posts==1&&strstr(last_body,"null"));
    flags_reset();change_config_in_get=true;assert(send_once(&c)==1&&!posts);
    flags_reset();tw_link_network(false,NULL);assert(send_once(&c)==10&&!requests&&!posts);
    httpd_req_t req={0};assert(status(&req)==ESP_OK&&!strcmp(web_status,"403 Forbidden"));
    req.key=tw_admin_key();assert(status(&req)==ESP_OK&&!strcmp(web_status,"200 OK"));
    assert(!strstr(web_body,"BrokerSecret")&&!strstr(web_body,tw_admin_key())&&strstr(web_body,"mqtt_password_set\":true"));
    web_alloc_fail=true;assert(status(&req)==ESP_OK&&!strcmp(web_status,"503 Service Unavailable"));web_alloc_fail=false;
    // Unauthorized uploads must not reach any erase/write or boot-selection API.
    req=(httpd_req_t){.body="firmware",.content_len=8,.type="application/octet-stream"};
    assert(ota_upload(&req)==ESP_FAIL&&!ota_calls&&!strcmp(web_status,"403 Forbidden"));
    req.key="00000000000000000000000000000000";
    assert(ota_upload(&req)==ESP_FAIL&&!ota_calls&&!strcmp(web_status,"403 Forbidden"));
    req.key=tw_admin_key();assert(ota_upload(&req)==ESP_OK&&ota_calls==1);
    req=(httpd_req_t){.body="confirm=1",.content_len=9,.type="application/x-www-form-urlencoded"};
    assert(ota_factory(&req)==ESP_FAIL&&!factory_calls&&!strcmp(web_status,"403 Forbidden"));
    req.key=tw_admin_key();req.body="confirm=0";req.read=0;
    assert(ota_factory(&req)==ESP_OK&&!factory_calls&&!strcmp(web_status,"400 Bad Request"));
    req.body="confirm=1";req.read=0;assert(ota_factory(&req)==ESP_OK&&factory_calls==1);
    ota_busy_test=true;req.read=0;
    assert(ota_factory(&req)==ESP_FAIL&&factory_calls==1&&!strcmp(web_status,"409 Conflict"));
    req.read=0;unsigned writes_before_ota=writes;
    assert(save_mqtt(&req)==ESP_OK&&writes==writes_before_ota&&!strcmp(web_status,"409 Conflict"));
    ota_busy_test=false;
    // Authenticated MQTT configuration preserves a blank password and rejects
    // stale revisions. Explicit clear is separate from leaving the field blank.
    char form_body[256];tw_config_get(&c);const uint32_t mqtt_rev=c.revision;
    snprintf(form_body,sizeof(form_body),"revision=%u&mqtt_enabled=1&mqtt_host=192.0.2.30&mqtt_port=1883&mqtt_user=HA&mqtt_password=&mqtt_prefix=homeassistant&clear_mqtt_password=0",(unsigned)mqtt_rev);
    req=(httpd_req_t){.key=tw_admin_key(),.type="application/x-www-form-urlencoded",.body=form_body,.content_len=strlen(form_body)};
    assert(save_mqtt(&req)==ESP_OK&&!strcmp(web_status,"200 OK"));tw_config_get(&c);assert(!strcmp(c.mqtt.password,"BrokerSecret"));
    req.read=0;assert(save_mqtt(&req)==ESP_OK&&!strcmp(web_status,"409 Conflict"));
    snprintf(form_body,sizeof(form_body),"revision=%u&mqtt_enabled=0&mqtt_host=&mqtt_port=1883&mqtt_user=&mqtt_password=&mqtt_prefix=homeassistant&clear_mqtt_password=1",(unsigned)c.revision);
    req.body=form_body;req.content_len=strlen(form_body);req.read=0;
    assert(save_mqtt(&req)==ESP_OK&&!strcmp(web_status,"200 OK"));tw_config_get(&c);assert(!c.mqtt.enabled&&!*c.mqtt.password);
    assert(tw_web_start()==ESP_OK);
    puts("OK: production NVS config/restore/revision/errors, strict setup forms, direct GET->P4 ID->selection->fresh POST, null sensor faults, bounded fragmented responses");
    return 0;
}
