// Kopplung und Rueckkanal zu den Bluetooth-Raumfuehlern. Siehe ble_link.h.
//
// Aufgabenteilung: Die NimBLE-Aufgabe nimmt Ereignisse entgegen und stoesst den
// naechsten Funkschritt an. Alles, was NVS schreibt oder eine Verbindung
// auswertet, macht die Verwaltungsaufgabe in ble_link_takt().
#include "ble_link.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "host/util/util.h"
#include "ble_intern.h"
#include "bluewire.h"
#include "c6_update.h"
#include "controller.h"
#include "fuehlerfunk.h"
#include "heater_state.h"

static const char *TAG = "ble_link";

#define SEKUNDE          1000000LL
#define SUCHEN_S         60
#define SAMMELN_US       (3 * SEKUNDE / 2)   // so lange zaehlt der staerkste Fuehler
#define VERBINDEN_S      12
#define VERSUCHE         3
#define CODE_S           28                  // Bluetooth selbst bricht nach 30 s ab
#define PRUEFEN_S        12
#define ERGEBNIS_S       60
#define STATUS_S         12
#define AUFFRISCHEN_US   (600 * SEKUNDE)
#define ENTFERNEN_US     (1800 * SEKUNDE)                 // so lange wird die Abmeldung versucht

static const ble_uuid128_t UUID_SCHLUESSEL = BLE_UUID128_INIT(FF_UUID(FF_UUID_SCHLUESSEL));
static const ble_uuid128_t UUID_STATUS     = BLE_UUID128_INIT(FF_UUID(FF_UUID_STATUS));

static const char ABGEBROCHEN[] = "Verbindung zum Fühler abgebrochen";

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

// Kopplung, wie Display und Webseite sie zeigen. Unter s_mux.
static struct {
    kopplung_phase_t phase;
    uint32_t    lauf;                     // trennt einen neuen Versuch vom alten
    int64_t     frist;
    uint32_t    code;
    const char *text;
    char        name[RAUMTEMP_NAME_MAX];
    uint8_t     versuche;
    bool        gefunden;
    ble_addr_t  adr;
    int8_t      rssi;
    int64_t     gefunden_us;
} s_kop;

// Die eine Verbindung. Gehoert dem, der den Funk belegt hat; conn und grund
// unter s_mux, weil auch Bedienung und Fristen sie anfassen.
static struct {
    bool        koppeln;
    uint32_t    lauf;
    int         platz;
    ble_addr_t  adr;
    int64_t     seit;
    uint16_t    conn;
    const char *grund;
    bool        gekappt;
    uint8_t     schluessel[16];
    bool        schluessel_da, gespeichert, gesendet, bestaetigt, regeln;
    uint16_t    handle;
    uint8_t     daten[FF_STATUS_BYTES_MAX];
    uint8_t     len;
} s_link;
static atomic_bool s_belegt, s_offen, s_beendet, s_schluessel_fertig;

// Rueckkanal je Platz. Unter s_mux.
typedef struct {
    char     id[RAUMTEMP_ID_MAX];
    uint8_t  soll[FF_STATUS_BYTES_MAX], ist[FF_STATUS_BYTES_MAX];
    uint8_t  soll_len, ist_len;
    int64_t  ist_us, pause_bis;
    uint16_t handle;
    uint8_t  fehlschlaege;
    int64_t  entfernen_bis;               // 0 = nicht angefordert
} rueck_t;
static rueck_t s_rueck[BLE_FUEHLER_MAX];

// --- Phasen --------------------------------------------------------------
#define IN(p) (1u << (p))
#define LAEUFT (IN(KOPPLUNG_VERBINDET) | IN(KOPPLUNG_CODE) | IN(KOPPLUNG_PRUEFT))

// Wechselt nur, wenn Versuch und bisherige Phase passen. So kann ein spaetes
// Ereignis weder einen Abbruch noch einen neuen Versuch ueberschreiben.
static bool phase(uint32_t lauf, unsigned von, kopplung_phase_t nach, int frist_s, const char *text) {
    const int64_t jetzt = esp_timer_get_time();
    portENTER_CRITICAL(&s_mux);
    const bool ok = s_kop.lauf == lauf && (von & IN(s_kop.phase));
    if (ok) {
        s_kop.phase = nach;
        s_kop.frist = jetzt + frist_s * SEKUNDE;
        s_kop.text = text;
    }
    portEXIT_CRITICAL(&s_mux);
    return ok;
}

kopplung_t kopplung_stand(void) {
    const int64_t jetzt = esp_timer_get_time();
    kopplung_t k = { 0 };
    portENTER_CRITICAL(&s_mux);
    k.phase = s_kop.phase;
    if (k.phase == KOPPLUNG_CODE) k.code = s_kop.code;
    if (k.phase == KOPPLUNG_FEHLER) k.text = s_kop.text;
    if (k.phase == KOPPLUNG_FERTIG) memcpy(k.name, s_kop.name, sizeof(k.name));
    if (k.phase != KOPPLUNG_AUS && s_kop.frist > jetzt)
        k.rest_s = (uint16_t)((s_kop.frist - jetzt + SEKUNDE - 1) / SEKUNDE);
    portEXIT_CRITICAL(&s_mux);
    return k;
}

void kopplung_starten(void) {
    const char *hindernis = NULL;
    if (!ble_empfang_bereit() || c6_update_busy()) hindernis = "Bluetooth ist nicht bereit";
    else if (!ble_platz_frei()) hindernis = "Alle Plätze belegt, erst einen Fühler entfernen";

    const int64_t jetzt = esp_timer_get_time();
    portENTER_CRITICAL(&s_mux);
    const bool frei = !((LAEUFT | IN(KOPPLUNG_SUCHT)) & IN(s_kop.phase));
    if (frei) {
        s_kop.lauf++;
        s_kop.phase = hindernis ? KOPPLUNG_FEHLER : KOPPLUNG_SUCHT;
        s_kop.frist = jetzt + (hindernis ? ERGEBNIS_S : SUCHEN_S) * SEKUNDE;
        s_kop.text = hindernis;
        s_kop.versuche = 0;
        s_kop.gefunden = false;
    }
    portEXIT_CRITICAL(&s_mux);
    if (frei && !hindernis) ble_scan_neu();
}

// Verbindung beenden, gleich in welchem Schritt sie steckt. Der erste Grund gilt.
// Beide Seiten rechnen die Adressen in die Schluessel der Kopplung ein. Scheitert
// eine Kopplung trotz gleichem Code, laesst sich hier mit dem Fuehler vergleichen.
static void adresse_text(const ble_addr_t *a, char *ziel, size_t n) {
    snprintf(ziel, n, "%02X:%02X:%02X:%02X:%02X:%02X (Typ %u)", a->val[5], a->val[4], a->val[3],
             a->val[2], a->val[1], a->val[0], a->type);
}

static void adressen_melden(uint16_t conn) {
    struct ble_gap_conn_desc d;
    char eigen[32], fuehler[32];
    if (ble_gap_conn_find(conn, &d)) return;
    adresse_text(&d.our_ota_addr, eigen, sizeof(eigen));
    adresse_text(&d.peer_ota_addr, fuehler, sizeof(fuehler));
    ESP_LOGI(TAG, "Koppeln: P4 %s, Fuehler %s", eigen, fuehler);
}

static void kappen(const char *grund) {
    portENTER_CRITICAL(&s_mux);
    const uint16_t conn = s_link.conn;
    if (!s_link.grund) s_link.grund = grund;
    s_link.gekappt = true;
    portEXIT_CRITICAL(&s_mux);
    if (conn != BLE_HS_CONN_HANDLE_NONE) ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
    else ble_gap_conn_cancel();
}

bool kopplung_antworten(uint32_t code, bool stimmt) {
    const int64_t jetzt = esp_timer_get_time();
    uint16_t conn = BLE_HS_CONN_HANDLE_NONE;
    portENTER_CRITICAL(&s_mux);
    const bool ok = s_kop.phase == KOPPLUNG_CODE && s_kop.code == code;
    if (ok) {
        s_kop.phase = KOPPLUNG_PRUEFT;
        s_kop.frist = jetzt + PRUEFEN_S * SEKUNDE;
        conn = s_link.conn;
    }
    portEXIT_CRITICAL(&s_mux);
    if (!ok) return false;

    struct ble_sm_io io = { .action = BLE_SM_IOACT_NUMCMP, .numcmp_accept = stimmt };
    const int rc = ble_sm_inject_io(conn, &io);
    if (!stimmt) kappen("Code abgelehnt, nicht gekoppelt");
    else if (rc) kappen(ABGEBROCHEN);
    return true;
}

void kopplung_beenden(void) {
    portENTER_CRITICAL(&s_mux);
    const kopplung_phase_t war = s_kop.phase;
    s_kop.phase = KOPPLUNG_AUS;
    s_kop.lauf++;
    portEXIT_CRITICAL(&s_mux);
    if (war == KOPPLUNG_SUCHT) ble_scan_neu();
    else if (LAEUFT & IN(war)) kappen(ABGEBROCHEN);
}

// --- Funk belegen ----------------------------------------------------------
bool ble_funk_belegen(void) {
    bool frei = false;
    return atomic_compare_exchange_strong(&s_belegt, &frei, true);
}

void ble_funk_freigeben(void) { atomic_store(&s_belegt, false); }

// --- Verbindung: laeuft in der NimBLE-Aufgabe ------------------------------
static int geschrieben(uint16_t conn, const struct ble_gatt_error *e, struct ble_gatt_attr *a, void *arg) {
    (void)conn; (void)a; (void)arg;
    if (e->status == 0) s_link.bestaetigt = true;
    else {
        ESP_LOGW(TAG, "Zustand nicht angenommen (%d)", e->status);
        s_link.handle = 0;                // beim naechsten Mal neu suchen
        s_link.gesendet = false;          // ausdruecklich abgelehnt, also sicher nicht angekommen
    }
    kappen(ABGEBROCHEN);                  // bei Erfolg wertet den Grund niemand aus
    return 0;
}

static void schreiben(uint16_t conn) {
    s_link.gesendet = true;
    if (ble_gattc_write_flat(conn, s_link.handle, s_link.daten, s_link.len, geschrieben, NULL)) {
        s_link.gesendet = false;
        kappen(ABGEBROCHEN);
    }
}

static int status_gefunden(uint16_t conn, const struct ble_gatt_error *e, const struct ble_gatt_chr *c,
                           void *arg) {
    (void)arg;
    if (e->status == 0) s_link.handle = c->val_handle;
    else if (e->status == BLE_HS_EDONE && s_link.handle) schreiben(conn);
    else kappen("Fühler passt nicht zu dieser Firmware");
    return 0;
}

static int mtu_fertig(uint16_t conn, const struct ble_gatt_error *e, uint16_t mtu, void *arg) {
    (void)arg;
    if (e->status || mtu < s_link.len + 3) kappen(ABGEBROCHEN);
    else if (s_link.handle) schreiben(conn);
    else if (ble_gattc_disc_chrs_by_uuid(conn, 1, 0xFFFF, &UUID_STATUS.u, status_gefunden, NULL))
        kappen(ABGEBROCHEN);
    return 0;
}

static int schluessel_gelesen(uint16_t conn, const struct ble_gatt_error *e, struct ble_gatt_attr *a,
                              void *arg) {
    (void)conn; (void)arg;
    uint16_t n = 0;
    if (e->status == 0) {
        s_link.schluessel_da = ble_hs_mbuf_to_flat(a->om, s_link.schluessel, sizeof(s_link.schluessel), &n) == 0 &&
                               n == sizeof(s_link.schluessel);
    } else if (e->status == BLE_HS_EDONE && s_link.schluessel_da) {
        atomic_store(&s_schluessel_fertig, true);      // weiter in ble_link_takt()
    } else {
        kappen("Fühler passt nicht zu dieser Firmware");
    }
    return 0;
}

static void verschluesselt(uint16_t conn, int status) {
    struct ble_gap_conn_desc d;
    if (status || ble_gap_conn_find(conn, &d) || !d.sec_state.encrypted || !d.sec_state.authenticated ||
        !d.sec_state.bonded || d.sec_state.key_size != 16) {
        ESP_LOGW(TAG, "Verschluesselung gescheitert (%d)", status);
        kappen(s_link.koppeln ? "Kopplung gescheitert, bitte neu starten" : ABGEBROCHEN);
        return;
    }
    if (s_link.koppeln) {
        // Ohne Antwort an Display oder Webseite darf hier nichts ankommen.
        if (!phase(s_link.lauf, IN(KOPPLUNG_PRUEFT), KOPPLUNG_PRUEFT, PRUEFEN_S, NULL) ||
            ble_gattc_read_by_uuid(conn, 1, 0xFFFF, &UUID_SCHLUESSEL.u, schluessel_gelesen, NULL))
            kappen(ABGEBROCHEN);
    } else if (ble_gattc_exchange_mtu(conn, mtu_fertig, NULL)) {
        kappen(ABGEBROCHEN);
    }
}

static int link_ereignis(struct ble_gap_event *e, void *arg) {
    (void)arg;
    switch (e->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (e->connect.status) {
            ESP_LOGI(TAG, "keine Verbindung (%d)", e->connect.status);
            atomic_store(&s_beendet, true);
            break;
        }
        portENTER_CRITICAL(&s_mux);
        s_link.conn = e->connect.conn_handle;
        const bool gekappt = s_link.gekappt;
        portEXIT_CRITICAL(&s_mux);
        if (s_link.koppeln) adressen_melden(e->connect.conn_handle);
        if (gekappt || ble_gap_security_initiate(e->connect.conn_handle)) kappen(ABGEBROCHEN);
        break;
    case BLE_GAP_EVENT_PASSKEY_ACTION: {
        bool zeigen = false;
        if (s_link.koppeln && e->passkey.params.action == BLE_SM_IOACT_NUMCMP) {
            portENTER_CRITICAL(&s_mux);
            s_kop.code = e->passkey.params.numcmp;
            portEXIT_CRITICAL(&s_mux);
            zeigen = phase(s_link.lauf, IN(KOPPLUNG_VERBINDET), KOPPLUNG_CODE, CODE_S, NULL);
        }
        if (!zeigen) kappen(ABGEBROCHEN);
        break;
    }
    case BLE_GAP_EVENT_ENC_CHANGE:
        verschluesselt(e->enc_change.conn_handle, e->enc_change.status);
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        if (!s_link.bestaetigt) ESP_LOGI(TAG, "getrennt (0x%x)", e->disconnect.reason);
        atomic_store(&s_beendet, true);
        break;
    default:
        break;
    }
    return 0;
}

static bool verbinden(bool koppeln, uint32_t lauf, int platz, const ble_addr_t *adr) {
    if (!ble_funk_belegen()) return false;
    const int64_t jetzt = esp_timer_get_time();
    portENTER_CRITICAL(&s_mux);
    memset(&s_link, 0, sizeof(s_link));
    s_link.koppeln = koppeln;
    s_link.lauf = lauf;
    s_link.platz = platz;
    s_link.adr = *adr;
    s_link.seit = jetzt;
    s_link.conn = BLE_HS_CONN_HANDLE_NONE;
    if (!koppeln) {
        s_link.handle = s_rueck[platz].handle;
        s_link.len = s_rueck[platz].soll_len;
        memcpy(s_link.daten, s_rueck[platz].soll, sizeof(s_link.daten));
    }
    portEXIT_CRITICAL(&s_mux);
    atomic_store(&s_beendet, false);
    atomic_store(&s_schluessel_fertig, false);
    atomic_store(&s_offen, true);

    // Beim Koppeln zaehlt nur, was jetzt ausgehandelt wird.
    if (koppeln) ble_store_util_delete_peer(adr);
    if (ble_gap_disc_active()) ble_gap_disc_cancel();
    uint8_t eigene = BLE_OWN_ADDR_PUBLIC;
    if (ble_hs_id_infer_auto(0, &eigene)) eigene = BLE_OWN_ADDR_PUBLIC;
    const struct ble_gap_conn_params p = {
        .scan_itvl = 16, .scan_window = 16,               // 10 ms, durchgehend
        .itvl_min = 12, .itvl_max = 24,                   // 15 bis 30 ms
        .latency = 0, .supervision_timeout = 400,         // 4 s
    };
    const int rc = ble_gap_connect(eigene, adr, koppeln ? 5000 : 3000, &p, link_ereignis, NULL);
    if (rc) {
        ESP_LOGW(TAG, "Verbindungsaufbau abgelehnt (%d)", rc);
        atomic_store(&s_beendet, true);
    }
    return true;
}

void ble_link_anzeige(const struct ble_gap_disc_desc *d) {
    if (d->event_type != BLE_HCI_ADV_RPT_EVTYPE_ADV_IND || !ff_adv_will_koppeln(d->data, d->length_data)) return;
    const int64_t jetzt = esp_timer_get_time();
    portENTER_CRITICAL(&s_mux);
    if (s_kop.phase == KOPPLUNG_SUCHT && (!s_kop.gefunden || d->rssi > s_kop.rssi)) {
        if (!s_kop.gefunden) s_kop.gefunden_us = jetzt;
        s_kop.gefunden = true;
        s_kop.adr = d->addr;
        s_kop.rssi = d->rssi;
    }
    portEXIT_CRITICAL(&s_mux);
}

// sprung: Nach einem Neustart hat der Fuehler weder Namen noch Zustand. Dann
// gleich schicken, statt bis zum naechsten Auffrischen zu warten.
void ble_link_meldung(int platz, const ble_addr_t *adr, bool sprung) {
    const int64_t jetzt = esp_timer_get_time();
    portENTER_CRITICAL(&s_mux);
    rueck_t *r = &s_rueck[platz];
    if (sprung) { r->ist_len = 0; r->pause_bis = 0; }
    const bool los = !((LAEUFT | IN(KOPPLUNG_SUCHT)) & IN(s_kop.phase)) && r->soll_len &&
                     (r->entfernen_bis || jetzt >= r->pause_bis) &&
                     (r->ist_len != r->soll_len || memcmp(r->ist, r->soll, r->soll_len) != 0 ||
                      jetzt - r->ist_us >= AUFFRISCHEN_US);
    portEXIT_CRITICAL(&s_mux);
    if (los) (void)verbinden(false, 0, platz, adr);
}

// --- Verwaltungsaufgabe -----------------------------------------------------
static uint8_t status_bauen(const ble_platz_t *p, bool entkoppeln, bool regelt,
                            uint8_t out[FF_STATUS_BYTES_MAX]) {
    ff_status_t s = { .entkoppeln = entkoppeln, .regelt = regelt };
    if (!raumtemp_name(p->id, s.name, sizeof(s.name))) strlcpy(s.name, p->name, sizeof(s.name));
    if (controller_bus_state() == CTRL_BUS_OK) {
        const heater_state_t h = heater_state_snapshot();
        s.zustand_gueltig = true;
        s.an = h.on;
        s.fest_hz = h.fest_hz;
        s.soll_cC = (int16_t)(h.soll_temp * 100);
        s.fehler = bluewire_fehler_code(h.error);
        strlcpy(s.lauftext, bluewire_runstate_name(h.run_state), sizeof(s.lauftext));
    }
    return (uint8_t)ff_status_schreiben(&s, out, FF_STATUS_BYTES_MAX);
}

// Was jeder gekoppelte Fuehler als Naechstes wissen soll, und faellige Abmeldungen.
static void rueck_vorbereiten(void) {
    const int64_t jetzt = esp_timer_get_time();
    char regel[RAUMTEMP_ID_MAX];
    raumtemp_regelfuehler(regel, sizeof(regel));
    for (int i = 0; i < BLE_FUEHLER_MAX; i++) {
        ble_platz_t p;
        if (!ble_platz(i, &p)) memset(&p, 0, sizeof(p));
        portENTER_CRITICAL(&s_mux);
        if (strcmp(s_rueck[i].id, p.id) != 0) {
            memset(&s_rueck[i], 0, sizeof(s_rueck[i]));
            strlcpy(s_rueck[i].id, p.id, sizeof(s_rueck[i].id));
        }
        // Die Frist beginnt, wenn die Abmeldung vorgemerkt ist, auch nach einem
        // Neustart des P4. Eine neue Kopplung hebt sie auf.
        if (!p.abmelden) s_rueck[i].entfernen_bis = 0;
        else if (!s_rueck[i].entfernen_bis) s_rueck[i].entfernen_bis = jetzt + ENTFERNEN_US;
        const int64_t entfernen_bis = s_rueck[i].entfernen_bis;
        portEXIT_CRITICAL(&s_mux);
        if (!p.id[0]) continue;

        if (entfernen_bis && jetzt > entfernen_bis && !atomic_load(&s_belegt)) {
            ESP_LOGI(TAG, "%s entfernt, Abmeldung nicht zugestellt (Fuehler nicht erreicht)", p.id);
            if (!ble_platz_leeren(p.id)) {
                portENTER_CRITICAL(&s_mux);
                s_rueck[i].entfernen_bis = jetzt + 30 * SEKUNDE;
                portEXIT_CRITICAL(&s_mux);
            }
            continue;
        }
        if (!p.gekoppelt) continue;
        uint8_t neu[FF_STATUS_BYTES_MAX] = { 0 };
        const uint8_t n = status_bauen(&p, entfernen_bis != 0, strcmp(regel, p.id) == 0, neu);
        portENTER_CRITICAL(&s_mux);
        memcpy(s_rueck[i].soll, neu, sizeof(neu));
        s_rueck[i].soll_len = n;
        portEXIT_CRITICAL(&s_mux);
    }
}

// Fehlt der bisherige Regelfuehler oder schweigt er, uebernimmt der neue.
// Ein arbeitender Regelfuehler bleibt.
static bool regelfuehler_fehlt(void) {
    char regel[RAUMTEMP_ID_MAX];
    raumtemp_fuehler_t f[RAUMTEMP_FUEHLER_MAX];
    raumtemp_regelfuehler(regel, sizeof(regel));
    const size_t n = raumtemp_fuehler_liste(f, RAUMTEMP_FUEHLER_MAX);
    for (size_t i = 0; regel[0] && i < n; i++)
        if (strcmp(f[i].id, regel) == 0 && f[i].alter_s <= RAUMTEMP_EXTERN_MAX_ALTER_S) return false;
    return true;
}

// Schluessel ist gelesen: speichern, dann mit dem ersten Zustand abschliessen.
static void schluessel_ablegen(void) {
    const int platz = ble_platz_koppeln(&s_link.adr, s_link.schluessel);
    memset(s_link.schluessel, 0, sizeof(s_link.schluessel));
    ble_platz_t p;
    if (platz < 0 || !ble_platz(platz, &p)) { kappen("Kopplung nicht gespeichert"); return; }
    s_link.platz = platz;
    s_link.gespeichert = true;
    s_link.regeln = regelfuehler_fehlt();
    s_link.len = status_bauen(&p, false, s_link.regeln, s_link.daten);

    char name[RAUMTEMP_NAME_MAX];
    if (!raumtemp_name(p.id, name, sizeof(name))) strlcpy(name, p.name, sizeof(name));
    portENTER_CRITICAL(&s_mux);
    const uint16_t conn = s_link.conn;
    memcpy(s_kop.name, name, sizeof(s_kop.name));
    portEXIT_CRITICAL(&s_mux);
    if (ble_gattc_exchange_mtu(conn, mtu_fertig, NULL)) kappen(ABGEBROCHEN);
}

static void gesendet_merken(void) {
    const int64_t jetzt = esp_timer_get_time();
    portENTER_CRITICAL(&s_mux);
    rueck_t *r = &s_rueck[s_link.platz];
    memcpy(r->ist, s_link.daten, sizeof(r->ist));
    r->ist_len = s_link.len;
    r->ist_us = jetzt;
    r->handle = s_link.handle;
    r->fehlschlaege = 0;
    r->pause_bis = 0;
    portEXIT_CRITICAL(&s_mux);
}

static void kopplung_auswerten(void) {
    ble_platz_t p;
    if (s_link.bestaetigt) {
        if (s_link.regeln && ble_platz(s_link.platz, &p)) raumtemp_regelfuehler_setzen(p.id);
        rueck_vorbereiten();              // legt den Platz an, falls er neu ist
        gesendet_merken();
        ESP_LOGI(TAG, "Fuehler gekoppelt (Platz %d)", s_link.platz);
        phase(s_link.lauf, LAEUFT, KOPPLUNG_FERTIG, ERGEBNIS_S, NULL);
        return;
    }
    // Ging der erste Zustand hinaus und nur die Bestaetigung verloren, haelt
    // sich der Fuehler fuer gekoppelt. Dann bleibt er es auch hier; sonst
    // koennte ihn niemand mehr erreichen.
    if (!(s_link.gespeichert && s_link.gesendet)) {
        if (s_link.gespeichert && ble_platz(s_link.platz, &p)) (void)ble_platz_leeren(p.id);
        ble_store_util_delete_peer(&s_link.adr);
    }
    // Ein Verbindungsaufbau geht im Funk oft beim ersten Mal daneben.
    portENTER_CRITICAL(&s_mux);
    const bool nochmal = !s_link.grund && s_kop.lauf == s_link.lauf && s_kop.phase == KOPPLUNG_VERBINDET &&
                         ++s_kop.versuche < VERSUCHE;
    if (nochmal) s_kop.gefunden = false;
    portEXIT_CRITICAL(&s_mux);
    if (nochmal) phase(s_link.lauf, IN(KOPPLUNG_VERBINDET), KOPPLUNG_SUCHT, SUCHEN_S / 2, NULL);
    else phase(s_link.lauf, LAEUFT, KOPPLUNG_FEHLER, ERGEBNIS_S, s_link.grund ? s_link.grund : ABGEBROCHEN);
}

static void status_auswerten(void) {
    const int64_t jetzt = esp_timer_get_time();
    ble_platz_t p;
    if (s_link.bestaetigt) {
        gesendet_merken();
        if ((s_link.daten[1] & 1) && ble_platz(s_link.platz, &p)) {
            ESP_LOGI(TAG, "%s abgemeldet und entfernt", p.id);
            (void)ble_platz_leeren(p.id);
        }
        return;
    }
    portENTER_CRITICAL(&s_mux);
    rueck_t *r = &s_rueck[s_link.platz];
    r->handle = s_link.handle;
    if (r->fehlschlaege < 5) r->fehlschlaege++;
    r->pause_bis = jetzt + ((1LL << (r->fehlschlaege - 1)) * 60 - 10) * SEKUNDE;   // 1, 2, 4, 8, 16 min
    const unsigned n = r->fehlschlaege;
    portEXIT_CRITICAL(&s_mux);
    ESP_LOGI(TAG, "Zustand nicht uebertragen, Fehlschlag %u", n);
}

void ble_link_takt(void) {
    rueck_vorbereiten();

    if (atomic_load(&s_offen)) {
        const int64_t seit = esp_timer_get_time() - s_link.seit;
        if (!atomic_load(&s_beendet)) {
            if (atomic_exchange(&s_schluessel_fertig, false)) schluessel_ablegen();
            if (c6_update_busy()) kappen("Bluetooth ist nicht bereit");
            // Fristen der Kopplung stehen unten. Hier das Netz fuer den Fall,
            // dass zu einer Verbindung nie ein Ende gemeldet wird.
            const int64_t frist = (s_link.koppeln ? 90 : STATUS_S) * SEKUNDE;
            if (seit > frist) kappen(ABGEBROCHEN);
            if (seit > frist + 10 * SEKUNDE) atomic_store(&s_beendet, true);
        }
        if (atomic_load(&s_beendet)) {
            if (s_link.koppeln) kopplung_auswerten(); else status_auswerten();
            memset(s_link.schluessel, 0, sizeof(s_link.schluessel));
            atomic_store(&s_offen, false);
            ble_funk_freigeben();
            ble_scan_neu();
        }
    }

    const int64_t jetzt = esp_timer_get_time();
    portENTER_CRITICAL(&s_mux);
    const kopplung_phase_t p = s_kop.phase;
    const uint32_t lauf = s_kop.lauf;
    const bool abgelaufen = p != KOPPLUNG_AUS && jetzt >= s_kop.frist;
    const bool verbindbar = p == KOPPLUNG_SUCHT && s_kop.gefunden && jetzt - s_kop.gefunden_us >= SAMMELN_US;
    const ble_addr_t adr = s_kop.adr;
    portEXIT_CRITICAL(&s_mux);

    if (abgelaufen) {
        if (p == KOPPLUNG_SUCHT) {
            if (phase(lauf, IN(p), KOPPLUNG_FEHLER, ERGEBNIS_S, "Kein Fühler mit offener Kopplung gefunden")) ble_scan_neu();
        } else if (LAEUFT & IN(p)) {
            if (phase(lauf, IN(p), KOPPLUNG_FEHLER, ERGEBNIS_S, p == KOPPLUNG_CODE ? "Zeit abgelaufen, bitte neu starten" : ABGEBROCHEN))
                kappen(ABGEBROCHEN);
        } else {
            phase(lauf, IN(p), KOPPLUNG_AUS, 0, NULL);
        }
    } else if (verbindbar && !atomic_load(&s_belegt) && phase(lauf, IN(KOPPLUNG_SUCHT), KOPPLUNG_VERBINDET, VERBINDEN_S, NULL)) {
        if (!verbinden(true, lauf, 0, &adr)) phase(lauf, IN(KOPPLUNG_VERBINDET), KOPPLUNG_SUCHT, SUCHEN_S / 2, NULL);
    }
}

int ble_link_takt_ms(void) {
    portENTER_CRITICAL(&s_mux);
    const kopplung_phase_t p = s_kop.phase;
    portEXIT_CRITICAL(&s_mux);
    return atomic_load(&s_offen) || ((LAEUFT | IN(KOPPLUNG_SUCHT)) & IN(p)) ? 200 : 1000;
}

bool ble_link_sucht(void) {
    portENTER_CRITICAL(&s_mux);
    const bool ja = s_kop.phase == KOPPLUNG_SUCHT;
    portEXIT_CRITICAL(&s_mux);
    return ja;
}

bool ble_fuehler_entfernen(const char *id) {
    for (int i = 0; id && id[0] && i < BLE_FUEHLER_MAX; i++) {
        ble_platz_t p;
        if (!ble_platz(i, &p) || strcmp(p.id, id) != 0) continue;
        if (p.abmelden) return true;
        // Ohne Kopplung gibt es niemanden zu benachrichtigen.
        return p.gekoppelt ? ble_platz_abmelden(id) : ble_platz_leeren(id);
    }
    return false;
}

void ble_store_config_init(void);         // NimBLE bringt dafuer keine Kopfdatei mit

void ble_link_einrichten(void) {
    ble_hs_cfg.sm_io_cap = BLE_HS_IO_DISPLAY_YESNO;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;
    ble_store_config_init();
}

// --- Schnittstelle ------------------------------------------------------------
void ble_link_json(cJSON *o) {
    static const char *const NAME[] = { "aus", "sucht", "verbindet", "code", "prueft", "fertig", "fehler" };
    const kopplung_t k = kopplung_stand();
    cJSON *j = cJSON_AddObjectToObject(o, "kopplung");
    if (!j) return;
    cJSON_AddStringToObject(j, "phase", NAME[k.phase]);
    cJSON_AddNumberToObject(j, "rest_s", k.rest_s);
    if (k.phase == KOPPLUNG_CODE) {
        char code[8];
        snprintf(code, sizeof(code), "%06u", (unsigned)(k.code % 1000000));
        cJSON_AddStringToObject(j, "code", code);
    }
    if (k.text) cJSON_AddStringToObject(j, "text", k.text);
    if (k.phase == KOPPLUNG_FERTIG) cJSON_AddStringToObject(j, "name", k.name);
}

void ble_link_fuehler_json(cJSON *f, int platz) {
    const int64_t jetzt = esp_timer_get_time();
    portENTER_CRITICAL(&s_mux);
    const int64_t ist_us = s_rueck[platz].ist_us;
    const unsigned fehlschlaege = s_rueck[platz].fehlschlaege;
    portEXIT_CRITICAL(&s_mux);
    cJSON_AddNumberToObject(f, "status_fehler", fehlschlaege);
    if (ist_us) cJSON_AddNumberToObject(f, "status_vor_s", (double)((jetzt - ist_us) / SEKUNDE));
}
