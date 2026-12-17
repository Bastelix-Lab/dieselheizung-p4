"""Execute the complete production C6 updater against deterministic SDK mocks.

No firmware is installed and no physical device/network is accessed. The actual
module is compiled intact apart from replacing SDK includes with test doubles.
The SHA test double validates every fixture byte; cryptographic SHA itself is
an SDK dependency, not an algorithm reimplemented by this test.
"""
from pathlib import Path
import os
import re
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
idf = Path(os.environ.get("IDF_PATH", str(Path.home() / "esp/esp-idf-5.5")))
cjson = idf / "components/json/cJSON"
if not (cjson / "cJSON.c").exists():
    raise SystemExit("C6 integration tests require the existing ESP-IDF cJSON source")
source = (repo / "firmware/main/c6_update.c").read_text()
source = re.sub(r'^#include[^\n]*\n', '', source, flags=re.M)

harness = r'''
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "c6_ota_logic.h"

typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
#define ESP_ERR_NOT_SUPPORTED 0x106
#define ESP_ERR_TIMEOUT 0x107
#define PIN_OK 0
#define CTRL_BUS_OK 1
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define MALLOC_CAP_INTERNAL 4
#define MALLOC_CAP_DMA 8
static void mock_log(const char *tag, const char *format, ...) { (void)tag; (void)format; }
#define ESP_LOGI mock_log
#define ESP_LOGW mock_log
#define ESP_LOGE mock_log
#define pdMS_TO_TICKS(ms) (ms)
#define pdTRUE 1
#define pdPASS 1
#define portMAX_DELAY UINT32_MAX
#define eSetValueWithOverwrite 3
#define NVS_READONLY 0
#define NVS_READWRITE 1
#define C6_IMAGE_SIZE 8193u
#define C6_IMAGE_VERSION "2.12.11"
#define C6_IMAGE_SHA256 "test-fixture-full-image-sha256"
#define ESP_HOSTED_VERSION_VAL C6_VERSION
#define ESP_HOSTED_VERSION_MAJOR_1 2
#define ESP_HOSTED_VERSION_MINOR_1 12
#define ESP_HOSTED_VERSION_PATCH_1 11
#define ESP_OTA_IMG_NEW 1
#define ESP_OTA_IMG_PENDING_VERIFY 2
typedef int esp_ota_img_states_t;
static const uint8_t c6_image_sha256[32] = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,
                                          17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32};
typedef struct {
    size_t content_len;
    const char *query;
    const uint8_t *body;
    size_t body_size, offset;
} httpd_req_t;
typedef struct { bool on; unsigned run_state; } heater_state_t;
typedef struct {
    uint32_t major1, minor1, patch1;
    int32_t revision, prerelease, build;
} esp_hosted_coprocessor_fwver_t;
typedef unsigned nvs_handle_t;
typedef void *TaskHandle_t;
static uint8_t fixture[C6_IMAGE_SIZE];
static bool pin_ok, wifi_locked, maintenance, allow_maintenance, unsafe, priming;
static bool no_job_memory, no_image_memory, no_task, response_fail, drop_bus_after_version;
static int bus, version_error, task_created, task_deleted, restarted, saved_tank, p4_app_state;
static int version_calls, begin_calls, write_calls, end_calls, activate_calls, rpc_error_at, bus_loss_at;
static int nvs_fail, nvs_write_op, nvs_commits, status, recv_calls;
static unsigned notification, notifications, attempts_written[16], attempts_count;
static uint32_t store_target, store_attempt, pending_target, pending_attempt;
static int64_t now_us, recv_advance_us, rpc_advance_us;
static size_t recv_limit, written, live_allocations;
static char response[2048];
static void (*task_fn)(void *);
static void *task_arg, *allocated[64];
static esp_hosted_coprocessor_fwver_t version;
static void *allocate(size_t n, bool clear) {
    void *p = clear ? calloc(1, n) : malloc(n);
    assert(p);
    for (size_t i = 0; i < 64; i++) if (!allocated[i]) {
        allocated[i] = p; live_allocations++; return p;
    }
    abort();
}
static void *mock_calloc(size_t n, size_t size) {
    return no_job_memory ? NULL : allocate(n * size, true);
}
static void mock_free(void *p) {
    if (!p) return;
    for (size_t i = 0; i < 64; i++) if (allocated[i] == p) {
        allocated[i] = NULL; assert(live_allocations); live_allocations--; break;
    }
    free(p);
}
static void *heap_caps_malloc(size_t n, unsigned caps) {
    assert(n == C6_IMAGE_SIZE && caps == (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    return no_image_memory ? NULL : allocate(n, false);
}
static size_t heap_caps_get_free_size(unsigned caps) {
    if (caps == (MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)) return 90000;
    assert(caps == MALLOC_CAP_SPIRAM); return 1000000; }
static size_t heap_caps_get_largest_free_block(unsigned caps) { assert(caps == (MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)); return 31000; }
static size_t heap_caps_get_minimum_free_size(unsigned caps) { assert(caps == (MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA)); return 50000; }
static const char *esp_err_to_name(int err) { (void)err; return "scripted"; }
static int64_t esp_timer_get_time(void) { return now_us; }
static const int *esp_ota_get_running_partition(void) { return &p4_app_state; }
static int esp_ota_get_state_partition(const int *p, esp_ota_img_states_t *state) {
    assert(p == &p4_app_state); *state = p4_app_state; return ESP_OK;
}
static bool wifi_ota_sperren(void) { if (wifi_locked) return false; wifi_locked = true; return true; }
typedef struct {
    bool heartbeat, stoerung; uint32_t still_s; unsigned p4_neustarts;
    const char *stoerung_grund, *letzter_grund;
} wifi_c6_diagnose_t;
static void wifi_c6_diagnose(wifi_c6_diagnose_t *d) {
    *d = (wifi_c6_diagnose_t){ true, false, 4, 1, "-", "C6 neu gestartet" };
}
static void wifi_ota_freigeben(void) { assert(wifi_locked); wifi_locked = false; }
static bool pruefstand;   /* Pruefstand-Build: Bus nie gesehen (bus == 0) */
static bool controller_pruefstand_ohne_bus(void) { return pruefstand && bus == 0; }
static bool controller_wartung_beginnen(void) {
    if (!allow_maintenance || (bus != CTRL_BUS_OK && !controller_pruefstand_ohne_bus()) || unsafe || priming) return false;
    assert(!maintenance); maintenance = true; return true;
}
static void controller_wartung_beenden(void) { assert(maintenance); maintenance = false; }
static int controller_bus_state(void) { return bus; }
static bool controller_priming_aktiv(void) { return priming; }
static heater_state_t heater_state_snapshot(void) {
    return (heater_state_t){.on = unsafe, .run_state = unsafe ? 1 : 0};
}
static int settings_pin_pruefen(const char *p) { return pin_ok && p && !strcmp(p, "1234") ? PIN_OK : 1; }
static int httpd_req_get_url_query_str(httpd_req_t *r, char *p, size_t size) {
    if (!r->query || strlen(r->query) >= size) return ESP_FAIL;
    strcpy(p, r->query); return ESP_OK;
}
static int httpd_query_key_value(const char *q, const char *key, char *p, size_t size) {
    assert(!strcmp(key, "pin"));
    if (strncmp(q, "pin=", 4) || strlen(q + 4) >= size) return ESP_FAIL;
    strcpy(p, q + 4); return ESP_OK;
}
static int httpd_req_recv(httpd_req_t *r, char *p, size_t n) {
    assert(maintenance && wifi_locked && !begin_calls && !version_calls);
    recv_calls++; now_us += recv_advance_us;
    if (r->offset >= r->body_size) return ESP_FAIL;
    if (n > recv_limit) n = recv_limit;
    if (n > r->body_size - r->offset) n = r->body_size - r->offset;
    memcpy(p, r->body + r->offset, n); r->offset += n; return (int)n;
}
static int httpd_resp_set_status(httpd_req_t *r, const char *s) { (void)r; status = atoi(s); return ESP_OK; }
static int httpd_resp_set_type(httpd_req_t *r, const char *s) { (void)r; assert(!strcmp(s,"application/json")); return ESP_OK; }
static int httpd_resp_set_hdr(httpd_req_t *r, const char *key, const char *val) {
    (void)r; assert(!strcmp(key,"Cache-Control") && !strcmp(val,"no-store")); return ESP_OK;
}
static int httpd_resp_sendstr(httpd_req_t *r, const char *str) {
    (void)r; assert(strlen(str) < sizeof(response)); strcpy(response, str);
    assert(!begin_calls && !write_calls && !end_calls && !activate_calls);
    return response_fail ? ESP_FAIL : ESP_OK;
}
static int mbedtls_sha256(const uint8_t *data, size_t n, uint8_t out[32], int is224) {
    assert(n == C6_IMAGE_SIZE && !is224 && recv_calls && !version_calls && !begin_calls);
    memcpy(out, c6_image_sha256, 32);
    if (memcmp(data, fixture, sizeof(fixture))) out[0] ^= 1;
    return ESP_OK;
}
static int esp_hosted_get_coprocessor_fwversion(esp_hosted_coprocessor_fwver_t *p) {
    version_calls++;
    if (drop_bus_after_version) bus = 0;
    *p = version; return version_error;
}
static void before_rpc(void) {
    assert(status == 202 && !response_fail && notifications == 1 && notification == 1);
    assert(maintenance && wifi_locked && store_attempt == 1 && live_allocations == 2);
    now_us += rpc_advance_us;
}
static int esp_hosted_slave_ota_begin(void) {
    before_rpc(); begin_calls++; assert(begin_calls == 1);
    if (bus_loss_at == 1) bus = 0;
    return rpc_error_at == 1 ? ESP_FAIL : ESP_OK;
}
static int esp_hosted_slave_ota_write(uint8_t *p, size_t n) {
    before_rpc(); assert(begin_calls == 1 && !end_calls && !activate_calls);
    assert(n && n <= C6_OTA_CHUNK && written + n <= C6_IMAGE_SIZE);
    assert(!memcmp(p, fixture + written, n)); write_calls++;
    if (bus_loss_at == 2) bus = 0;
    if (rpc_error_at == 2) return ESP_FAIL;
    written += n; return ESP_OK;
}
static int esp_hosted_slave_ota_end(void) {
    before_rpc(); assert(written == C6_IMAGE_SIZE); end_calls++;
    if (bus_loss_at == 3) bus = 0;
    return rpc_error_at == 3 ? ESP_FAIL : ESP_OK;
}
static int esp_hosted_slave_ota_activate(void) {
    before_rpc(); assert(end_calls == 1); activate_calls++;
    return rpc_error_at == 4 ? ESP_FAIL : ESP_OK;
}
static int nvs_open(const char *name, int mode, nvs_handle_t *handle) {
    assert(!strcmp(name,"c6_update"));
    *handle = (unsigned)mode;
    if (mode == NVS_READWRITE) {
        nvs_write_op++;
        if (nvs_fail == 1) return ESP_FAIL;
        pending_target = store_target; pending_attempt = store_attempt;
    }
    return ESP_OK;
}
static int nvs_get_u32(nvs_handle_t h, const char *key, uint32_t *p) {
    assert(h == NVS_READONLY);
    if (!strcmp(key,"target")) *p = store_target;
    else { assert(!strcmp(key,"attempt")); *p = store_attempt; }
    return ESP_OK;
}
static int nvs_set_u32(nvs_handle_t h, const char *key, uint32_t val) {
    assert(h == NVS_READWRITE);
    if (!strcmp(key,"target")) { if (nvs_fail == 2) return ESP_FAIL; pending_target = val; }
    else {
        assert(!strcmp(key,"attempt")); if (nvs_fail == 3) return ESP_FAIL;
        pending_attempt = val;
    }
    return ESP_OK;
}
static int nvs_commit(nvs_handle_t h) {
    assert(h == NVS_READWRITE); if (nvs_fail == 4) return ESP_FAIL;
    store_target = pending_target; store_attempt = pending_attempt;
    assert(attempts_count < 16); attempts_written[attempts_count++] = store_attempt;
    nvs_commits++; return ESP_OK;
}
static void nvs_close(nvs_handle_t h) { assert(h == NVS_READONLY || h == NVS_READWRITE); }
static int xTaskCreate(void (*fn)(void *), const char *name, size_t stack, void *arg, unsigned priority, TaskHandle_t *handle) {
    assert(!strcmp(name,"c6_update") && stack == 4096 && priority == 3);
    assert(!begin_calls && !notifications);
    if (no_task) return 0;
    task_fn = fn; task_arg = arg; *handle = &task_fn; task_created++; return pdPASS;
}
static unsigned ulTaskNotifyTake(int clear, unsigned wait) { assert(clear == pdTRUE && wait == portMAX_DELAY); return notification; }
static void xTaskNotify(TaskHandle_t task, unsigned n, unsigned action) {
    assert(task == &task_fn && action == eSetValueWithOverwrite && task_created);
    assert(response[0] && !begin_calls && !notifications); notification = n; notifications++;
}
static void vTaskDelete(TaskHandle_t handle) { assert(!handle); task_deleted++; }
static void vTaskDelay(unsigned n) { now_us += (int64_t)n * 1000; }
static void tankstand_vor_neustart_sichern(void) { saved_tank++; }
static void esp_restart(void) { assert(maintenance && wifi_locked); restarted++; }
#define calloc mock_calloc
#define free mock_free
'''
tests = r'''
#undef calloc
#undef free
static void reset(void) {
    assert(!live_allocations);
    pin_ok = allow_maintenance = true;
    wifi_locked = maintenance = unsafe = priming = pruefstand = false;
    no_job_memory = no_image_memory = no_task = response_fail = drop_bus_after_version = false;
    bus = CTRL_BUS_OK; version_error = task_created = task_deleted = restarted = saved_tank = p4_app_state = 0;
    version_calls = begin_calls = write_calls = end_calls = activate_calls = rpc_error_at = bus_loss_at = 0;
    nvs_fail = nvs_write_op = nvs_commits = recv_calls = 0;
    notification = notifications = attempts_count = 0;
    store_target = store_attempt = pending_target = pending_attempt = 0;
    status = 200; now_us = recv_advance_us = rpc_advance_us = 0; recv_limit = 503; written = 0;
    response[0] = 0; task_fn = NULL; task_arg = NULL;
    version = (esp_hosted_coprocessor_fwver_t){.major1=2,.minor1=3,.patch1=0};
    s_busy = false; s_phase = C6_PHASE_IDLE; s_error = 0; s_done = 0;
    s_source = s_previous = 0; s_initialized = false;
}
static httpd_req_t request(void) {
    return (httpd_req_t){.content_len=C6_IMAGE_SIZE,.query="pin=1234",.body=fixture,.body_size=sizeof(fixture)};
}
static cJSON *json_response(void) { cJSON *o = cJSON_Parse(response); assert(o); return o; }
static void no_remote(void) { assert(!begin_calls && !write_calls && !end_calls && !activate_calls && !restarted); }
static void released(void) { assert(!maintenance && !wifi_locked && !c6_update_busy() && !live_allocations); }
static void rejected(httpd_req_t *r, int expected, const char *code) {
    assert(c6_update_post(r) == ESP_OK && status == expected);
    cJSON *o = json_response();
    assert(!cJSON_IsTrue(cJSON_GetObjectItem(o,"ok")));
    assert(!strcmp(cJSON_GetObjectItem(o,"error")->valuestring,code)); cJSON_Delete(o);
    no_remote(); assert(!task_created && !live_allocations);
}
static void worker(void) { assert(task_created && task_fn); task_fn(task_arg); }
static void accepted(httpd_req_t *r) {
    assert(c6_update_post(r) == ESP_OK && status == 202 && c6_update_busy());
    assert(task_created == 1 && notification == 1 && maintenance && wifi_locked);
    assert(r->offset == C6_IMAGE_SIZE && live_allocations == 2);
    assert(!nvs_write_op); no_remote();
}
int main(void) {
    for (size_t i=0; i<sizeof(fixture); i++) fixture[i] = (uint8_t)(13 * i + 7);
    reset(); c6_update_init(); assert(!version_calls && !nvs_write_op); no_remote();
    httpd_req_t r;
    reset(); r=request(); pin_ok=false; rejected(&r,403,"pin"); assert(!r.offset); released();
    reset(); r=request(); r.query=NULL; rejected(&r,403,"pin"); assert(!r.offset); released();
    reset(); r=request(); r.content_len--; rejected(&r,400,"image"); released();
    reset(); r=request(); r.content_len++; rejected(&r,400,"image"); released();
    reset(); r=request(); p4_app_state=ESP_OTA_IMG_NEW; rejected(&r,409,"p4_probe"); assert(!r.offset); released();
    reset(); r=request(); p4_app_state=ESP_OTA_IMG_PENDING_VERIFY; rejected(&r,409,"p4_probe"); assert(!r.offset); released();
    reset(); r=request(); wifi_locked=true; rejected(&r,503,"busy"); assert(wifi_locked && !maintenance); wifi_locked=false;
    reset(); r=request(); allow_maintenance=false; rejected(&r,409,"standstill"); assert(!r.offset); released();
    reset(); r=request(); unsafe=true; rejected(&r,409,"standstill"); released();
    reset(); r=request(); priming=true; rejected(&r,409,"standstill"); released();
    reset(); r=request(); bus=0; rejected(&r,409,"standstill"); released();
    reset(); r=request(); no_job_memory=true; rejected(&r,503,"memory"); assert(!version_calls); released();
    reset(); r=request(); no_image_memory=true; rejected(&r,503,"memory"); assert(!version_calls); released();
    reset(); r=request(); r.body_size-=1; rejected(&r,400,"upload"); assert(!version_calls); released();
    reset(); r=request(); recv_advance_us=100000000; rejected(&r,400,"upload"); assert(!version_calls); released();
    uint8_t bad[sizeof(fixture)]; memcpy(bad,fixture,sizeof(bad)); bad[sizeof(bad)-1]^=1;
    reset(); r=request(); r.body=bad; rejected(&r,400,"image"); assert(!version_calls); released();
    reset(); r=request(); version_error=ESP_ERR_TIMEOUT; rejected(&r,400,"version"); released();
    for (unsigned field=0; field<7; field++) {
        reset(); r=request();
        if(field==0)version.major1=256;
        if(field==1)version.minor1=256;
        if(field==2)version.patch1=256;
        if(field==3)version.revision=1;
        if(field==4)version.prerelease=1;
        if(field==5)version.build=1;
        if(field==6)version.minor1=2;
        rejected(&r,400,"version"); released();
    }
    reset(); r=request(); version.minor1=12; version.patch1=11; rejected(&r,400,"version"); released();
    reset(); r=request(); drop_bus_after_version=true; rejected(&r,400,"standstill"); released();
    reset(); r=request(); no_task=true; rejected(&r,503,"memory"); released();

    /* Failed acknowledgement must cancel the worker and never start OTA. */
    reset(); r=request(); response_fail=true;
    assert(c6_update_post(&r)==ESP_FAIL && notification==2 && task_created==1);
    no_remote(); worker(); no_remote(); released(); assert(task_deleted==1 && !nvs_write_op);
    for (unsigned fail=1; fail<=4; fail++) {
        reset(); r=request(); accepted(&r); nvs_fail=(int)fail;
        worker(); no_remote(); released(); assert(task_deleted==1 && s_phase==C6_PHASE_FAILED);
    }
    /* Bus can disappear between the accepted upload and worker startup. */
    reset(); r=request(); accepted(&r); bus=0;
    worker(); no_remote(); released(); assert(store_attempt==3 && s_phase==C6_PHASE_FAILED);
    /* Pruefstand-Build without any heater: never-seen bus counts as standstill
       for maintenance, priming still blocks; a normal build never takes this path. */
    reset(); pruefstand=true; bus=0; r=request(); accepted(&r); worker();
    assert(begin_calls==1 && written==C6_IMAGE_SIZE && end_calls==1 && restarted==1 && s_phase==C6_PHASE_RESTART);
    reset(); pruefstand=true; bus=0; priming=true; r=request(); rejected(&r,409,"standstill"); released();
    reset(); pruefstand=false; bus=0; r=request(); rejected(&r,409,"standstill"); released();

    for (unsigned mode=0; mode<2; mode++) {
        reset(); r=request(); if(mode)version.minor1=6;
        if(mode)version.revision=version.prerelease=version.build=-1;
        accepted(&r);
        worker();
        assert(begin_calls==1 && written==C6_IMAGE_SIZE && write_calls==9 && end_calls==1);
        assert(activate_calls==(int)mode && restarted==1 && saved_tank==1);
        assert(store_attempt==1 && s_previous==1 && s_phase==C6_PHASE_RESTART);
        assert(!live_allocations && maintenance && wifi_locked && c6_update_busy());
    }
    for (unsigned mode=0; mode<2; mode++) for (int fail=1; fail<=4; fail++) {
        if(!mode && fail==4)continue;
        reset(); r=request(); if(mode)version.minor1=6;
        accepted(&r); rpc_error_at=fail; worker();
        assert(begin_calls==1 && restarted==1 && saved_tank==1 && !live_allocations);
        assert(maintenance && wifi_locked && c6_update_busy() && s_phase==C6_PHASE_FAILED);
        assert(end_calls==(fail>=3)); assert(activate_calls==(fail==4));
        const bool uncertain=(!mode&&fail==3)||(mode&&fail==4);
        assert(store_attempt==(uncertain?1u:3u));
    }
    for (int loss=1; loss<=3; loss++) {
        reset(); r=request(); version.minor1=6;
        accepted(&r); bus_loss_at=loss; worker();
        assert(begin_calls==1 && !activate_calls && restarted==1 && !live_allocations);
        assert(end_calls==(loss==3) && maintenance && wifi_locked && store_attempt==3);
    }
    reset(); r=request(); accepted(&r); rpc_advance_us=100000000; worker();
    assert(begin_calls==1 && write_calls==1 && !end_calls && !activate_calls && restarted==1);
    assert(s_phase==C6_PHASE_FAILED && !live_allocations && maintenance && wifi_locked);
    /* A second request cannot retry BEGIN in the same boot after a contacted
       failure. Inspect the real HTTP rejection without resetting OTA state. */
    {
        httpd_req_t retry=request();
        /* The send double forbids any earlier RPC for normal requests; mute
           its counters temporarily solely to inspect this busy response. */
        const int old_begin=begin_calls, old_write=write_calls;
        begin_calls=write_calls=0;
        assert(c6_update_post(&retry)==ESP_OK && status==503 && !retry.offset);
        cJSON *o=json_response();
        assert(!strcmp(cJSON_GetObjectItem(o,"error")->valuestring,"busy"));
        cJSON_Delete(o); assert(!begin_calls && !write_calls && !end_calls && !activate_calls);
        begin_calls=old_begin;write_calls=old_write;
        assert(maintenance && wifi_locked && c6_update_busy());
    }
    /* Startup reads attempt records without installing anything. Confirmation
       needs the actual version; a failed query preserves pending. */
    for (unsigned actual=0; actual<3; actual++) {
        reset(); store_target=C6_OTA_TARGET; store_attempt=1;
        if(actual==0)version_error=ESP_ERR_TIMEOUT;
        if(actual==2){version.minor1=12;version.patch1=11;}
        c6_update_init(); no_remote(); assert(!version_calls && s_previous==1);
        r=request(); assert(c6_update_status_get(&r)==ESP_OK);
        cJSON *o=json_response();
        const char *expected=actual==0?"pending":actual==2?"confirmed":"failed";
        assert(!strcmp(cJSON_GetObjectItem(o,"result")->valuestring,expected));
        assert(cJSON_IsTrue(cJSON_GetObjectItem(o,"matched"))==(actual==2));
        cJSON *link=cJSON_GetObjectItem(o,"link");
        assert(cJSON_IsTrue(cJSON_GetObjectItem(link,"heartbeat")) && cJSON_IsFalse(cJSON_GetObjectItem(link,"fault")));
        assert(cJSON_GetObjectItem(link,"p4_restarts")->valueint==1 && cJSON_GetObjectItem(link,"silent_s")->valueint==4);
        assert(!strcmp(cJSON_GetObjectItem(link,"fault_reason")->valuestring,"-"));
        assert(!strcmp(cJSON_GetObjectItem(link,"last_reason")->valuestring,"C6 neu gestartet"));
        cJSON_Delete(o); no_remote(); released();
        assert(store_attempt==(actual==0?1u:actual==2?2u:3u));
    }
    reset(); store_target=C6_VERSION(9,9,9); store_attempt=1;
    c6_update_init(); assert(s_previous==0); no_remote();
    reset(); store_target=C6_OTA_TARGET; store_attempt=99;
    c6_update_init(); assert(s_previous==0); no_remote();
    reset(); s_busy=true; r=request(); assert(c6_update_status_get(&r)==ESP_OK);
    assert(!version_calls); no_remote(); s_busy=false;
    puts("OK: Actual complete C6 updater: PIN/P4-probe/standstill/mutex, verified complete upload before RPC, memory/upload/response/task/NVS failures, legacy/modern OTA, deadline/bus loss, latched restart on contacted failure, truthful post-reboot version confirmation; all tracked buffers freed");
}
'''

with tempfile.TemporaryDirectory() as tmp:
    p = Path(tmp)
    (p / "test.c").write_text(harness + source + tests)
    subprocess.run([
        "cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
        "-fsanitize=address,undefined", "-I" + str(cjson),
        "-I" + str(repo / "firmware/main"), str(p / "test.c"),
        str(repo / "firmware/main/c6_ota_logic.c"), str(cjson / "cJSON.c"),
        "-lm", "-o", str(p / "test"),
    ], check=True)
    subprocess.run([str(p / "test")], check=True)
