// Only the pinned, locally built C6 app is accepted. Nothing is downloaded
// by the device, and the original C6 bootloader/partition table are retained.
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"
#include "esp_hosted.h"
#include "esp_hosted_ota.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include "mbedtls/sha256.h"
#include "nvs.h"
#include "cJSON.h"
#include "c6_update.h"
#include "c6_ota_logic.h"
#include "c6_image_manifest.h"
#include "controller.h"
#include "heater_state.h"
#include "settings.h"
#include "tankstand.h"
#include "wifi.h"

static const char *TAG = "c6_update";
_Static_assert(C6_OTA_TARGET == ESP_HOSTED_VERSION_VAL(ESP_HOSTED_VERSION_MAJOR_1,
    ESP_HOSTED_VERSION_MINOR_1, ESP_HOSTED_VERSION_PATCH_1), "C6 manifest must match the P4 host");
_Static_assert(C6_IMAGE_SIZE <= C6_OTA_MAX_IMAGE, "C6 image exceeds original OTA slot");
static atomic_bool s_busy;
static atomic_int s_phase;
static atomic_int s_error;
static atomic_uint s_done;
static uint32_t s_source;
// All writes outside the worker run in the single HTTP server task.
static atomic_uint s_previous;  // 0=none, 1=pending, 2=confirmed, 3=failed
static bool s_initialized;

typedef struct { uint8_t *data; uint32_t source; } update_job_t;

static esp_err_t attempt_save(unsigned state) {
    nvs_handle_t h;
    esp_err_t err = nvs_open("c6_update", NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_u32(h, "target", C6_OTA_TARGET);
    if (err == ESP_OK) err = nvs_set_u32(h, "attempt", state);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

void c6_update_init(void) {
    if (s_initialized) return;
    s_initialized = true;
    nvs_handle_t h;
    uint32_t target = 0, state = 0;
    if (nvs_open("c6_update", NVS_READONLY, &h) != ESP_OK) return;
    if (nvs_get_u32(h, "target", &target) == ESP_OK && target == C6_OTA_TARGET &&
        nvs_get_u32(h, "attempt", &state) == ESP_OK && state <= 3)
        s_previous = state;
    nvs_close(h);
    if (s_previous) ESP_LOGI(TAG, "Vorheriger C6-Updateversuch: %u", s_previous);
}

bool c6_update_busy(void) { return atomic_load(&s_busy); }

static bool standstill(void *ctx) {
    if (ctx && esp_timer_get_time() > *(const int64_t *)ctx) return false;
    if (controller_pruefstand_ohne_bus()) return !controller_priming_aktiv();
    const heater_state_t s = heater_state_snapshot();
    return controller_bus_state() == CTRL_BUS_OK && !s.on && s.run_state == 0 &&
           !controller_priming_aktiv();
}

static esp_err_t source_version(uint32_t *v) {
    esp_hosted_coprocessor_fwver_t info = {0};
    esp_err_t err = esp_hosted_get_coprocessor_fwversion(&info);
    if (err != ESP_OK) return err;
    if (info.major1 > 255 || info.minor1 > 255 || info.patch1 > 255 ||
        info.prerelease > 0 || info.revision > 0 || info.build > 0) return ESP_ERR_NOT_SUPPORTED;
    *v = C6_VERSION(info.major1, info.minor1, info.patch1);
    return ESP_OK;
}

static void progress(void *ctx, c6_ota_phase_t phase, size_t done) {
    (void)ctx;
    atomic_store(&s_done, done);
    atomic_store(&s_phase, phase);
}
static int remote_begin(void *ctx) { (void)ctx; return esp_hosted_slave_ota_begin(); }
static int remote_write(void *ctx, const uint8_t *p, size_t n) {
    (void)ctx;
    return esp_hosted_slave_ota_write((uint8_t *)p, n);
}
static int remote_end(void *ctx) { (void)ctx; return esp_hosted_slave_ota_end(); }
static int remote_activate(void *ctx) { (void)ctx; return esp_hosted_slave_ota_activate(); }

static void unlock(void) {
    controller_wartung_beenden();
    wifi_ota_freigeben();
    atomic_store(&s_busy, false);
}

static void update_worker(void *arg) {
    update_job_t *job = arg;
    // HTTP 202 must have left the server before the SDIO/WLAN chip is touched.
    const uint32_t run = ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    esp_err_t err = run == 1 ? attempt_save(1) : ESP_FAIL;
    if (err != ESP_OK) {
        atomic_store(&s_error, err);
        atomic_store(&s_phase, C6_PHASE_FAILED);
        free(job->data); free(job);
        unlock();
        vTaskDelete(NULL);
        return;
    }
    atomic_store(&s_previous, 1);

    ESP_LOGW(TAG, "C6-Update: %u Byte, Ziel %s, PSRAM frei %u", C6_IMAGE_SIZE,
             C6_IMAGE_VERSION, (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    const c6_ota_ops_t ops = { remote_begin, remote_write, remote_end,
                             remote_activate, standstill, progress };
    const int64_t deadline = esp_timer_get_time() + 180LL * 1000000;
    const c6_ota_result_t result = c6_ota_transfer(job->data, C6_IMAGE_SIZE,
                                                job->source, &ops, (void *)&deadline);
    free(job->data); free(job);
    atomic_store(&s_error, result.error);
    if (result.error != ESP_OK) {
        ESP_LOGE(TAG, "C6-Update unterbrochen in Phase %d: %s", atomic_load(&s_phase),
                 esp_err_to_name(result.error));
        atomic_store(&s_phase, C6_PHASE_FAILED);
        // END/ACTIVATE can have succeeded despite a lost response. After the
        // restart, the actual version decides; never infer success from RPC.
        if (!result.activation_possible) {
            attempt_save(3);
            atomic_store(&s_previous, 3);
        }
    }
    if (!result.contacted) {
        unlock();
        vTaskDelete(NULL);
        return;
    }
    // There is no OTA_ABORT RPC in 2.3.0. A host restart resets the C6 via EN
    // and discards abandoned handles before any retry. Never retry BEGIN here.
    // The maintenance and WLAN locks remain held until this restart.
    ESP_LOGW(TAG, "C6-Update: P4-Neustart zur SDIO-Synchronisierung; Versionspruefung folgt");
    tankstand_vor_neustart_sichern();
    vTaskDelay(pdMS_TO_TICKS(1000));
    esp_restart();
}

static esp_err_t reject(httpd_req_t *req, const char *status, const char *code) {
    httpd_resp_set_status(req, status);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    char json[96];
    snprintf(json, sizeof(json), "{\"ok\":false,\"error\":\"%s\"}", code);
    return httpd_resp_sendstr(req, json);
}

esp_err_t c6_update_post(httpd_req_t *req) {
    c6_update_init();
    char query[64], pin[8] = {0};
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK)
        httpd_query_key_value(query, "pin", pin, sizeof(pin));
    if (settings_pin_pruefen(pin[0] ? pin : NULL) != PIN_OK)
        return reject(req, "403 Forbidden", "pin");
    if (req->content_len != C6_IMAGE_SIZE || C6_IMAGE_SIZE > C6_OTA_MAX_IMAGE)
        return reject(req, "400 Bad Request", "image");
    esp_ota_img_states_t app_state;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &app_state) == ESP_OK &&
        (app_state == ESP_OTA_IMG_NEW || app_state == ESP_OTA_IMG_PENDING_VERIFY))
        return reject(req, "409 Conflict", "p4_probe");
    if (!wifi_ota_sperren()) return reject(req, "503 Service Unavailable", "busy");
    if (!controller_wartung_beginnen()) {
        wifi_ota_freigeben();
        return reject(req, "409 Conflict", "standstill");
    }
    atomic_store(&s_busy, true);
    atomic_store(&s_phase, C6_PHASE_UPLOAD);
    atomic_store(&s_done, 0);
    atomic_store(&s_error, 0);
    const char *reason = "memory";
    esp_err_t err = ESP_ERR_NO_MEM;
    update_job_t *job = calloc(1, sizeof(*job));
    if (!job) goto fail;
    job->data = heap_caps_malloc(C6_IMAGE_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!job->data) goto fail;
    // One transient app image in PSRAM, no permanent task/large DRAM buffer.
    const int64_t deadline = esp_timer_get_time() + 180LL * 1000000;
    for (size_t done = 0; done < C6_IMAGE_SIZE;) {
        if (esp_timer_get_time() > deadline) { reason = "upload"; goto fail; }
        const size_t rest = C6_IMAGE_SIZE - done;
        const int got = httpd_req_recv(req, (char *)job->data + done, rest < 4096 ? rest : 4096);
        if (got <= 0) { reason = "upload"; goto fail; }
        done += got;
    }
    atomic_store(&s_phase, C6_PHASE_CHECK);
    uint8_t digest[32];
    if (mbedtls_sha256(job->data, C6_IMAGE_SIZE, digest, 0) != 0 ||
        memcmp(digest, c6_image_sha256, sizeof(digest)) != 0) {
        reason = "image";
        goto fail;
    }
    err = source_version(&job->source);
    if (err != ESP_OK) { reason = "version"; goto fail; }
    s_source = job->source;
    if (!c6_ota_source_supported(job->source)) { reason = "version"; goto fail; }
    if (!standstill(NULL)) { reason = "standstill"; goto fail; }
    TaskHandle_t task;
    if (xTaskCreate(update_worker, "c6_update", 4096, job, 3, &task) != pdPASS) goto fail;
    httpd_resp_set_status(req, "202 Accepted");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    err = httpd_resp_sendstr(req, "{\"ok\":true,\"reboot\":true}");
    // One atomic notification: the worker can run immediately on core 2.
    // A failed 202 must cancel, never silently install.
    xTaskNotify(task, err == ESP_OK ? 1 : 2, eSetValueWithOverwrite);
    return err;

fail:
    if (job) { free(job->data); free(job); }
    atomic_store(&s_error, err ? err : ESP_FAIL);
    atomic_store(&s_phase, C6_PHASE_FAILED);
    unlock();
    return reject(req, !strcmp(reason, "memory") ? "503 Service Unavailable" : "400 Bad Request", reason);
}

esp_err_t c6_update_status_get(httpd_req_t *req) {
    c6_update_init();
    if (!c6_update_busy() && !s_source && wifi_ota_sperren()) {
        if (source_version(&s_source) != ESP_OK) s_source = 0;
        wifi_ota_freigeben();
    }
    if (!c6_update_busy() && s_source && s_previous == 1) {
        s_previous = s_source == C6_OTA_TARGET ? 2 : 3;
        ESP_LOGW(TAG, "C6-Update nach Neustart: %s", s_previous == 2 ? "Version bestaetigt" : "Zielversion fehlt");
        attempt_save(s_previous);
    }
    const char *phases[] = { "idle", "upload", "check", "begin", "write", "end", "activate", "restart", "failed" };
    cJSON *o = cJSON_CreateObject();
    if (!o) return reject(req, "503 Service Unavailable", "memory");
    char version[24] = "--";
    if (s_source) snprintf(version, sizeof(version), "%lu.%lu.%lu",
        (unsigned long)(s_source >> 16), (unsigned long)((s_source >> 8) & 255), (unsigned long)(s_source & 255));
    cJSON_AddStringToObject(o, "running", version);
    cJSON_AddStringToObject(o, "target", C6_IMAGE_VERSION);
    cJSON_AddStringToObject(o, "file", "esp-hosted-c6-2.12.11-ota.bin");
    cJSON_AddStringToObject(o, "sha256", C6_IMAGE_SHA256);
    cJSON_AddNumberToObject(o, "size", C6_IMAGE_SIZE);
    cJSON_AddBoolToObject(o, "supported", c6_ota_source_supported(s_source));
    cJSON_AddBoolToObject(o, "matched", s_source == C6_OTA_TARGET);
    cJSON_AddBoolToObject(o, "busy", c6_update_busy());
    cJSON_AddStringToObject(o, "phase", phases[atomic_load(&s_phase)]);
    cJSON_AddNumberToObject(o, "bytes", atomic_load(&s_done));
    cJSON_AddNumberToObject(o, "error", atomic_load(&s_error));
    cJSON_AddStringToObject(o, "result", s_previous == 2 ? "confirmed" : s_previous == 3 ? "failed" : s_previous == 1 ? "pending" : "none");
    // C6-Waechter: Lebenszeichen und bisherige Erholungen der Verbindung.
    wifi_c6_diagnose_t d = {0};
    wifi_c6_diagnose(&d);
    cJSON *link = cJSON_AddObjectToObject(o, "link");
    if (link) {
        cJSON_AddBoolToObject(link, "heartbeat", d.heartbeat);
        cJSON_AddBoolToObject(link, "fault", d.stoerung);
        cJSON_AddNumberToObject(link, "silent_s", d.still_s);
        cJSON_AddStringToObject(link, "fault_reason", d.stoerung_grund ? d.stoerung_grund : "-");
        cJSON_AddNumberToObject(link, "p4_restarts", d.p4_neustarts);
        cJSON_AddStringToObject(link, "last_reason", d.letzter_grund ? d.letzter_grund : "-");
    }
    // Interner DMA-Speicher des P4: Geht er aus, kann die SDIO-Verbindung stehen bleiben.
    cJSON *memory = cJSON_AddObjectToObject(o, "memory");
    if (memory) {
        const uint32_t dma = MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA;
        cJSON_AddNumberToObject(memory, "dma_free", heap_caps_get_free_size(dma));
        cJSON_AddNumberToObject(memory, "dma_block", heap_caps_get_largest_free_block(dma));
        cJSON_AddNumberToObject(memory, "dma_min", heap_caps_get_minimum_free_size(dma));
    }
    char *json = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (!json) return reject(req, "503 Service Unavailable", "memory");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    const esp_err_t err = httpd_resp_sendstr(req, json);
    free(json);
    return err;
}
