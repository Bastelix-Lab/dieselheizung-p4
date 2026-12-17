"""Exercise the production Wi-Fi manager with scripted time and SDK events."""
from pathlib import Path
import subprocess
import tempfile

source = (Path(__file__).resolve().parents[1] / "firmware/main/wifi.c").read_text()


def section(start, end):
    return source[source.index(start):source.index(end)]


config = section("#define RECONNECT_PAUSE_MS", "typedef enum")
config += section("#define STA_HAT_IP", "static void hotspot_starten")
locks = section("bool wifi_ota_sperren", "static void router_ping_fertig")
manager = section("static void router_ping_auswerten", "// Nur der Standard-Event-Loop")

harness = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdatomic.h>
#include <setjmp.h>
#include <stdio.h>
#define ESP_OK 0
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define pdTRUE 1
#define pdMS_TO_TICKS(ms) (ms)
#define portMAX_DELAY UINT32_MAX
typedef unsigned TickType_t;
typedef int esp_err_t;
typedef void *esp_ping_handle_t;
typedef struct { struct { uint32_t addr; } ip, gw; } esp_netif_ip_info_t;
typedef struct { int rssi; } wifi_ap_record_t;
enum { LAGE_STA, LAGE_HOTSPOT } s_lage;
static bool s_will_verbinden = true;
static int s_scan_mutex = 1;
static bool scan_locked, scan_busy;
static void *s_sta_netif = &s_scan_mutex;
static atomic_uint s_sta_stand;
static atomic_flag s_ota_oder_wlan = ATOMIC_FLAG_INIT;
static int connections, disconnections;
static jmp_buf finished;
static struct step {
    int64_t ms;
    unsigned bits;
    unsigned ip;
    int connects, disconnects;
    bool ota, scan;
} const *steps;
static int heimnetz_gut, heimnetz_eingriffe, rpc_meldungen, rueckkehr;
static unsigned pos, count;
static int64_t now;
static unsigned ip;

static void xTaskNotifyWait(unsigned clear, unsigned clear_exit, uint32_t *bits,
                            TickType_t pause) {
    if (pos) {
        assert(connections == steps[pos - 1].connects);
        assert(disconnections == steps[pos - 1].disconnects);
        assert(!scan_locked);
    }
    if (pos == count) longjmp(finished, 1);
    const struct step *s = &steps[pos++];
    *bits = s->bits;
    now = s->ms;
    ip = s->ip;
    if (*bits & (NOTIFY_GETRENNT | NOTIFY_IP)) {
        unsigned generation = (s_sta_stand + 2) & ~STA_HAT_IP;
        s_sta_stand = generation | (ip ? STA_HAT_IP : 0);
    }
    if (s->ota) atomic_flag_test_and_set(&s_ota_oder_wlan);
    else atomic_flag_clear(&s_ota_oder_wlan);
    scan_busy = s->scan;
}

static int xSemaphoreTake(int sem, int ticks) {
    if (scan_busy) return 0;
    assert(!scan_locked);
    scan_locked = true;
    return pdTRUE;
}
static void xSemaphoreGive(int sem) { assert(scan_locked); scan_locked = false; }
static int64_t esp_timer_get_time(void) { return now * 1000; }
static bool esp_netif_is_netif_up(void *netif) { return ip != 0; }
static int esp_netif_get_ip_info(void *netif, esp_netif_ip_info_t *info) {
    info->ip.addr = ip ? 42 : 0;
    info->gw.addr = ip;
    return ESP_OK;
}
static int esp_wifi_sta_get_ap_info(wifi_ap_record_t *ap) {
    assert(scan_locked && !steps[pos - 1].ota);
    return -1;
}
static void heater_state_set_wifi(bool active, int rssi) { assert(false); }
static int esp_wifi_connect(void) { assert(scan_locked); connections++; return ESP_OK; }
static int esp_wifi_disconnect(void) { assert(scan_locked); disconnections++; return ESP_OK; }
static void hotspot_starten(void) { s_lage = LAGE_HOTSPOT; }
static int waechter_schritte;
static void c6_waechter_schritt(void) { waechter_schritte++; }
static void c6_heimnetz(bool gesund) { if (gesund) heimnetz_gut++; else heimnetz_eingriffe++; }
static void c6_rpc(esp_err_t err) { assert(scan_locked); rpc_meldungen++; }
static void zurueck_ins_heimnetz(void) { assert(scan_locked && s_lage == LAGE_HOTSPOT); s_lage = LAGE_STA; rueckkehr++; }
'''

ping = r'''
static void router_ping_starten(router_ping_t *p, uint32_t gw, unsigned stand) {
    if (p->laeuft) return;
    if (p->ziel != gw) *p = (router_ping_t){ .ziel = gw };
    p->sta_stand = stand;
    p->laeuft = true;
}
'''

cases = r'''
static void run_in(const struct step *script, unsigned n, int lage) {
    steps = script;
    count = n;
    pos = connections = disconnections = 0;
    heimnetz_gut = heimnetz_eingriffe = rpc_meldungen = rueckkehr = waechter_schritte = 0;
    s_sta_stand = 0;
    s_lage = lage;
    if (!setjmp(finished)) mgr_task(NULL);
}
static void run(const struct step *script, unsigned n) { run_in(script, n, LAGE_STA); }

#define OK NOTIFY_PING_OK
#define TIMEOUT NOTIFY_PING_FEHLER
#define STEP(ms, bits, ip, connects, disconnects) {ms, bits, ip, connects, disconnects, false, false}
#define RUN(script) run(script, sizeof(script) / sizeof(*script))

int main(void) {
    const struct step no_ip[] = {
        STEP(1000, NOTIFY_START, 0, 1, 0),
        STEP(1050, NOTIFY_START, 0, 1, 0), // ESP-Hosted kann das Ereignis doppelt melden
        STEP(45999, 0, 0, 1, 0),
        {46000, 0, 0, 1, 0, true, false}, // OTA
        {47000, 0, 0, 1, 0, false, true}, // WLAN-Scan
        STEP(48000, 0, 0, 1, 1),
        STEP(49000, NOTIFY_GETRENNT, 0, 1, 1),
        STEP(51000, 0, 0, 2, 1),
        STEP(120000, 0, 0, 2, 1),         // Sperrfrist nach dem Watchdog
        STEP(168000, 0, 0, 2, 2),
        STEP(171000, 0, 0, 3, 2),
        STEP(172000, NOTIFY_IP, 1, 3, 2),
        STEP(173000, OK, 1, 3, 2),
        STEP(230000, 0, 1, 3, 2),
    };
    RUN(no_ip);

    const struct step gateway[] = {
        STEP(1000, NOTIFY_START, 0, 1, 0),
        STEP(2000, NOTIFY_IP, 1, 1, 0),
        STEP(3500, TIMEOUT, 1, 1, 0),    // Router muss erst einmal antworten
        STEP(17000, 0, 1, 1, 0),
        STEP(18500, TIMEOUT, 1, 1, 0),
        STEP(32000, 0, 1, 1, 0),
        STEP(33500, TIMEOUT, 1, 1, 0),
        STEP(47000, 0, 1, 1, 0),
        STEP(47500, OK, 1, 1, 0),
        STEP(62000, 0, 1, 1, 0),
        STEP(63500, TIMEOUT, 1, 1, 0),
        STEP(77000, 0, 1, 1, 0),
        STEP(77500, OK, 1, 1, 0),         // Erfolg setzt die Fehlerserie zurueck
        STEP(92000, 0, 1, 1, 0),
        STEP(93500, TIMEOUT, 1, 1, 0),
        STEP(107000, 0, 1, 1, 0),
        STEP(108500, TIMEOUT, 1, 1, 0),
        STEP(122000, 0, 1, 1, 0),
        STEP(123500, NOTIFY_IP | TIMEOUT, 1, 1, 0), // alte Probe nach Netzwechsel
        STEP(125000, TIMEOUT, 1, 1, 0),
        STEP(138500, 0, 1, 1, 0),
        STEP(140000, TIMEOUT, 1, 1, 0),
        STEP(153500, 0, 1, 1, 0),
        STEP(155000, TIMEOUT, 1, 1, 1),
        STEP(158000, 0, 1, 2, 1),         // auch ohne Disconnect-Event
    };
    RUN(gateway);
    assert(heimnetz_eingriffe == 1 && heimnetz_gut >= 2);
    assert(rpc_meldungen > connections + disconnections);   // plus RSSI-Abfragen

    // Eine Router-Probe, deren Ende nie kommt, darf den Watchdog nicht
    // abschalten: sie zaehlt nach ROUTER_PING_HAENGT_MS als Ausfall.
    const struct step haengt[] = {
        STEP(1000, NOTIFY_START, 0, 1, 0),
        STEP(2000, NOTIFY_IP, 1, 1, 0),
        STEP(3000, OK, 1, 1, 0),
        STEP(17000, 0, 1, 1, 0),           // Probe startet, Ende bleibt aus
        STEP(28400, 0, 1, 1, 0),
        STEP(28500, 0, 1, 1, 0),           // haengt -> Ausfall 1
        STEP(32000, 0, 1, 1, 0),
        STEP(43500, 0, 1, 1, 0),           // Ausfall 2
        STEP(47000, 0, 1, 1, 0),
        STEP(58500, 0, 1, 1, 1),           // Ausfall 3 -> Watchdog trennt
        STEP(61500, 0, 1, 2, 1),
    };
    RUN(haengt);
    assert(heimnetz_eingriffe == 1);

    // Rueckfall-Hotspot endet, sobald das Heimnetz wieder eine Adresse gibt.
    const struct step rueck[] = {
        STEP(1000, NOTIFY_START, 0, 1, 0),
        STEP(5000, NOTIFY_IP, 1, 1, 0),
        STEP(6000, 0, 1, 1, 0),
        STEP(7000, NOTIFY_GETRENNT, 0, 1, 0),
        STEP(10000, 0, 0, 2, 0),           // wieder 3 s statt 5 min
    };
    run_in(rueck, sizeof(rueck) / sizeof(*rueck), LAGE_HOTSPOT);
    assert(rueckkehr == 1 && s_lage == LAGE_STA);

    // Der C6-Waechter laeuft in jedem Takt, vor allem anderen.
    assert(waechter_schritte == (int)(sizeof(rueck) / sizeof(*rueck)));
    puts("OK: WLAN-Watchdog, DHCP, Router-Proben, haengende Probe, Hotspot-Rueckkehr, "
         "C6-Waechter-Takt, Netzwechsel, OTA und Scan");
}
'''

with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    c = tmp / "wifi.c"
    c.write_text(config + harness + locks + ping + manager + cases)
    subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-Wno-unused-parameter", str(c), "-o", str(tmp / "wifi")], check=True)
    subprocess.run([str(tmp / "wifi")], check=True)
