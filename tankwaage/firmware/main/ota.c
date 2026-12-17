#include "ota.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "esp_image_format.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "mbedtls/sha256.h"

// This referenced marker distinguishes scale apps from P4/Tasmota/boot images.
static const char identity[] = "Bastelix-Lab/tankwaage/esp8266/ota-v1";
static volatile bool busy;
static volatile bool restart_pending;
static volatile int64_t restart_at;

const char *tw_ota_identity(void) { return identity; }
bool tw_ota_busy(void) { return busy || restart_pending; }
const char *tw_ota_running_label(void) {
    const esp_partition_t *p = esp_ota_get_running_partition();
    return p ? p->label : "unknown";
}
size_t tw_ota_max_size(void) {
    const esp_partition_t *p = esp_ota_get_next_update_partition(NULL);
    // SDK v3.4 erases (image_size/sector+1) sectors, even for exact multiples.
    return p && p->size >= SPI_FLASH_SEC_SIZE ? p->size - 1 : 0;
}
void tw_ota_poll(void) {
    if (restart_pending && esp_timer_get_time() >= restart_at) esp_restart();
}
static esp_err_t response(httpd_req_t *r, const char *status, const char *body) {
    httpd_resp_set_status(r, status);
    httpd_resp_set_type(r, "application/json");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    httpd_resp_set_hdr(r, "Connection", "close");
    const esp_err_t err = httpd_resp_send(r, body, strlen(body));
    // Stop this HTTP session so unread/rejected upload bytes cannot become
    // another request on a keepalive connection.
    return err == ESP_OK ? ESP_FAIL : err;
}
static int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
static bool digest_header(httpd_req_t *r, uint8_t digest[32]) {
    char text[65];
    if (httpd_req_get_hdr_value_len(r, "X-Firmware-SHA256") != 64 ||
        httpd_req_get_hdr_value_str(r, "X-Firmware-SHA256", text, sizeof(text)) != ESP_OK) return false;
    for (unsigned i = 0; i < 32; ++i) {
        const int a = hex_digit(text[2*i]), b = hex_digit(text[2*i+1]);
        if (a < 0 || b < 0) return false;
        digest[i] = (uint8_t)((a << 4) | b);
    }
    return true;
}
static bool first_header(const uint8_t header[8]) {
    uint32_t entry;
    memcpy(&entry, header + 4, sizeof(entry));
    return header[0] == 0xe9 && header[1] >= 1 && header[1] <= 16 && header[2] <= 3 &&
        ((entry >= 0x40100000 && entry < 0x40108000) || (entry >= 0x40200000 && entry < 0x40300000));
}
typedef struct {
    uint8_t header[8];
    unsigned used, left, phase;
    size_t offset, segment_remaining;
    uint32_t entry;
    bool entry_found, flash_seen;
} image_reader_t;
// SDK v3.4's ESP8266 segment-header checks are commented out. Check all
// lengths and load/cache addresses ourselves before asking the SDK to parse.
static bool image_feed(image_reader_t *p, const uint8_t *bytes, size_t size,
                       size_t total, uint32_t partition_address) {
    for (size_t i = 0; i < size; ++i) {
        ++p->offset;
        if (p->phase == 3) continue; // checksum/padding/embedded hash
        if (p->phase == 2) {
            if (--p->segment_remaining) continue;
        } else {
            p->header[p->used++] = bytes[i];
            if (p->used < sizeof(p->header)) continue;
            p->used = 0;
            if (p->phase == 0) {
                if (!first_header(p->header)) return false;
                memcpy(&p->entry,p->header+4,4);
                p->left = p->header[1]; p->phase = 1; continue;
            }
            uint32_t address, length;
            memcpy(&address,p->header,4); memcpy(&length,p->header+4,4);
            const size_t required_tail = (p->left-1)*8 + 33;
            if ((address & 3) || (length & 3) || p->offset > total || total-p->offset < required_tail ||
                length > total-p->offset-required_tail) return false;
            const bool flash = address >= 0x40200000 && address < 0x40300000;
            const bool iram = address >= 0x40100000 && address < 0x40108000;
            const bool ram = address >= 0x3ffe8000 && address < 0x40000000;
            const bool rtc = address >= 0x60001200 && address < 0x60001400;
            const uint32_t limit = flash ? 0x40300000 : iram ? 0x40108000 : ram ? 0x40000000 : 0x60001400;
            if ((!flash && !iram && !ram && !rtc) || length > limit-address) return false;
            // SDK ESP8266V3FirmwareImage.save replaces the first eight
            // reserved rodata bytes with its segment header. Consequently
            // later rodata may have file data offset = linked address + 8.
            if (flash) {
                const uint32_t physical = (partition_address+p->offset)&0xfffff;
                const uint32_t linked = address&0xfffff;
                if (physical != linked && (!p->flash_seen || physical != ((linked+8)&0xfffff))) return false;
                p->flash_seen = true;
            }
            if ((flash || iram) && p->entry >= address && p->entry-address < length) p->entry_found = true;
            p->segment_remaining = length;
            p->phase = 2;
            if (length) continue;
        }
        if (--p->left) { p->phase = 1; continue; }
        p->phase = 3;
        if (!p->entry_found || ((p->offset+16)&~(size_t)15)+32 != total) return false;
    }
    return true;
}
esp_err_t tw_ota_handle(httpd_req_t *r) {
    if (tw_ota_busy()) return response(r, "409 Conflict", "{\"ok\":false,\"error\":\"Update oder Neustart laeuft\"}");
    char type[40];
    uint8_t expected[32];
    const esp_partition_t *target = esp_ota_get_next_update_partition(NULL);
    const esp_partition_t *running = esp_ota_get_running_partition();
    if (!target || !running || target->address == running->address)
        return response(r, "409 Conflict", "{\"ok\":false,\"error\":\"OTA-Partition fehlt\"}");
    if (r->content_len < 16 || target->size < SPI_FLASH_SEC_SIZE ||
        (size_t)r->content_len >= target->size ||
        httpd_req_get_hdr_value_str(r, "Content-Type", type, sizeof(type)) != ESP_OK ||
        strcmp(type, "application/octet-stream") || !digest_header(r, expected))
        return response(r, "400 Bad Request", "{\"ok\":false,\"error\":\"App-Datei, Laenge oder SHA256 ungueltig\"}");

    uint8_t buffer[512], actual[32] = {0}, header[8];
    size_t header_used = 0, marker_used = 0;
    bool marker_found = false, handle_open = false;
    esp_ota_handle_t handle = 0;
    mbedtls_sha256_context hash;
    image_reader_t image = {0};
    mbedtls_sha256_init(&hash);
    busy = true;
    esp_err_t err = mbedtls_sha256_starts_ret(&hash, 0) == 0 ? ESP_OK : ESP_FAIL;
    size_t received = 0;
    while (err == ESP_OK && received < (size_t)r->content_len) {
        const size_t remaining = (size_t)r->content_len - received;
        const int n = httpd_req_recv(r, (char *)buffer, remaining < sizeof(buffer) ? remaining : sizeof(buffer));
        if (n <= 0 || (size_t)n > remaining) { err = ESP_FAIL; break; }
        if (!image_feed(&image,buffer,(size_t)n,(size_t)r->content_len,target->address)) {
            err = ESP_ERR_INVALID_ARG; break;
        }
        size_t consumed = 0;
        // Wait for the complete header even when TCP fragments single bytes.
        while (header_used < sizeof(header) && consumed < (size_t)n) header[header_used++] = buffer[consumed++];
        if (!handle_open && header_used == sizeof(header)) {
            if (!first_header(header)) { err = ESP_ERR_INVALID_ARG; break; }
            err = esp_ota_begin(target, (size_t)r->content_len, &handle);
            if (err != ESP_OK) break;
            handle_open = true;
            err = esp_ota_write(handle, header, sizeof(header));
        }
        if (err == ESP_OK && handle_open && consumed < (size_t)n)
            err = esp_ota_write(handle, buffer + consumed, (size_t)n - consumed);
        if (mbedtls_sha256_update_ret(&hash, buffer, (size_t)n)) err = ESP_FAIL;
        for (int i = 0; i < n; ++i) {
            if (buffer[i] == (uint8_t)identity[marker_used]) {
                if (++marker_used == sizeof(identity)-1) { marker_found = true; marker_used = 0; }
            } else marker_used = buffer[i] == (uint8_t)identity[0] ? 1 : 0;
        }
        received += (size_t)n;
    }
    if (mbedtls_sha256_finish_ret(&hash, actual)) err = ESP_FAIL;
    mbedtls_sha256_free(&hash);
    unsigned difference = 0;
    for (unsigned i = 0; i < sizeof(actual); ++i) difference |= actual[i] ^ expected[i];
    if (difference || !marker_found || image.phase != 3 || received != (size_t)r->content_len) err = ESP_FAIL;
    if (handle_open) {
        // This SDK has no abort API. end always frees its handle; an error
        // path never selects the partially written partition for boot.
        if (err != ESP_OK) {
            // Reject incomplete/bad images immediately in SDK validation,
            // before its old parser can inspect unwritten segment headers.
            const uint32_t invalid_header = 0;
            if (esp_partition_write(target,0,&invalid_header,sizeof(invalid_header)) == ESP_OK) {
                (void)esp_ota_end(handle);
            } else {
                // A flash fault prevented invalidation. Reboot the unchanged
                // selected app to reclaim the handle; never parse this slot.
                restart_at = esp_timer_get_time() + INT64_C(1500000);
                restart_pending = true;
            }
        } else {
            const esp_err_t end = esp_ota_end(handle);
            if (end != ESP_OK) err = end;
        }
    } else err = ESP_FAIL;
    if (err == ESP_OK) {
        esp_image_metadata_t metadata;
        const esp_partition_pos_t pos = {.offset = target->address, .size = target->size};
        err = esp_image_load(ESP_IMAGE_VERIFY, &pos, &metadata);
        if (err == ESP_OK && metadata.image_len != received) err = ESP_ERR_INVALID_SIZE;
    }
    if (err == ESP_OK) err = esp_ota_set_boot_partition(target);
    busy = false;
    if (err != ESP_OK) return response(r, "400 Bad Request", "{\"ok\":false,\"error\":\"Update verworfen; bisherige Firmware bleibt aktiv\"}");
    restart_at = esp_timer_get_time() + INT64_C(1500000);
    restart_pending = true;
    return response(r, "200 OK", "{\"ok\":true,\"restart\":true}");
}
esp_err_t tw_ota_factory(httpd_req_t *r) {
    if (tw_ota_busy()) return response(r, "409 Conflict", "{\"ok\":false}");
    // Body checked by the authenticated web wrapper before this call.
    const esp_partition_t *factory = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_FACTORY, NULL);
    if (!factory || esp_ota_set_boot_partition(factory) != ESP_OK)
        return response(r, "500 Internal Server Error", "{\"ok\":false,\"error\":\"Factory-App nicht startbar\"}");
    restart_at = esp_timer_get_time() + INT64_C(1500000);
    restart_pending = true;
    return response(r, "200 OK", "{\"ok\":true,\"restart\":true}");
}
