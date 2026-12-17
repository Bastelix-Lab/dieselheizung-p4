#include <stdatomic.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_wifi.h"          // unter esp_wifi_remote die gewohnte API
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_attr.h"
#include "esp_hosted.h"         // Heartbeat, Neuaufbau, Ereignisse des C6
#include "ping/ping_sock.h"
#include "c6_waechter.h"
#include "logbuch.h"
#include "esp_heap_caps.h"
#include "controller.h"
#include "tankstand.h"
#include "heater_state.h"
#include "webserver.h"
#include "captive.h"
#include "wifi.h"
#include "app_config.h"
#include "settings.h"
#include "zeit.h"
#include "mqtt.h"
#include "mdns.h"

static const char *TAG = "wifi";

// Hotspot-Betrieb (Camping, kein Heim-WLAN in Reichweite) und zugleich der
// Rueckfall, wenn das gespeicherte Netz nicht erreichbar ist. Die Zugangsdaten
// stehen bewusst im Klartext hier: der AP gehoert zum Geraet und wird auf dem
// Display angezeigt. Nachbauer koennen sie in app_config.h ueberschreiben.
#ifndef APP_AP_SSID
#define APP_AP_SSID     "Dieselheizung"
#endif
#ifndef APP_AP_PASS
#define APP_AP_PASS     "heizung12"     // WPA2 verlangt mindestens 8 Zeichen
#endif
// Wunschkanal des eigenen AP. Gilt nur, solange die Station nicht verbunden
// ist: AP und Station teilen sich den einen Funk im C6, im Heimnetz-Betrieb
// zieht der AP also zwangslaeufig auf den Kanal des Routers um. Wer sich
// anmelden will, muss deshalb suchen statt einen Kanal anzunehmen.
#define AP_KANAL        6
// Zwei Raumfuehler, ein Handy zur Bedienung, Reserve. Vorher 4 — knapp,
// seit der AP dauerhaft laeuft und die Fuehler ihn belegen.
#define AP_MAX_CLIENTS  8

// Wie lange auf das gespeicherte Netz gewartet wird, bevor der Hotspot kommt.
// Beim Kaltstart kurz (der Nutzer steht davor), nach einer Trennung im Betrieb
// deutlich laenger — ein Router-Neustart soll die Bedienung nicht umwerfen.
#define RECONNECT_PAUSE_MS      3000
#define VERSUCHE_BIS_AP_START   10      // ~30 s
#define VERSUCHE_BIS_AP_SPAETER 40      // ~2 min
// Im Hotspot-Rueckfall weiter nach dem Heimnetz schauen: der AP bleibt dabei
// stehen (APSTA), das Geraet ist also nie unerreichbar.
#define STA_NACHFASSEN_MS       (5 * 60 * 1000)
#define OHNE_IP_MAX_MS          45000
#define ROUTER_PING_MS          15000
#define ROUTER_TIMEOUT_MS       1500
#define ROUTER_AUSFAELLE        3
#define WATCHDOG_PAUSE_MS       120000
// Bleibt das Ende einer Router-Probe so lange aus, haengt sie (z. B. weil der
// Sendeweg zum C6 steht). Sie zaehlt dann als Ausfall, statt den Watchdog
// stumm abzuschalten.
#define ROUTER_PING_HAENGT_MS   (ROUTER_TIMEOUT_MS + 10000)

typedef enum { LAGE_AUS, LAGE_STA, LAGE_HOTSPOT } lage_t;

static _Atomic lage_t     s_lage = LAGE_AUS;
static atomic_bool        s_will_verbinden;
// Unterstes Bit: Station hat IPv4. Die restlichen Bits zaehlen Netzwechsel,
// damit eine alte Ping-Antwort nach Neuverbindung nicht mehr gewertet wird.
static atomic_uint        s_sta_stand;
static atomic_flag        s_ota_oder_wlan = ATOMIC_FLAG_INIT;
static esp_netif_t       *s_sta_netif;
static TaskHandle_t       s_mgr;
static SemaphoreHandle_t  s_scan_mutex;

#define STA_HAT_IP         1u
#define NOTIFY_START       (1u << 0)
#define NOTIFY_GETRENNT    (1u << 1)
#define NOTIFY_IP          (1u << 2)
#define NOTIFY_PING_OK     (1u << 3)
#define NOTIFY_PING_FEHLER (1u << 4)
#define NOTIFY_C6          (1u << 5)

static void hotspot_starten(void);
// C6-Waechter (Definitionen hinter mgr_task).
static void c6_waechter_schritt(void);
static void lage_herstellen(const char *ssid);
static void c6_heimnetz(bool gesund);
static void c6_rpc(esp_err_t err);
static void zurueck_ins_heimnetz(void);
static void ap_konfigurieren(bool versteckt);

static void melden(uint32_t bit) {
    if (s_mgr) xTaskNotify(s_mgr, bit, eSetBits);
}

bool wifi_ota_sperren(void) {
    return !atomic_flag_test_and_set(&s_ota_oder_wlan);
}

void wifi_ota_freigeben(void) {
    atomic_flag_clear(&s_ota_oder_wlan);
}

static bool sta_aenderung_sperren(void) {
    if (!wifi_ota_sperren()) return false;
    if (s_scan_mutex && xSemaphoreTake(s_scan_mutex, 0) != pdTRUE) {
        wifi_ota_freigeben();
        return false;
    }
    return true;
}

static void sta_aenderung_freigeben(void) {
    if (s_scan_mutex) xSemaphoreGive(s_scan_mutex);
    wifi_ota_freigeben();
}

typedef struct {
    esp_ping_handle_t session;
    uint32_t ziel;
    unsigned sta_stand;
    unsigned ausfaelle;
    bool router_bekannt;
    bool laeuft;
} router_ping_t;

static void router_ping_fertig(esp_ping_handle_t ping, void *arg) {
    uint32_t empfangen = 0;
    esp_ping_get_profile(ping, ESP_PING_PROF_REPLY, &empfangen, sizeof(empfangen));
    melden(empfangen ? NOTIFY_PING_OK : NOTIFY_PING_FEHLER);
}

static void router_ping_starten(router_ping_t *p, uint32_t gateway, unsigned stand) {
    if (p->laeuft) return;
    if (p->ziel != gateway) {
        if (p->session) esp_ping_delete_session(p->session);
        *p = (router_ping_t){ .ziel = gateway };
    }
    if (!gateway) return;
    if (!p->session) {
        const int index = esp_netif_get_netif_impl_index(s_sta_netif);
        if (index <= 0) return;
        esp_ping_config_t config = ESP_PING_DEFAULT_CONFIG();
        config.count = 1;
        config.interval_ms = 0;
        config.timeout_ms = ROUTER_TIMEOUT_MS;
        config.interface = (uint32_t)index;
        IP_ADDR4(&config.target_addr, 0, 0, 0, 0);
        ip4_addr_set_u32(ip_2_ip4(&config.target_addr), gateway);
        const esp_ping_callbacks_t callbacks = { .on_ping_end = router_ping_fertig };
        const esp_err_t err = esp_ping_new_session(&config, &callbacks, &p->session);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "WLAN-Watchdog: Router-Pruefung nicht bereit: %s", esp_err_to_name(err));
            return;
        }
    }
    p->sta_stand = stand;
    p->laeuft = esp_ping_start(p->session) == ESP_OK;
}

static void router_ping_auswerten(router_ping_t *p, bool passend, bool antwort) {
    p->laeuft = false;
    if (!passend) return;
    if (antwort) {
        p->router_bekannt = true;
        p->ausfaelle = 0;
        c6_heimnetz(true);
    } else if (p->router_bekannt && p->ausfaelle < ROUTER_AUSFAELLE) {
        p->ausfaelle++;
    }
}

static const char *watchdog_grund(bool hat_ip, bool hotspot, int64_t ohne_ip_ms,
                                  unsigned router_ausfaelle) {
    if (hat_ip && router_ausfaelle >= ROUTER_AUSFAELLE) return "Router antwortet nicht";
    if (!hat_ip && !hotspot && ohne_ip_ms >= OHNE_IP_MAX_MS) return "keine IPv4-Adresse";
    return NULL;
}

// ESP-Hosted-RPCs koennen mehrere Sekunden blockieren. Auch RSSI und
// Nachfassen gehoeren deshalb hierher, fern vom gemeinsamen esp_timer-Task
// (dort laeuft der Bus-Watchdog) und vom WLAN-Ereignis-Handler. Ebenso der
// C6-Waechter: er laeuft in jeder Betriebsart, denn auch der AP fuer den
// Raumfuehler haengt am C6.
static void mgr_task(void *arg) {
    router_ping_t ping = {0};
    int64_t verbinden_ab = 0, ip_fehlt_seit = 0, ping_ab = 0, rssi_ab = 0;
    int64_t watchdog_ab = 0, ping_seit = 0;
    unsigned letzter_sta_stand = 0;
    int fehlversuche = 0;
    bool sta_gestartet = false, war_verbunden = false, watchdog_getrennt = false;

    for (;;) {
        uint32_t bits = 0;
        xTaskNotifyWait(0, UINT32_MAX, &bits, pdMS_TO_TICKS(1000));
        c6_waechter_schritt();
        if (!s_will_verbinden) continue;

        const int64_t jetzt = esp_timer_get_time() / 1000;
        const unsigned stand = atomic_load(&s_sta_stand);
        esp_netif_ip_info_t ip = {0};
        const bool hat_ip = (stand & STA_HAT_IP) && s_sta_netif &&
                            esp_netif_is_netif_up(s_sta_netif) &&
                            esp_netif_get_ip_info(s_sta_netif, &ip) == ESP_OK && ip.ip.addr;
        const bool hotspot = s_lage == LAGE_HOTSPOT;

        if (stand != letzter_sta_stand) {
            letzter_sta_stand = stand;
            ping.ausfaelle = 0;
            ip_fehlt_seit = jetzt;
            if (hat_ip) {
                war_verbunden = true;
                fehlversuche = 0;
                if (!watchdog_getrennt) verbinden_ab = 0;
                ping_ab = jetzt;
                rssi_ab = jetzt;
                c6_heimnetz(true);
            }
        }
        if ((bits & NOTIFY_START) && !sta_gestartet) {
            sta_gestartet = true;
            ip_fehlt_seit = jetzt;
            if (!hat_ip) verbinden_ab = jetzt;
        }
        // Rueckfall in den Hotspot beendet sich, sobald das Heimnetz wieder
        // eine Adresse vergibt: AP verstecken, Portal aus, normale Fristen.
        if (hotspot && hat_ip && sta_aenderung_sperren()) {
            zurueck_ins_heimnetz();
            verbinden_ab = 0;
            sta_aenderung_freigeben();
            continue;
        }
        if (!hat_ip && hotspot && !verbinden_ab) verbinden_ab = jetzt + STA_NACHFASSEN_MS;
        if (!hat_ip && !hotspot && (bits & NOTIFY_GETRENNT) && !watchdog_getrennt) {
            fehlversuche++;
            verbinden_ab = jetzt + RECONNECT_PAUSE_MS;
            ESP_LOGW(TAG, "Heimnetz getrennt (%d/%d)", fehlversuche,
                     war_verbunden ? VERSUCHE_BIS_AP_SPAETER : VERSUCHE_BIS_AP_START);
        }
        if (bits & (NOTIFY_PING_OK | NOTIFY_PING_FEHLER)) {
            router_ping_auswerten(&ping, hat_ip && ping.sta_stand == stand &&
                                 ping.ziel == ip.gw.addr, bits & NOTIFY_PING_OK);
        }
        if (ping.laeuft && jetzt - ping_seit >= ROUTER_PING_HAENGT_MS) {
            ESP_LOGW(TAG, "WLAN-Watchdog: Router-Pruefung haengt — zaehlt als Ausfall");
            router_ping_auswerten(&ping, hat_ip && ping.sta_stand == stand &&
                                 ping.ziel == ip.gw.addr, false);
        }
        if (!sta_gestartet) continue;

        if (verbinden_ab && jetzt >= verbinden_ab && stand == atomic_load(&s_sta_stand) &&
            sta_aenderung_sperren()) {
            const int grenze = war_verbunden ? VERSUCHE_BIS_AP_SPAETER : VERSUCHE_BIS_AP_START;
            if (!hotspot && fehlversuche >= grenze && !watchdog_getrennt) {
                ESP_LOGW(TAG, "%d Versuche erfolglos — wechsle in den Hotspot", fehlversuche);
                hotspot_starten();
                verbinden_ab = jetzt + STA_NACHFASSEN_MS;
            } else {
                if (hotspot) ESP_LOGI(TAG, "Hotspot laeuft — neuer Versuch ins gespeicherte Netz");
                const esp_err_t err = esp_wifi_connect();
                c6_rpc(err);
                if (err != ESP_OK)
                    ESP_LOGW(TAG, "WLAN verbinden: %s", esp_err_to_name(err));
                watchdog_getrennt = false;
                ip_fehlt_seit = esp_timer_get_time() / 1000;
                verbinden_ab = hotspot ? ip_fehlt_seit + STA_NACHFASSEN_MS : 0;
            }
            sta_aenderung_freigeben();
            continue;
        }

        if (hat_ip && jetzt >= rssi_ab && sta_aenderung_sperren()) {
            wifi_ap_record_t ap;
            const esp_err_t err = esp_wifi_sta_get_ap_info(&ap);
            c6_rpc(err);
            if (err == ESP_OK && stand == atomic_load(&s_sta_stand))
                heater_state_set_wifi(true, ap.rssi);
            rssi_ab = esp_timer_get_time() / 1000 + 5000;
            sta_aenderung_freigeben();
        }
        const uint32_t gateway = ip.gw.addr;
        if (hat_ip && jetzt >= ping_ab) {
            ping_ab = jetzt + ROUTER_PING_MS;
            const bool lief = ping.laeuft;
            router_ping_starten(&ping, gateway, stand);
            if (!lief && ping.laeuft) ping_seit = jetzt;
        }
        const char *grund = watchdog_grund(hat_ip, hotspot, jetzt - ip_fehlt_seit,
                                           ping.ziel == gateway ? ping.ausfaelle : 0);
        if (grund && !watchdog_getrennt && (!hat_ip || !ping.laeuft) &&
            (!verbinden_ab || hat_ip) && jetzt >= watchdog_ab &&
            stand == atomic_load(&s_sta_stand) && sta_aenderung_sperren()) {
            ESP_LOGW(TAG, "WLAN-Watchdog: %s — verbinde Heimnetz neu", grund);
            // APSTA bleibt aktiv. Kein Reset des C6, des P4 oder des Heizungsbusses.
            // Bleibt das mehrmals wirkungslos, uebernimmt der C6-Waechter.
            const esp_err_t err = esp_wifi_disconnect();
            c6_rpc(err);
            if (err != ESP_OK)
                ESP_LOGW(TAG, "WLAN trennen: %s", esp_err_to_name(err));
            c6_heimnetz(false);
            const int64_t getrennt_um = esp_timer_get_time() / 1000;
            watchdog_getrennt = true;
            verbinden_ab = getrennt_um + RECONNECT_PAUSE_MS;
            watchdog_ab = getrennt_um + WATCHDOG_PAUSE_MS;
            ping.ausfaelle = 0;
            sta_aenderung_freigeben();
        }
    }
}

// Nur der Standard-Event-Loop schreibt diese Momentaufnahme.
static void sta_melden(bool hat_ip, uint32_t bit) {
    const unsigned generation = (atomic_load(&s_sta_stand) + 2u) & ~STA_HAT_IP;
    atomic_store(&s_sta_stand, generation | (hat_ip ? STA_HAT_IP : 0));
    melden(bit);
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        melden(NOTIFY_START);

    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        if (!s_will_verbinden) return;          // Hotspot ohne Heimnetz-Wunsch
        const wifi_event_sta_disconnected_t *e = data;
        if (e) ESP_LOGW(TAG, "Heimnetz: Verbindung getrennt (WLAN-Grundcode %u)", (unsigned)e->reason);
        if (s_lage != LAGE_HOTSPOT) heater_state_set_wifi(false, 0);
        sta_melden(false, NOTIFY_GETRENNT);

    } else if (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP) {
        if (!s_will_verbinden || !(atomic_load(&s_sta_stand) & STA_HAT_IP)) return;
        ESP_LOGW(TAG, "Heimnetz: IPv4-Adresse verloren");
        if (s_lage != LAGE_HOTSPOT) heater_state_set_wifi(false, 0);
        sta_melden(false, NOTIFY_IP);

    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *e = (ip_event_got_ip_t *)data;
        if (!s_will_verbinden || e->esp_netif != s_sta_netif) return;
        ESP_LOGI(TAG, "verbunden, IP: " IPSTR, IP2STR(&e->ip_info.ip));
        heater_state_set_wifi(true, 0);
        sta_melden(true, NOTIFY_IP);

        webserver_start();      // faellt bei laufendem Server auf sich zurueck
        zeit_sntp_start();      // stellt die RTC nach, sobald der Server antwortet
        mqtt_start();           // nur mit hinterlegter Broker-URI, sonst Leerlauf

    } else if (base == WIFI_EVENT && id == WIFI_EVENT_AP_STACONNECTED) {
        // Der Raumfuehler meldet sich alle paar Minuten neu an. Auf INFO
        // verdraengte das sonst alles Wichtige aus dem Logpuffer.
        ESP_LOGD(TAG, "Geraet im Hotspot angemeldet");
    }
}

// ---------------------------------------------------------------------------
// C6-Waechter: Heartbeat, Transportfehler, stiller C6-Neustart.
// Ereignisse kommen im Standard-Event-Loop an und werden nur vermerkt; alles,
// was RPCs braucht oder blockiert, erledigt mgr_task.
// ---------------------------------------------------------------------------

static atomic_uint  s_heartbeats;
static atomic_bool  s_transport_fehler, s_c6_gestartet;
static atomic_bool  s_funk_fehlt;           // Boot-Aufbau gescheitert
// Fruehere CP_INIT gehoeren zum eigenen Boot. Erst nach dem ersten
// Funkaufbau gesetzt: der Verbindungsaufbau kann ueber 20 s dauern.
static _Atomic int64_t s_c6_init_ab_ms = INT64_MAX;
static c6_waechter_t s_waechter;            // nur mgr_task
static unsigned     s_heartbeats_gesehen;
static bool         s_stoerung_gemeldet;
static portMUX_TYPE s_diagnose_mux = portMUX_INITIALIZER_UNLOCKED;
static wifi_c6_diagnose_t s_diagnose;

// Zaehlt P4-Neustarts wegen des C6 ueber den Neustart hinweg, samt Grund.
// RTC statt NVS: es geht um eine Serie seit dem letzten Stromausfall.
#define C6_RTC_MAGIE 0xC6A5C6A5u
static RTC_NOINIT_ATTR uint32_t s_c6_rtc_magie;
static RTC_NOINIT_ATTR uint32_t s_c6_rtc_neustarts;
static RTC_NOINIT_ATTR uint32_t s_c6_rtc_grund;

static c6w_grund_t rtc_grund(void) {
    return s_c6_rtc_grund < C6W_GRUND_ANZAHL ? (c6w_grund_t)s_c6_rtc_grund : C6W_GRUND_KEINER;
}

static void on_hosted(void *arg, esp_event_base_t base, int32_t id, void *data) {
    switch (id) {
    case ESP_HOSTED_EVENT_CP_HEARTBEAT:
        atomic_fetch_add(&s_heartbeats, 1);
        break;
    case ESP_HOSTED_EVENT_TRANSPORT_FAILURE:
        atomic_store(&s_transport_fehler, true);
        break;
    case ESP_HOSTED_EVENT_CP_INIT:
        // Erst ab Slave 2.9.4 gemeldet. Das erste kommt beim Boot.
        if (esp_timer_get_time() / 1000 < atomic_load(&s_c6_init_ab_ms)) return;
        atomic_store(&s_c6_gestartet, true);
        break;
    default:
        return;
    }
    melden(NOTIFY_C6);
}

// RPC-Ergebnis, das auf einen toten Transport schliessen laesst? Inhaltliche
// Antworten des C6 (nicht verbunden, falsches Passwort ...) zaehlen nicht.
// Die RPC-Fehlercodes liegen ab ESP_ERR_HOSTED_BASE 0x2f00
// (common/rpc/esp_hosted_rpc.h, nicht oeffentlich): 0x2f0c Sendefehler,
// 0x2f0d Antwort-Timeout, 0x2f0f Synchronisations-Semaphor.
static bool rpc_transportfehler(esp_err_t err) {
    return err == ESP_FAIL || err == ESP_ERR_TIMEOUT ||
           err == 0x2f0c || err == 0x2f0d || err == 0x2f0f;
}

static void c6_rpc(esp_err_t err) {
    c6w_rpc(&s_waechter, !rpc_transportfehler(err));
}

static void c6_heimnetz(bool gesund) {
    if (gesund) c6w_sta_gesund(&s_waechter);
    else        c6w_sta_eingriff(&s_waechter);
}

static void heartbeat_einrichten(void) {
    const esp_err_t err = esp_hosted_configure_heartbeat(true, C6W_HEARTBEAT_S);
    if (err == ESP_OK) ESP_LOGI(TAG, "C6-Heartbeat alle %d s bestellt", C6W_HEARTBEAT_S);
    else ESP_LOGW(TAG, "C6-Heartbeat nicht einrichtbar (%s) — Waechter fragt selbst nach",
                  esp_err_to_name(err));
}

static void zurueck_ins_heimnetz(void) {
    ESP_LOGI(TAG, "Heimnetz wieder erreichbar — Hotspot wird wieder versteckt");
    s_lage = LAGE_STA;
    ap_konfigurieren(true);
    captive_stop();
}

// Nur im bestaetigten Stillstand. Die Wartungsreservierung prueft unter der
// Betriebssperre Stillstand, Priming und leere Befehlswarteschlange und
// sperrt Start/Priming bis zum Neustart. esp_restart setzt auf dem P4 auch
// die SDMMC-Einheit zurueck; beim Hochfahren folgt der C6-Reset ueber EN.
static void p4_neu_starten(c6w_grund_t grund) {
    if (!wifi_ota_sperren()) return;            // laufendes Update hat Vorrang
    if (!controller_wartung_beginnen()) {
        wifi_ota_freigeben();
        return;
    }
    s_c6_rtc_magie = C6_RTC_MAGIE;
    s_c6_rtc_neustarts = s_waechter.p4_neustarts + 1;
    s_c6_rtc_grund = grund;
    ESP_LOGE(TAG, "C6-Waechter: %s — P4-Neustart %u/%d, Heizung steht",
             c6w_grund_text(grund), (unsigned)s_c6_rtc_neustarts, C6W_P4_NEUSTARTS_MAX);
    tankstand_vor_neustart_sichern();
    vTaskDelay(pdMS_TO_TICKS(500));
    esp_restart();
}

static bool heizung_steht(void) {
    const heater_state_t h = heater_state_snapshot();
    return controller_bus_state() == CTRL_BUS_OK && !h.on && h.run_state == 0 &&
           !controller_priming_aktiv();
}

static void diagnose_aktualisieren(int64_t jetzt) {
    wifi_c6_diagnose_t d = {
        .heartbeat = s_waechter.heartbeat_gesehen,
        .stoerung = s_waechter.ausloeser != C6W_GRUND_KEINER,
        .still_s = (uint32_t)((jetzt - s_waechter.lebenszeichen_ms) / 1000),
        .p4_neustarts = s_waechter.p4_neustarts,
        .stoerung_grund = c6w_grund_text(s_waechter.ausloeser),
        .letzter_grund = c6w_grund_text(s_waechter.p4_neustarts ? rtc_grund() : C6W_GRUND_KEINER),
    };
    portENTER_CRITICAL(&s_diagnose_mux);
    s_diagnose = d;
    portEXIT_CRITICAL(&s_diagnose_mux);
}

void wifi_c6_diagnose(wifi_c6_diagnose_t *d) {
    if (!d) return;
    portENTER_CRITICAL(&s_diagnose_mux);
    *d = s_diagnose;
    portEXIT_CRITICAL(&s_diagnose_mux);
    if (!d->letzter_grund) d->letzter_grund = "-";
    if (!d->stoerung_grund) d->stoerung_grund = "-";
}

static void c6_waechter_schritt(void) {
    const int64_t jetzt = esp_timer_get_time() / 1000;
    const unsigned hb = atomic_load(&s_heartbeats);
    if (hb != s_heartbeats_gesehen) {
        s_heartbeats_gesehen = hb;
        c6w_lebenszeichen(&s_waechter, jetzt, true);
    }
    if (atomic_exchange(&s_transport_fehler, false)) {
        ESP_LOGE(TAG, "C6-Waechter: SDIO-Transportfehler gemeldet");
        c6w_transportfehler(&s_waechter);
    }
    if (atomic_exchange(&s_c6_gestartet, false)) {
        ESP_LOGW(TAG, "C6-Waechter: C6 hat sich unerwartet neu gestartet");
        c6w_c6_neustart(&s_waechter);
    }
    // Ist der Funk beim Boot gar nicht erst entstanden, hilft nur ein
    // Neustart — auch wenn der C6 inzwischen auf Nachfragen antwortet.
    if (atomic_load(&s_funk_fehlt) && s_waechter.ausloeser == C6W_GRUND_KEINER)
        c6w_transportfehler(&s_waechter);

    const c6w_grund_t grund = s_waechter.ausloeser;
    if (grund == C6W_GRUND_KEINER) {
        if (s_stoerung_gemeldet) {
            logbuch_vorher_einfrieren(false);
            ESP_LOGI(TAG, "C6-Waechter: Verbindung zum C6 steht wieder");
        }
        s_stoerung_gemeldet = false;
    } else if (!s_stoerung_gemeldet) {
        s_stoerung_gemeldet = true;
        heater_state_set_wifi(false, 0);
        if (c6w_aufgegeben(&s_waechter))
            ESP_LOGE(TAG, "C6-Waechter: %s — Neustart-Grenze (%d) erreicht, WLAN bleibt aus "
                          "bis zum naechsten Stromausfall oder Handneustart",
                     c6w_grund_text(grund), C6W_P4_NEUSTARTS_MAX);
        else
            ESP_LOGE(TAG, "C6-Waechter: %s — P4-Neustart beim naechsten Heizungsstillstand",
                     c6w_grund_text(grund));
        // Aus diesem Speicher holt sich der SDIO-Treiber seine Puffer.
        const uint32_t dma = MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA;
        ESP_LOGW(TAG, "C6-Waechter: DMA-Speicher frei %u, groesster Block %u, Tiefststand %u Byte",
                 (unsigned)heap_caps_get_free_size(dma),
                 (unsigned)heap_caps_get_largest_free_block(dma),
                 (unsigned)heap_caps_get_minimum_free_size(dma));
        // Ab hier kommen nur noch Folgefehler. Heizt die Heizung, kann der
        // Neustart Stunden auf sich warten lassen.
        logbuch_vorher_einfrieren(true);
    }
    const bool steht = grund != C6W_GRUND_KEINER && heizung_steht();
    switch (c6w_entscheiden(&s_waechter, jetzt, steht)) {
    case C6W_NICHTS:
        break;
    case C6W_PROBE:
        if (sta_aenderung_sperren()) {
            esp_hosted_coprocessor_fwver_t fw;
            const bool ok = esp_hosted_get_coprocessor_fwversion(&fw) == ESP_OK;
            sta_aenderung_freigeben();
            if (!ok) ESP_LOGW(TAG, "C6-Waechter: C6 still, Nachfrage ohne Antwort");
            c6w_probe_ergebnis(&s_waechter, esp_timer_get_time() / 1000, ok);
        } else {
            c6w_probe_verschoben(&s_waechter, jetzt);
        }
        break;
    case C6W_P4_NEUSTART:
        p4_neu_starten(grund);
        break;
    }
    if (s_c6_rtc_neustarts != s_waechter.p4_neustarts)
        s_c6_rtc_neustarts = s_waechter.p4_neustarts;     // Serie beendet
    diagnose_aktualisieren(jetzt);
}

// Setzt die AP-Konfiguration. Der AP selbst laeuft in JEDER Betriebsart —
// der Raumfuehler haengt dauerhaft an ihm und meldet darueber seine
// Temperatur. Das erspart ihm das Heimnetz: er braucht dessen Passwort nie,
// es wird also auch nie uebertragen, und ein Routerwechsel geht an ihm
// vorbei.
//
// Unterschieden wird nur die Sichtbarkeit. Im Heimnetz-Betrieb bleibt die
// SSID aus den Beacons, damit "Dieselheizung" nicht in den Netzwerklisten
// der Nachbarschaft steht. Das ist Kosmetik, kein Schutz: der Name geht bei
// jeder Anmeldung im Klartext ueber den Aether, und ein Fuehler, der ihn
// sucht, ruft ihn selbst in die Gegend. Wer den AP finden soll, findet ihn.
static void ap_konfigurieren(bool versteckt) {
    wifi_config_t wc = { 0 };
    strncpy((char *)wc.ap.ssid, APP_AP_SSID, sizeof(wc.ap.ssid) - 1);
    strncpy((char *)wc.ap.password, APP_AP_PASS, sizeof(wc.ap.password) - 1);
    wc.ap.ssid_len       = strlen(APP_AP_SSID);
    wc.ap.channel        = AP_KANAL;
    wc.ap.max_connection = AP_MAX_CLIENTS;
    wc.ap.authmode       = WIFI_AUTH_WPA2_PSK;
    wc.ap.ssid_hidden    = versteckt ? 1 : 0;

    const esp_err_t err = esp_wifi_set_config(WIFI_IF_AP, &wc);
    if (err != ESP_OK) ESP_LOGE(TAG, "AP-Konfiguration: %s", esp_err_to_name(err));
}

// Schaltet in den Hotspot-Betrieb: gewaehlte Betriebsart "Hotspot", gar kein
// Netz eingerichtet, oder Rueckfall nach wiederholt gescheiterter Verbindung.
// Hier wird die SSID sichtbar — in genau diesen Faellen soll ein Mensch das
// Geraet in seiner Netzwerkliste finden, beim Rueckfall ist das sogar der
// einzige Weg zurueck. APSTA statt reinem AP, damit der Scan auf der
// Einrichtungsseite arbeiten kann.
static void hotspot_starten(void) {
    const esp_err_t err = esp_wifi_set_mode(WIFI_MODE_APSTA);
    if (err != ESP_OK) ESP_LOGE(TAG, "set_mode APSTA: %s", esp_err_to_name(err));
    ap_konfigurieren(false);

    s_lage = LAGE_HOTSPOT;

    // Im Hotspot gibt es kein GOT_IP — Webserver und Portal direkt starten.
    heater_state_set_wifi(true, 0);
    webserver_start();
    captive_start();

    ESP_LOGI(TAG, "Hotspot offen: SSID=%s, Passwort=%s, http://192.168.4.1/",
             APP_AP_SSID, APP_AP_PASS);
}

// Betriebsart, Zugangsdaten und AP im C6 einrichten und den Funk starten.
// s_will_verbinden und s_lage muessen schon stehen.
static esp_err_t funk_einrichten(void) {
    wifi_init_config_t ic = WIFI_INIT_CONFIG_DEFAULT();
    esp_err_t err = esp_wifi_init(&ic);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_wifi_init: %s — WLAN aus, Rest laeuft weiter", esp_err_to_name(err));
        return err;                      // C6/ESP-Hosted nicht bereit -> non-fatal
    }
    heartbeat_einrichten();

    // APSTA in jeder Lage: Der AP traegt den Raumfuehler, die Station sucht
    // das Heimnetz oder steht fuer die Netzsuche der Einrichtungsseite bereit.
    esp_wifi_set_mode(WIFI_MODE_APSTA);
    if (s_will_verbinden) {
        char ssid[WIFI_SSID_MAX], pass[WIFI_PASS_MAX];
        settings_get_wifi(ssid, sizeof(ssid), pass, sizeof(pass));
        wifi_config_t wc = { 0 };
        strncpy((char *)wc.sta.ssid, ssid, sizeof(wc.sta.ssid) - 1);
        strncpy((char *)wc.sta.password, pass, sizeof(wc.sta.password) - 1);
        // Kein authmode-Schwellwert: sonst scheitern offene und WPA3-Netze.
        esp_wifi_set_config(WIFI_IF_STA, &wc);
        memset(pass, 0, sizeof(pass));
        memset(&wc, 0, sizeof(wc));
    } else if (settings_get().net_mode == NET_MODE_AP) {
        // Bewusst gewaehlter Hotspot: Die Station darf sich NICHT verbinden.
        //
        // Der WLAN-Stack sitzt auf dem C6 und haelt die Zugangsdaten in seinem
        // eigenen Speicher: Ohne die leere Konfiguration hier verbindet er sich
        // beim Start von sich aus wieder ins Heimnetz. Das Geraet haengt dann
        // in beiden Netzen, obwohl "Hotspot" gewaehlt wurde — genau das war der
        // Befund vom 28.07. (Hotspot lief, "Station mode: Connected" trotzdem
        // im Log). Unsere eigenen Zugangsdaten liegen in NVS und werden beim
        // Zurueckschalten wieder gesetzt, es geht also nichts verloren.
        wifi_config_t leer = { 0 };
        esp_wifi_set_config(WIFI_IF_STA, &leer);
    }
    // Versteckt nur im Heimnetz-Betrieb; im Hotspot soll ein Mensch ihn finden.
    ap_konfigurieren(s_will_verbinden && s_lage != LAGE_HOTSPOT);

    if ((err = esp_wifi_start()) != ESP_OK)
        ESP_LOGE(TAG, "esp_wifi_start: %s", esp_err_to_name(err));
    return err;
}

void wifi_start(void) {
    esp_err_t err;
    const net_mode_t modus = settings_get().net_mode;

    if (modus == NET_MODE_OFF) {
        ESP_LOGI(TAG, "Betriebsart %s — Funk bleibt aus, Bedienung am Display",
                 settings_net_mode_name(modus));
        heater_state_set_wifi(false, 0);
        return;
    }

    if ((err = esp_netif_init()) != ESP_OK) { ESP_LOGE(TAG, "netif_init: %s", esp_err_to_name(err)); return; }
    if ((err = esp_event_loop_create_default()) != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "event_loop: %s", esp_err_to_name(err)); return;
    }

    // Beide Schnittstellen anlegen: der Wechsel STA <-> Hotspot laeuft
    // spaeter ohne Neustart des Funks.
    s_sta_netif = esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();

    // Im Netz unter einem sprechenden Namen auftreten: "dieselheizung" beim
    // Router (DHCP) und dieselheizung.local per mDNS — App und Raumsensor
    // finden das Geraet ueber den Dienst _dieselheizung._tcp, ohne dass der
    // Anwender eine IP kennen muss. Funktioniert im Heimnetz UND im Hotspot.
    if (s_sta_netif) esp_netif_set_hostname(s_sta_netif, "dieselheizung");
    if (mdns_init() == ESP_OK) {
        mdns_hostname_set("dieselheizung");
        mdns_instance_name_set("Dieselheizung");
        mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);
        mdns_txt_item_t txt[] = { { "geraet", "dieselheizung" } };
        mdns_service_add(NULL, "_dieselheizung", "_tcp", 80, txt, 1);
    }

    // Waechter vor dem ersten RPC: Ein Neustart, den er selbst ausgeloest
    // hat, steht im RTC-Speicher.
    if (s_c6_rtc_magie != C6_RTC_MAGIE || s_c6_rtc_neustarts > C6W_P4_NEUSTARTS_MAX) {
        s_c6_rtc_magie = C6_RTC_MAGIE;
        s_c6_rtc_neustarts = 0;
        s_c6_rtc_grund = C6W_GRUND_KEINER;
    } else if (s_c6_rtc_neustarts) {
        ESP_LOGW(TAG, "C6-Waechter: Start nach P4-Neustart %u wegen: %s",
                 (unsigned)s_c6_rtc_neustarts, c6w_grund_text(rtc_grund()));
    }
    c6w_init(&s_waechter, esp_timer_get_time() / 1000, s_c6_rtc_neustarts);
    esp_event_handler_instance_register(ESP_HOSTED_EVENT, ESP_EVENT_ANY_ID, on_hosted, NULL, NULL);
    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL, NULL);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL, NULL);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_LOST_IP, on_event, NULL, NULL);

    char ssid[WIFI_SSID_MAX], pass[WIFI_PASS_MAX];
    const bool netz_da = settings_get_wifi(ssid, sizeof(ssid), pass, sizeof(pass));
    memset(pass, 0, sizeof(pass));

    if (modus == NET_MODE_AP) {
        // Bewusst gewaehlter Hotspot. APSTA bleibt noetig, damit die Netzsuche
        // beim spaeteren Umschalten funktioniert.
        s_will_verbinden = false;
    } else if (!netz_da) {
        ESP_LOGW(TAG, "Kein WLAN eingerichtet — Hotspot zum Einrichten");
        s_will_verbinden = false;
    } else {
        s_will_verbinden = true;
        // APSTA statt reinem STA: der versteckte AP laeuft daneben, damit der
        // Raumfuehler das Geraet auch dann erreicht, wenn das Heimnetz gerade
        // weg ist. Die Lage bleibt trotzdem STA — wifi_ist_hotspot() steuert
        // Captive Portal und Einrichtungsabschnitt der Webseite, und beides
        // hat hier nichts zu suchen.
        s_lage = LAGE_STA;
    }

    s_scan_mutex = xSemaphoreCreateMutex();
    // 6 kB: Neuaufbau, Hotspot-Wechsel (Webserver, Portal) und Ping laufen
    // auf diesem Stack, dazu printf-basierte Logzeilen.
    xTaskCreate(mgr_task, "wifi_mgr", 6144, NULL, 5, &s_mgr);

    // Die Sperre haelt den Waechter fern, solange der Funk hier entsteht.
    // Scheitert der Aufbau (C6 antwortet nicht), uebernimmt er spaeter.
    while (!sta_aenderung_sperren()) vTaskDelay(pdMS_TO_TICKS(50));
    const esp_err_t aufbau = funk_einrichten();
    atomic_store(&s_c6_init_ab_ms, esp_timer_get_time() / 1000 + 5000);
    if (aufbau == ESP_OK) lage_herstellen(ssid);
    else atomic_store(&s_funk_fehlt, true);   // der Waechter uebernimmt
    sta_aenderung_freigeben();
}

// Zweiter Teil des Starts: Webserver bzw. Hotspot samt Portal.
static void lage_herstellen(const char *ssid) {
    if (s_lage == LAGE_STA) {
        ESP_LOGI(TAG, "WLAN-STA gestartet, SSID=%s (AP %s laeuft versteckt "
                      "daneben fuer den Raumfuehler)", ssid, APP_AP_SSID);
        // Nicht erst bei GOT_IP: der AP steht sofort, und der Fuehler soll
        // seine Temperatur auch dann melden koennen, wenn das Heimnetz gerade
        // nicht da ist. Faellt bei laufendem Server auf sich zurueck.
        webserver_start();
    } else {
        // Sicherheitsgurt zur leeren Konfiguration: Hat der C6 die
        // Verbindung schon aufgebaut, bevor wir hier ankommen, trennen wir sie.
        esp_wifi_disconnect();
        hotspot_starten();
    }
}

bool wifi_ist_hotspot(void) {
    return s_lage == LAGE_HOTSPOT;
}

void wifi_ap_zugang(const char **ssid, const char **passwort) {
    if (ssid)     *ssid     = APP_AP_SSID;
    if (passwort) *passwort = APP_AP_PASS;
}

esp_err_t wifi_scan(wifi_scan_eintrag_t *liste, uint16_t *anzahl) {
    if (!liste || !anzahl || *anzahl == 0) return ESP_ERR_INVALID_ARG;
    if (s_lage == LAGE_AUS)                return ESP_ERR_INVALID_STATE;
    if (!s_scan_mutex)                     return ESP_ERR_INVALID_STATE;
    if (!wifi_ota_sperren()) return ESP_ERR_INVALID_STATE;
    if (xSemaphoreTake(s_scan_mutex, pdMS_TO_TICKS(6000)) != pdTRUE) {
        wifi_ota_freigeben();
        return ESP_ERR_TIMEOUT;
    }

    const uint16_t platz = (*anzahl < WIFI_SCAN_MAX) ? *anzahl : WIFI_SCAN_MAX;
    *anzahl = 0;

    wifi_scan_config_t sc = { .show_hidden = false };
    esp_err_t err = esp_wifi_scan_start(&sc, true);     // blockiert bis fertig
    if (err == ESP_OK) {
        static wifi_ap_record_t recs[WIFI_SCAN_MAX];    // 16 x ~80 B, nicht auf den Stack
        uint16_t n = WIFI_SCAN_MAX;
        err = esp_wifi_scan_get_ap_records(&n, recs);
        if (err == ESP_OK) {
            if (n > platz) n = platz;
            for (uint16_t i = 0; i < n; i++) {
                strncpy(liste[i].ssid, (const char *)recs[i].ssid,
                        sizeof(liste[i].ssid) - 1);
                liste[i].ssid[sizeof(liste[i].ssid) - 1] = '\0';
                liste[i].rssi  = recs[i].rssi;
                liste[i].offen = (recs[i].authmode == WIFI_AUTH_OPEN);
            }
            *anzahl = n;
        }
    }
    esp_wifi_clear_ap_list();
    xSemaphoreGive(s_scan_mutex);
    wifi_ota_freigeben();

    if (err != ESP_OK) ESP_LOGW(TAG, "Scan: %s", esp_err_to_name(err));
    return err;
}
