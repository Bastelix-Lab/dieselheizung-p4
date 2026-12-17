#include "web.h"
#include "scale_config.h"
#include "scale_mqtt.h"
#include "ota.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_http_server.h"
#include "esp_system.h"
#include "freertos/task.h"

extern const unsigned char setup_start[] asm("_binary_setup_html_start");
extern const unsigned char setup_end[] asm("_binary_setup_html_end");

static bool authorized(httpd_req_t *r) {
    char key[33];
    if (httpd_req_get_hdr_value_len(r, "X-Setup-Key") != 32 ||
        httpd_req_get_hdr_value_str(r, "X-Setup-Key", key, sizeof(key)) != ESP_OK) return false;
    unsigned difference = 0;
    for (unsigned i = 0; i < 32; ++i) difference |= (unsigned char)key[i] ^ (unsigned char)tw_admin_key()[i];
    return difference == 0;
}
static esp_err_t reply(httpd_req_t *r, const char *status, const char *body) {
    httpd_resp_set_status(r, status);
    httpd_resp_set_type(r, "application/json");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    httpd_resp_set_hdr(r, "X-Content-Type-Options", "nosniff");
    return httpd_resp_send(r, body, strlen(body));
}
static bool access(httpd_req_t *r) {
    if (authorized(r)) return true;
    reply(r, "403 Forbidden", "{\"ok\":false,\"error\":\"Setup-Schluessel fehlt\"}");
    return false;
}
static bool form(httpd_req_t *r, char *buffer, size_t capacity) {
    if (!access(r)) return false;
    if (tw_ota_busy()) {
        reply(r, "409 Conflict", "{\"ok\":false,\"error\":\"Update oder Neustart laeuft\"}"); return false;
    }
    char type[64];
    if (httpd_req_get_hdr_value_str(r, "Content-Type", type, sizeof(type)) != ESP_OK ||
        strcmp(type, "application/x-www-form-urlencoded") || r->content_len <= 0 ||
        r->content_len >= capacity) {
        reply(r, "400 Bad Request", "{\"ok\":false,\"error\":\"Ungueltiges Formular\"}"); return false;
    }
    size_t read = 0;
    while (read < r->content_len) {
        int n = httpd_req_recv(r, buffer + read, r->content_len - read);
        if (n <= 0) { reply(r, "408 Request Timeout", "{\"ok\":false}"); return false; }
        if (memchr(buffer + read, 0, (size_t)n)) { reply(r, "400 Bad Request", "{\"ok\":false}"); return false; }
        read += (size_t)n;
    }
    buffer[read] = 0;
    return true;
}
static bool uintfield(const char *body, const char *key, uint32_t *out) {
    char text[16];
    if (!tw_form_value(body, key, text, sizeof(text)) || !*text) return false;
    for (const char *p = text; *p; ++p) if (!isdigit((unsigned char)*p)) return false;
    char *end;
    const unsigned long long n = strtoull(text, &end, 10);
    if (*end || n > UINT32_MAX) return false;
    *out = (uint32_t)n;
    return true;
}
static bool number(const char *body, const char *key, double *out) {
    char text[40], *end;
    if (!tw_form_value(body, key, text, sizeof(text)) || !*text) return false;
    *out = strtod(text, &end);
    return !*end && isfinite(*out);
}
static void lower(char *text) {
    for (; *text; ++text) *text = (char)tolower((unsigned char)*text);
}
static void escape(const char *in, char *out) {
    for (const unsigned char *p = (const unsigned char *)in; *p; ++p) {
        if (*p == '"' || *p == '\\') *out++ = '\\';
        *out++ = *p < 32 ? ' ' : (char)*p;
    }
    *out = 0;
}
static esp_err_t home(httpd_req_t *r) {
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    httpd_resp_set_hdr(r, "X-Frame-Options", "DENY");
    httpd_resp_set_hdr(r, "X-Content-Type-Options", "nosniff");
    return httpd_resp_send(r, (const char *)setup_start, setup_end - setup_start - 1);
}
static esp_err_t status(httpd_req_t *r) {
    if (!access(r)) return ESP_OK;
    tw_config_t c;
    tw_config_get(&c);
    const tw_sample_t s = tw_measure_get();
    tw_link_t link;
    tw_link_get(&link);
    char name[48], ssid[66], host[128], note[128], mqtt_user[128];
    escape(c.name, name); escape(c.ssid, ssid); escape(c.host, host); escape(link.note, note);
    escape(c.mqtt.username, mqtt_user);
    char weight[20] = "null";
    if (s.valid) {
        const unsigned g = (unsigned)lround(s.gross_kg * 1000);
        snprintf(weight, sizeof(weight), "%u.%03u", g / 1000, g % 1000);
    }
    // Runtime diagnostics deliberately never include WLAN passwords or setup key.
    // The status is already relatively large; keep it off the HTTP task stack.
    enum { BODY_CAPACITY = 1792 };
    char *body = malloc(BODY_CAPACITY);
    if (!body) return reply(r, "503 Service Unavailable", "{\"ok\":false}");
    const int n = snprintf(body, BODY_CAPACITY,
        "{\"ok\":true,\"id\":\"%s\",\"revision\":%u,\"name\":\"%s\",\"ssid\":\"%s\","
        "\"host\":\"%s\",\"p4_id\":\"%s\",\"bssid\":\"%s\",\"calibrated\":%s,"
        "\"zero_captured\":%s,\"raw_ready\":%s,\"stable\":%s,\"raw\":%ld,\"spread\":%ld,"
        "\"valid\":%s,\"gross_kg\":%s,\"age_ms\":%u,\"wifi\":%s,\"ip\":\"%s\","
        "\"target_verified\":%s,\"selected\":%s,\"post_ok\":%s,\"note\":\"%s\",\"heap\":%u,"
        "\"mqtt_enabled\":%s,\"mqtt_host\":\"%s\",\"mqtt_port\":%u,\"mqtt_user\":\"%s\","
        "\"mqtt_password_set\":%s,\"mqtt_prefix\":\"%s\",\"mqtt_connected\":%s,"
        "\"wifi_fallback\":%s,\"gateway\":\"%s\",\"version\":\"%s\","
        "\"ota_running\":\"%s\",\"ota_max_bytes\":%u,\"ota_busy\":%s,"
        "\"http_stack_free_min_bytes\":%u}",
        tw_node_id(), (unsigned)c.revision, name, ssid, host, c.p4_id, c.bssid,
        c.cal.known ? "true" : "false", c.zero_captured ? "true" : "false",
        s.raw_ready ? "true" : "false", s.stable ? "true" : "false", (long)s.raw, (long)s.spread,
        s.valid ? "true" : "false", weight, (unsigned)s.age_ms, link.wifi ? "true" : "false", link.ip,
        link.target_verified ? "true" : "false", link.selected ? "true" : "false",
        link.post_ok ? "true" : "false", note, (unsigned)esp_get_free_heap_size(),
        c.mqtt.enabled ? "true" : "false", c.mqtt.host, (unsigned)c.mqtt.port, mqtt_user,
        *c.mqtt.password ? "true" : "false", c.mqtt.discovery_prefix, tw_mqtt_connected() ? "true" : "false",
        link.heater_ap ? "true" : "false",link.gateway,TW_FIRMWARE_VERSION,
        tw_ota_running_label(),(unsigned)tw_ota_max_size(),tw_ota_busy() ? "true" : "false",
        (unsigned)uxTaskGetStackHighWaterMark(NULL)*(unsigned)sizeof(StackType_t));
    if (n < 0 || (size_t)n >= BODY_CAPACITY) {
        free(body); return reply(r, "500 Internal Server Error", "{\"ok\":false}");
    }
    const esp_err_t result = reply(r, "200 OK", body);
    free(body);
    return result;
}
static esp_err_t save_result(httpd_req_t *r, tw_config_t *c, uint32_t rev) {
    esp_err_t err = tw_config_save(c, rev);
    if (err == ESP_ERR_INVALID_STATE) return reply(r, "409 Conflict", "{\"ok\":false,\"error\":\"Stand geaendert; neu laden\"}");
    if (err != ESP_OK) return reply(r, "500 Internal Server Error", "{\"ok\":false,\"error\":\"Nicht gespeichert\"}");
    return reply(r, "200 OK", "{\"ok\":true}");
}
static esp_err_t save_config(httpd_req_t *r) {
    char body[768];
    if (!form(r, body, sizeof(body))) return ESP_OK;
    tw_config_t c;
    tw_config_get(&c);
    uint32_t revision;
    char password[65], clear[2];
    const bool valid = uintfield(body, "revision", &revision) &&
        tw_form_value(body, "name", c.name, sizeof(c.name)) &&
        tw_form_value(body, "ssid", c.ssid, sizeof(c.ssid)) &&
        tw_form_value(body, "host", c.host, sizeof(c.host)) &&
        tw_form_value(body, "p4_id", c.p4_id, sizeof(c.p4_id)) &&
        tw_form_value(body, "bssid", c.bssid, sizeof(c.bssid)) &&
        tw_form_value(body, "password", password, sizeof(password));
    if (!valid) return reply(r, "400 Bad Request", "{\"ok\":false,\"error\":\"Fehlendes/zu langes Feld\"}");
    if (*password) strlcpy(c.password, password, sizeof(c.password));
    if (tw_form_value(body, "clear_password", clear, sizeof(clear)) && !strcmp(clear, "1")) c.password[0] = 0;
    lower(c.p4_id); lower(c.bssid);
    if (!tw_config_valid(&c)) return reply(r, "400 Bad Request", "{\"ok\":false,\"error\":\"Ungueltige Einstellungen\"}");
    return save_result(r, &c, revision);
}
static esp_err_t calibration(httpd_req_t *r) {
    char body[256], action[16], confirm[2];
    if (!form(r, body, sizeof(body))) return ESP_OK;
    uint32_t revision;
    if (!uintfield(body, "revision", &revision) || !tw_form_value(body, "action", action, sizeof(action)) ||
        !tw_form_value(body, "confirm", confirm, sizeof(confirm)) || strcmp(confirm, "1"))
        return reply(r, "400 Bad Request", "{\"ok\":false,\"error\":\"Bestaetigung fehlt\"}");
    tw_config_t c;
    tw_config_get(&c);
    const tw_sample_t sample = tw_measure_get();
    if (!strcmp(action, "import")) {
        double zero, factor;
        if (!number(body, "zero", &zero) || !number(body, "factor", &factor) ||
            zero <= -8388608 || zero >= 8388607 || zero != trunc(zero))
            return reply(r, "400 Bad Request", "{\"ok\":false,\"error\":\"Ungueltige Kalibrierung\"}");
        c.cal = (tw_calibration_t){.known = true, .zero_raw = (int32_t)zero, .counts_per_kg = factor};
        c.zero_captured = false;
        if (!tw_calibration_valid(&c.cal)) return reply(r, "400 Bad Request", "{\"ok\":false}");
    } else if (!strcmp(action, "empty")) {
        if (!sample.raw_ready || !sample.stable)
            return reply(r, "409 Conflict", "{\"ok\":false,\"error\":\"Kein stabiler Rohwert\"}");
        c.cal = (tw_calibration_t){.zero_raw = sample.raw};
        c.zero_captured = true;
    } else if (!strcmp(action, "reference")) {
        double kg;
        if (!c.zero_captured || !sample.raw_ready || !sample.stable || !number(body, "kg", &kg) ||
            !tw_calibrate(c.cal.zero_raw, sample.raw, kg, &c.cal))
            return reply(r, "409 Conflict", "{\"ok\":false,\"error\":\"Leerplattform und stabile Referenz noetig\"}");
        c.zero_captured = false;
    } else if (!strcmp(action, "invalidate")) {
        c.cal = (tw_calibration_t){0}; c.zero_captured = false;
    } else return reply(r, "400 Bad Request", "{\"ok\":false}");
    return save_result(r, &c, revision);
}
static esp_err_t save_mqtt(httpd_req_t *r) {
    char body[1024], password[128], enabled[2], clear[2];
    if (!form(r, body, sizeof(body))) return ESP_OK;
    tw_config_t c;
    tw_config_get(&c);
    uint32_t revision, port;
    if (!uintfield(body,"revision",&revision) || !uintfield(body,"mqtt_port",&port) || port < 1 || port > 65535 ||
        !tw_form_value(body,"mqtt_enabled",enabled,sizeof(enabled)) || (strcmp(enabled,"0") && strcmp(enabled,"1")) ||
        !tw_form_value(body,"mqtt_host",c.mqtt.host,sizeof(c.mqtt.host)) ||
        !tw_form_value(body,"mqtt_user",c.mqtt.username,sizeof(c.mqtt.username)) ||
        !tw_form_value(body,"mqtt_password",password,sizeof(password)) ||
        !tw_form_value(body,"mqtt_prefix",c.mqtt.discovery_prefix,sizeof(c.mqtt.discovery_prefix)))
        return reply(r,"400 Bad Request","{\"ok\":false,\"error\":\"Ungueltiges MQTT-Formular\"}");
    c.mqtt.enabled = !strcmp(enabled,"1"); c.mqtt.port = (uint16_t)port;
    if (*password) strlcpy(c.mqtt.password,password,sizeof(c.mqtt.password));
    if (tw_form_value(body,"clear_mqtt_password",clear,sizeof(clear)) && !strcmp(clear,"1")) c.mqtt.password[0] = 0;
    if (!tw_config_valid(&c)) return reply(r,"400 Bad Request","{\"ok\":false,\"error\":\"Ungueltige MQTT-Einstellungen\"}");
    return save_result(r,&c,revision);
}
static void reboot_task(void *unused) {
    (void)unused;
    vTaskDelay(pdMS_TO_TICKS(1000));
    esp_restart();
}
static esp_err_t restart(httpd_req_t *r) {
    char body[32], confirm[2];
    if (!form(r, body, sizeof(body))) return ESP_OK;
    if (!tw_form_value(body, "confirm", confirm, sizeof(confirm)) || strcmp(confirm, "1"))
        return reply(r, "400 Bad Request", "{\"ok\":false}");
    if (xTaskCreate(reboot_task, "restart", 2048, NULL, 2, NULL) != pdPASS)
        return reply(r, "503 Service Unavailable", "{\"ok\":false}");
    return reply(r, "200 OK", "{\"ok\":true}");
}
static esp_err_t ota_upload(httpd_req_t *r) {
    if (!access(r)) return ESP_FAIL;
    return tw_ota_handle(r);
}
static esp_err_t ota_factory(httpd_req_t *r) {
    char body[32], confirm[2];
    if (!form(r,body,sizeof(body))) return ESP_FAIL;
    if (!tw_form_value(body,"confirm",confirm,sizeof(confirm)) || strcmp(confirm,"1"))
        return reply(r,"400 Bad Request","{\"ok\":false,\"error\":\"Bestaetigung fehlt\"}");
    return tw_ota_factory(r);
}
esp_err_t tw_web_start(void) {
    httpd_handle_t server = NULL;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.stack_size = 5120;
    config.max_open_sockets = 3;
    config.max_uri_handlers = 8;
    config.recv_wait_timeout = 3;
    config.send_wait_timeout = 3;
    esp_err_t err = httpd_start(&server, &config);
    if (err != ESP_OK) return err;
    const httpd_uri_t handlers[] = {
        {.uri = "/", .method = HTTP_GET, .handler = home},
        {.uri = "/api/status", .method = HTTP_GET, .handler = status},
        {.uri = "/api/config", .method = HTTP_POST, .handler = save_config},
        {.uri = "/api/calibration", .method = HTTP_POST, .handler = calibration},
        {.uri = "/api/mqtt", .method = HTTP_POST, .handler = save_mqtt},
        {.uri = "/api/restart", .method = HTTP_POST, .handler = restart},
        {.uri = "/api/ota", .method = HTTP_POST, .handler = ota_upload},
        {.uri = "/api/ota/factory", .method = HTTP_POST, .handler = ota_factory},
    };
    for (unsigned i = 0; i < sizeof(handlers)/sizeof(*handlers); ++i) {
        err = httpd_register_uri_handler(server, &handlers[i]);
        if (err != ESP_OK) { httpd_stop(server); return err; }
    }
    return ESP_OK;
}
