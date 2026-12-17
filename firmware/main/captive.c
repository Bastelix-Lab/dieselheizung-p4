#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include "lwip/inet.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_netif.h"
#include "esp_log.h"
#include "captive.h"

static const char *TAG = "captive";

#define DNS_PORT        53
#define DNS_TTL         60          // Sekunden; kurz, damit nach dem Wechsel
                                    // ins Heimnetz nichts haengen bleibt
#define PAKET_MAX       512         // klassisches DNS ueber UDP

static TaskHandle_t s_task;
static int          s_sock = -1;
static volatile bool s_laeuft;

// DNS-Kopf nach RFC 1035, alle Felder in Netzwerk-Byteorder.
typedef struct __attribute__((packed)) {
    uint16_t id;
    uint16_t flags;
    uint16_t qdcount;
    uint16_t ancount;
    uint16_t nscount;
    uint16_t arcount;
} dns_kopf_t;

// Die Antwort verweist per Namenszeiger auf die Frage im selben Paket
// (0xC00C = Offset 12), spart das erneute Kodieren des Namens.
typedef struct __attribute__((packed)) {
    uint16_t name_zeiger;
    uint16_t typ;
    uint16_t klasse;
    uint32_t ttl;
    uint16_t rdlength;
    uint32_t adresse;
} dns_antwort_t;

// Sucht das Ende des Fragenamens (Folge von Laengen-Bytes, mit 0 beendet)
// und liefert den Offset hinter QNAME/QTYPE/QCLASS. 0 = unbrauchbar.
static size_t frage_laenge(const uint8_t *p, size_t len) {
    size_t i = sizeof(dns_kopf_t);
    while (i < len && p[i] != 0) {
        if ((p[i] & 0xC0) != 0) return 0;       // Zeiger in der Frage: nicht erwartet
        i += p[i] + 1;
    }
    if (i >= len) return 0;
    i += 1 + 4;                                  // Null-Byte + QTYPE + QCLASS
    return (i <= len) ? i : 0;
}

static uint32_t eigene_adresse(void) {
    esp_netif_t *ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
    esp_netif_ip_info_t ip;
    if (ap && esp_netif_get_ip_info(ap, &ip) == ESP_OK && ip.ip.addr)
        return ip.ip.addr;                       // schon in Netzwerk-Byteorder
    return ipaddr_addr("192.168.4.1");            // Vorgabe des AP-Netifs
}

static void dns_task(void *arg) {
    uint8_t              paket[PAKET_MAX];
    struct sockaddr_in   von;
    socklen_t            von_len;

    struct sockaddr_in bind_adr = {
        .sin_family      = AF_INET,
        .sin_port        = htons(DNS_PORT),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };

    s_sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s_sock < 0) {
        ESP_LOGE(TAG, "Socket nicht angelegt (errno %d) — Portal aus", errno);
        s_laeuft = false;
        s_task = NULL;
        vTaskDelete(NULL);
        return;
    }
    if (bind(s_sock, (struct sockaddr *)&bind_adr, sizeof(bind_adr)) < 0) {
        ESP_LOGE(TAG, "Port %d belegt (errno %d) — Portal aus", DNS_PORT, errno);
        close(s_sock);
        s_sock = -1;
        s_laeuft = false;
        s_task = NULL;
        vTaskDelete(NULL);
        return;
    }

    ESP_LOGI(TAG, "Portal laeuft — jede Namensanfrage zeigt auf dieses Geraet");

    while (s_laeuft) {
        von_len = sizeof(von);
        int n = recvfrom(s_sock, paket, sizeof(paket), 0,
                         (struct sockaddr *)&von, &von_len);
        if (n < (int)sizeof(dns_kopf_t)) continue;

        dns_kopf_t *k = (dns_kopf_t *)paket;
        if (k->flags & htons(0x8000)) continue;          // schon eine Antwort
        if (k->qdcount != htons(1))   continue;          // nur einfache Fragen

        size_t frage_ende = frage_laenge(paket, (size_t)n);
        if (frage_ende == 0) continue;
        if (frage_ende + sizeof(dns_antwort_t) > sizeof(paket)) continue;

        // Nur Adressfragen (A) beantworten; alles andere still verwerfen,
        // damit z. B. IPv6-Anfragen nicht mit einer A-Antwort verwirren.
        uint16_t qtyp;
        memcpy(&qtyp, paket + frage_ende - 4, sizeof(qtyp));
        if (qtyp != htons(1)) continue;

        k->flags   = htons(0x8180);      // Antwort, rekursiv verfuegbar
        k->ancount = htons(1);
        k->nscount = 0;
        k->arcount = 0;

        dns_antwort_t a = {
            .name_zeiger = htons(0xC00C),
            .typ         = htons(1),
            .klasse      = htons(1),
            .ttl         = htonl(DNS_TTL),
            .rdlength    = htons(4),
            .adresse     = eigene_adresse(),
        };
        memcpy(paket + frage_ende, &a, sizeof(a));

        sendto(s_sock, paket, frage_ende + sizeof(a), 0,
               (struct sockaddr *)&von, von_len);
    }

    if (s_sock >= 0) { close(s_sock); s_sock = -1; }
    s_task = NULL;
    vTaskDelete(NULL);
}

void captive_start(void) {
    if (s_laeuft) return;
    s_laeuft = true;
    if (xTaskCreate(dns_task, "captive_dns", 3072, NULL, 4, &s_task) != pdPASS) {
        ESP_LOGE(TAG, "Task nicht angelegt — Portal aus");
        s_laeuft = false;
    }
}

void captive_stop(void) {
    if (!s_laeuft) return;
    s_laeuft = false;
    // Der Task haengt in recvfrom; das Schliessen weckt ihn auf.
    if (s_sock >= 0) shutdown(s_sock, SHUT_RDWR);
}
