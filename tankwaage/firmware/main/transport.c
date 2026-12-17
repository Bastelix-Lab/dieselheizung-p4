#include "transport.h"
#include "scale_config.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <netdb.h>
#include <arpa/inet.h>
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/task.h"

typedef struct { char body[257]; size_t used; bool overflow; } response_t;
static const char *TAG = "tank_direct";

static esp_err_t response_event(esp_http_client_event_t *event) {
    response_t *r = event->user_data;
    if (event->event_id == HTTP_EVENT_ON_DATA && event->data_len > 0) {
        if ((size_t)event->data_len > sizeof(r->body) - 1 - r->used) {
            r->overflow = true;
            return ESP_FAIL;
        }
        memcpy(r->body + r->used, event->data, (size_t)event->data_len);
        r->used += (size_t)event->data_len;
        r->body[r->used] = 0;
    }
    return ESP_OK;
}
static bool request(const char *url, const char *payload, tw_ack_t *ack) {
    response_t response = {0};
    esp_http_client_config_t config = {.url = url,
        .method = payload ? HTTP_METHOD_POST : HTTP_METHOD_GET,
        .timeout_ms = 4000, .disable_auto_redirect = true,
        .buffer_size = 512, .buffer_size_tx = 512,
        .event_handler = response_event, .user_data = &response};
    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (!client) return false;
    esp_http_client_set_header(client, "Connection", "close");
    if (payload) {
        esp_http_client_set_header(client, "Content-Type", "application/json");
        esp_http_client_set_post_field(client, payload, (int)strlen(payload));
    }
    // SDK v3.4 needs our hash-checked build-only redirect-guard correction:
    // otherwise disable_auto_redirect rejects even status 200. Keep this flag
    // enabled: never send identity or measurements to an HTTP redirect target.
    const esp_err_t err = esp_http_client_perform(client);
    const bool complete = esp_http_client_is_complete_data_received(client);
    const int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);
    return err == ESP_OK && status == 200 && complete && !response.overflow &&
           tw_ack_parse(response.body, response.used, ack);
}
static void urlencode(const char *name, char out[73]) {
    static const char hex[] = "0123456789ABCDEF";
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)name; *p; ++p) {
        if (isalnum(*p) || *p == '-' || *p == '_' || *p == '.' || *p == '~') out[n++] = (char)*p;
        else { out[n++] = '%'; out[n++] = hex[*p >> 4]; out[n++] = hex[*p & 15]; }
    }
    out[n] = 0;
}
static bool resolve_host(const char *host, char ip[16]) {
    struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_STREAM};
    struct addrinfo *found = NULL;
    if (getaddrinfo(host, "80", &hints, &found) || !found) return false;
    const struct sockaddr_in *address = (const struct sockaddr_in *)found->ai_addr;
    const bool ok = inet_ntop(AF_INET, &address->sin_addr, ip, 16) != NULL;
    freeaddrinfo(found);
    return ok;
}
static unsigned send_once(const tw_config_t *c) {
    tw_link_t link;
    tw_link_get(&link);
    const char *host=link.heater_ap ? link.gateway : c->host;
    if (!link.wifi || !*host || !tw_hex_id(c->p4_id, 6)) {
        tw_link_sender(false, false, false, "WLAN/P4-Ziel noch nicht eingerichtet");
        return 10;
    }
    char url[224], name[73], address[16];
    // Resolve once and pin the concrete IPv4 address for this GET/POST pair.
    // A multi-address hostname must not select a different P4 for the POST.
    if (!resolve_host(host, address)) {
        tw_link_sender(false, false, false, "P4-Adresse nicht aufloesbar");
        return 30;
    }
    urlencode(c->name, name);
    int n = snprintf(url, sizeof(url), "http://%s/api/tankwaage?id=%s&name=%s", address, tw_node_id(), name);
    if (n < 0 || (size_t)n >= sizeof(url)) return 30;
    tw_ack_t ack;
    if (!request(url, NULL, &ack)) {
        tw_link_sender(false, false, false, "P4-Antwort fehlt/ungueltig");
        return 30;
    }
    // The explicit identity is mandatory even with a configured IP or BSSID.
    if (!ack.ok || strcmp(ack.p4_id, c->p4_id)) {
        tw_link_sender(false, false, false, "P4-ID stimmt nicht; kein Messwert gesendet");
        return 30;
    }
    if (!ack.selected) {
        tw_link_sender(true, false, false, "Am P4 noch nicht als Tankwaage ausgewaehlt");
        return 30;
    }
    if (tw_config_revision() != c->revision) return 1;
    tw_link_t current_link;
    tw_link_get(&current_link);
    if (!current_link.wifi || current_link.heater_ap != link.heater_ap ||
        strcmp(current_link.ip,link.ip) || strcmp(current_link.gateway,link.gateway)) return 1;
    // Sample after the GET, so a sensor that failed during HTTP cannot send
    // its previously good cached weight. Invalid is always explicit null.
    const tw_sample_t sample = tw_measure_get();
    char payload[256];
    n = tw_payload(payload, sizeof(payload), tw_node_id(), c->name, sample.valid, sample.gross_kg);
    if (n < 0 || (size_t)n >= sizeof(payload)) return 30;
    snprintf(url, sizeof(url), "http://%s/api/tankwaage", address);
    const bool good = request(url, payload, &ack) && ack.ok && ack.selected && ack.accepted && !strcmp(ack.p4_id, c->p4_id);
    tw_link_sender(true, true, good, good ? (sample.valid ? "Bruttogewicht bestaetigt" : "Sensorausfall bestaetigt") : "Messmeldung nicht bestaetigt");
    if (!good) ESP_LOGW(TAG, "P4 did not accept measurement/status; retry after 10s");
    return 10;
}
void tw_sender_task(void *unused) {
    (void)unused;
    for (;;) {
        tw_config_t config;
        tw_config_get(&config);
        const unsigned wait = send_once(&config);
        for (unsigned s = 0; s < wait; ++s) {
            vTaskDelay(pdMS_TO_TICKS(1000));
            if (tw_config_revision() != config.revision) break;
        }
    }
}
