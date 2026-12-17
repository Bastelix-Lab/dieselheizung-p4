// BLE-Empfang der Raumfuehler. Siehe ble_empfang.h.
#include "ble_empfang.h"

#include <stdatomic.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include "esp_hosted.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "bthome.h"
#include "c6_update.h"
#include "mqtt.h"
#include "raumtemp.h"
#include "settings.h"

static const char *TAG = "ble";

#define NVS_BEREICH   "ble"
#define NVS_SCHLUESSEL "fuehler"
#define SPEICHER_VERSION 2              // 2 = mit gemeldetem Namen

// Passiver Scan: 40 ms von 160 ms (25 %). Der Fuehler sendet jede Meldung
// rund 300 ms lang alle 20 ms; selbst bei diesem Anteil faellt eine ganze
// Meldung nur aus, wenn alle ~15 Ereignisse daneben liegen. Mehr Scanzeit
// nimmt dem WLAN im C6 Sendezeit weg, weniger kostet Treffer — Stufe 1 soll
// genau das am echten Geraet zeigen.
#define SCAN_INTERVALL_MS   160
#define SCAN_FENSTER_MS      40
#define EINHEITEN(ms)       ((uint16_t)((ms) * 1000 / 625))

#define ZUSAMMENFASSUNG_US  (30LL * 60 * 1000000)   // Logzeile alle 30 min
#define NEUVERSUCH_US       (30LL * 1000000)

typedef struct {
    char    id[RAUMTEMP_ID_MAX];      // leer = freier Platz
    uint8_t mac[BTHOME_MAC_LEN];      // Anzeige-Reihenfolge
    uint8_t schluessel[BTHOME_SCHLUESSEL_LEN];
    // Der per WLAN gemeldete Name. Ohne ihn hiessen BLE-Meldungen nach einem
    // Neustart des P4 bis zum naechsten WLAN-Kontakt nur "Raumfühler".
    char    name[RAUMTEMP_NAME_MAX];
} anmeldung_t;

typedef struct {
    uint8_t     version;
    anmeldung_t a[BLE_FUEHLER_MAX];
} speicher_t;

// Version 1 speicherte ohne Namen. Solche Anmeldungen werden uebernommen,
// statt sie zu verwerfen — sonst empfinge ein Fuehler nach dem Update bis
// zu seinem naechsten WLAN-Kontakt nichts.
typedef struct {
    char    id[RAUMTEMP_ID_MAX];
    uint8_t mac[BTHOME_MAC_LEN];
    uint8_t schluessel[BTHOME_SCHLUESSEL_LEN];
} anmeldung_v1_t;

typedef struct {
    uint8_t        version;
    anmeldung_v1_t a[BLE_FUEHLER_MAX];
} speicher_v1_t;

typedef struct {
    uint32_t       generation;        // aendert sich bei jeder Neuanmeldung
    bthome_folge_t folge;
    uint32_t       empfangen;         // alle Advertising-Ereignisse
    uint32_t       mic_fehler, format_fehler;
    int8_t         rssi, rssi_min, rssi_max;
    int64_t        letzte_us;         // letzte neue Meldung, 0 = noch keine
    uint32_t       zaehler;
    bthome_werte_t werte;
    bool           weitergeben;       // neue Werte warten auf die Uebergabe an raumtemp
    uint32_t       weitergegeben;     // so viele Meldungen gingen in raumtemp ein
} statistik_t;

typedef enum { Z_AUS, Z_STARTET, Z_BEREIT, Z_SCANNT, Z_FEHLER } zustand_t;
static const char *const ZUSTAND_TEXT[] = { "aus", "startet", "bereit", "scannt", "fehler" };

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static speicher_t  s_speicher;        // unter s_mux
static statistik_t s_stat[BLE_FUEHLER_MAX];
static atomic_int  s_zustand = Z_AUS;
static atomic_bool s_neu_starten;
static atomic_uint s_ereignisse, s_fremde;
static char        s_fehler[64];      // unter s_mux
static bool        s_gestartet;

static void fehler_setzen(const char *text) {
    portENTER_CRITICAL(&s_mux);
    strlcpy(s_fehler, text, sizeof(s_fehler));
    portEXIT_CRITICAL(&s_mux);
}

// --- Speicher ------------------------------------------------------------
static void speicher_laden(void) {
    nvs_handle_t h;
    static union { speicher_t neu; speicher_v1_t alt; } roh;   // ausserhalb des Stacks
    speicher_t s = { 0 };
    memset(&roh, 0, sizeof(roh));
    size_t len = sizeof(roh);
    if (nvs_open(NVS_BEREICH, NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_blob(h, NVS_SCHLUESSEL, &roh, &len) == ESP_OK) {
            if (len == sizeof(speicher_t) && roh.neu.version == SPEICHER_VERSION) {
                s = roh.neu;
            } else if (len == sizeof(speicher_v1_t) && roh.alt.version == 1) {
                s.version = SPEICHER_VERSION;
                for (int i = 0; i < BLE_FUEHLER_MAX; i++) {
                    memcpy(s.a[i].id, roh.alt.a[i].id, sizeof(s.a[i].id));
                    memcpy(s.a[i].mac, roh.alt.a[i].mac, sizeof(s.a[i].mac));
                    memcpy(s.a[i].schluessel, roh.alt.a[i].schluessel, sizeof(s.a[i].schluessel));
                }
                ESP_LOGI(TAG, "BLE-Anmeldungen aus Speicherversion 1 uebernommen");
            }
        }
        nvs_close(h);
    }
    memset(&roh, 0, sizeof(roh));
    for (int i = 0; i < BLE_FUEHLER_MAX; i++) {
        s.a[i].id[RAUMTEMP_ID_MAX - 1] = '\0';
        s.a[i].name[RAUMTEMP_NAME_MAX - 1] = '\0';
    }
    portENTER_CRITICAL(&s_mux);
    s_speicher = s;
    portEXIT_CRITICAL(&s_mux);
    memset(&s, 0, sizeof(s));
}

static esp_err_t speicher_schreiben(const speicher_t *s) {
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_BEREICH, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_blob(h, NVS_SCHLUESSEL, s, sizeof(*s));
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

// Gleicher Fuehler, gleiche Funkdaten? Der Name zaehlt hier nicht: Eine
// Namensaenderung wird gespeichert, darf aber die Statistik nicht nullen.
static bool funkdaten_gleich(const anmeldung_t *a, const anmeldung_t *b) {
    return strcmp(a->id, b->id) == 0 && memcmp(a->mac, b->mac, sizeof(a->mac)) == 0 &&
           memcmp(a->schluessel, b->schluessel, sizeof(a->schluessel)) == 0;
}

ble_anmeldung_t ble_empfang_anmelden(const char *id, const char *name,
                                     const char *ble_hex, const char *schluessel_hex) {
    anmeldung_t neu = { 0 };
    if (!id || !id[0] || strlen(id) >= RAUMTEMP_ID_MAX ||
        !bthome_hex_lesen(ble_hex, neu.mac, BTHOME_MAC_LEN) ||
        !bthome_hex_lesen(schluessel_hex, neu.schluessel, BTHOME_SCHLUESSEL_LEN))
        return BLE_ANM_UNGUELTIG;
    strlcpy(neu.id, id, sizeof(neu.id));
    if (name) strlcpy(neu.name, name, sizeof(neu.name));
    static const uint8_t null[BTHOME_SCHLUESSEL_LEN] = { 0 };
    if (memcmp(neu.schluessel, null, sizeof(null)) == 0) return BLE_ANM_UNGUELTIG;

    // Nur die HTTP-Aufgabe schreibt; die Kopie wird ausserhalb der Sperre
    // gespeichert und erst nach Erfolg uebernommen.
    speicher_t s;
    portENTER_CRITICAL(&s_mux);
    s = s_speicher;
    portEXIT_CRITICAL(&s_mux);
    s.version = SPEICHER_VERSION;

    int platz = -1, frei = -1;
    for (int i = 0; i < BLE_FUEHLER_MAX; i++) {
        if (!s.a[i].id[0]) { if (frei < 0) frei = i; continue; }
        if (strcmp(s.a[i].id, neu.id) == 0) platz = i;
    }
    if (platz >= 0 && memcmp(&s.a[platz], &neu, sizeof(neu)) == 0) {
        memset(&s, 0, sizeof(s)); memset(&neu, 0, sizeof(neu));
        return BLE_ANM_UNVERAENDERT;
    }
    if (platz < 0) platz = frei;
    if (platz < 0) { memset(&s, 0, sizeof(s)); memset(&neu, 0, sizeof(neu)); return BLE_ANM_VOLL; }
    // Dieselbe BLE-Adresse unter einer anderen ID gibt es nicht zweimal.
    for (int i = 0; i < BLE_FUEHLER_MAX; i++)
        if (i != platz && s.a[i].id[0] && memcmp(s.a[i].mac, neu.mac, BTHOME_MAC_LEN) == 0)
            memset(&s.a[i], 0, sizeof(s.a[i]));
    s.a[platz] = neu;

    const esp_err_t err = speicher_schreiben(&s);
    if (err == ESP_OK) {
        // Nur bei geaenderten Funkdaten beginnt die Statistik von vorn und
        // muss die Filterliste neu in den C6. Ein neuer Name allein nicht.
        bool funk_neu = false;
        portENTER_CRITICAL(&s_mux);
        for (int i = 0; i < BLE_FUEHLER_MAX; i++)
            if (!funkdaten_gleich(&s_speicher.a[i], &s.a[i])) {
                const uint32_t gen = s_stat[i].generation + 1;
                memset(&s_stat[i], 0, sizeof(s_stat[i]));
                s_stat[i].generation = gen;
                funk_neu = true;
            }
        s_speicher = s;
        portEXIT_CRITICAL(&s_mux);
        if (funk_neu) atomic_store(&s_neu_starten, true);
        ESP_LOGI(TAG, "Fuehler %s fuer BLE angemeldet (Adresse %.12s, \"%s\")", neu.id, ble_hex,
                 neu.name);
    } else {
        ESP_LOGW(TAG, "BLE-Anmeldung nicht gespeichert: %s", esp_err_to_name(err));
    }
    memset(&s, 0, sizeof(s));
    memset(&neu, 0, sizeof(neu));
    return err == ESP_OK ? BLE_ANM_NEU : BLE_ANM_SPEICHER;
}

// --- Empfang ---------------------------------------------------------------
// Laeuft in der NimBLE-Host-Aufgabe. Kurz halten: eine Entschluesselung von
// hoechstens 31 Byte, Zaehler und Statistik.
static void paket(const ble_addr_t *adr, int8_t rssi, const uint8_t *daten, uint8_t len) {
    atomic_fetch_add(&s_ereignisse, 1);
    uint8_t mac[BTHOME_MAC_LEN];
    for (int i = 0; i < BTHOME_MAC_LEN; i++) mac[i] = adr->val[BTHOME_MAC_LEN - 1 - i];

    int platz = -1;
    uint32_t gen = 0;
    anmeldung_t anm;
    portENTER_CRITICAL(&s_mux);
    for (int i = 0; i < BLE_FUEHLER_MAX; i++)
        if (s_speicher.a[i].id[0] && memcmp(s_speicher.a[i].mac, mac, BTHOME_MAC_LEN) == 0) {
            platz = i;
            anm = s_speicher.a[i];
            gen = s_stat[i].generation;
            break;
        }
    portEXIT_CRITICAL(&s_mux);
    if (platz < 0) { atomic_fetch_add(&s_fremde, 1); return; }

    uint32_t zaehler = 0;
    bthome_werte_t werte;
    const bthome_ergebnis_t erg = bthome_adv_lesen(daten, len, mac, anm.schluessel, &zaehler, &werte);
    memset(anm.schluessel, 0, sizeof(anm.schluessel));

    const int64_t jetzt = esp_timer_get_time();
    bool erste = false;
    portENTER_CRITICAL(&s_mux);
    statistik_t *s = &s_stat[platz];
    if (s->generation == gen) {          // zwischendurch neu angemeldet: verwerfen
        if (s->empfangen++ == 0) s->rssi_min = s->rssi_max = rssi;
        s->rssi = rssi;
        if (rssi < s->rssi_min) s->rssi_min = rssi;
        if (rssi > s->rssi_max) s->rssi_max = rssi;
        if (erg == BTHOME_OK) {
            if (bthome_folge_pruefen(&s->folge, zaehler) == BTHOME_FOLGE_NEU) {
                erste = s->letzte_us == 0;
                s->letzte_us = jetzt;
                s->zaehler = zaehler;
                s->werte = werte;
                // Die Uebergabe an raumtemp macht die Verwaltungsaufgabe:
                // Dort kann es NVS schreiben (Regelfuehler anlernen), und das
                // gehoert nicht in die NimBLE-Aufgabe.
                if (werte.temp_ok) s->weitergeben = true;
            }
        } else if (erg == BTHOME_MIC) {
            s->mic_fehler++;
        } else {
            s->format_fehler++;
        }
    }
    portEXIT_CRITICAL(&s_mux);
    if (erste) ESP_LOGI(TAG, "erstes BLE-Paket von %s (RSSI %d dBm)", anm.id, rssi);
}

// Neue Werte an raumtemp — als Meldung des Fuehlers mit seiner id, genau wie
// per WLAN. Laeuft in der Verwaltungsaufgabe, hoechstens eine Sekunde nach
// dem Empfang.
static void weiterreichen(void) {
    for (int i = 0; i < BLE_FUEHLER_MAX; i++) {
        char id[RAUMTEMP_ID_MAX], name[RAUMTEMP_NAME_MAX];
        bthome_werte_t w;
        bool los = false;
        portENTER_CRITICAL(&s_mux);
        if (s_speicher.a[i].id[0] && s_stat[i].weitergeben) {
            s_stat[i].weitergeben = false;
            strlcpy(id, s_speicher.a[i].id, sizeof(id));
            strlcpy(name, s_speicher.a[i].name, sizeof(name));
            w = s_stat[i].werte;
            los = true;
        }
        portEXIT_CRITICAL(&s_mux);
        if (!los) continue;

        // Ohne gespeicherten Namen (Anmeldung aus Speicherversion 1, noch kein
        // WLAN-Kontakt seit dem Update) den zuletzt gesehenen nehmen, statt
        // den Fuehler voruebergehend "Raumfühler" zu nennen.
        if (!name[0]) {
            raumtemp_fuehler_t f[RAUMTEMP_FUEHLER_MAX];
            const size_t n = raumtemp_fuehler_liste(f, RAUMTEMP_FUEHLER_MAX);
            for (size_t k = 0; k < n; k++)
                if (strcmp(f[k].id, id) == 0) strlcpy(name, f[k].name, sizeof(name));
        }

        const bool ok = raumtemp_extern_melden(w.temp_cC / 100.0f, name[0] ? name : NULL, id);
        if (ok && w.feuchte_ok && raumtemp_feuchte_melden(w.feuchte_cP / 100.0f))
            mqtt_raumsensor_gesehen();   // Feuchte-Entitaet ankuendigen

        uint32_t bisher = 0;
        portENTER_CRITICAL(&s_mux);
        if (ok) bisher = s_stat[i].weitergegeben++;
        portEXIT_CRITICAL(&s_mux);
        if (ok && bisher == 0)
            ESP_LOGI(TAG, "%s: BLE-Werte gehen ab jetzt in die Regelung ein", id);
    }
}

bool ble_empfang_frisch(const char *id) {
    if (!id || !id[0]) return false;
    const int64_t jetzt = esp_timer_get_time();
    bool frisch = false;
    portENTER_CRITICAL(&s_mux);
    for (int i = 0; i < BLE_FUEHLER_MAX; i++)
        if (s_speicher.a[i].id[0] && strcmp(s_speicher.a[i].id, id) == 0) {
            frisch = s_stat[i].letzte_us != 0 &&
                     jetzt - s_stat[i].letzte_us <= (int64_t)BLE_FRISCH_S * 1000000;
            break;
        }
    portEXIT_CRITICAL(&s_mux);
    return frisch;
}

static int gap_ereignis(struct ble_gap_event *e, void *arg) {
    (void)arg;
    switch (e->type) {
    case BLE_GAP_EVENT_DISC:
        paket(&e->disc.addr, e->disc.rssi, e->disc.data, e->disc.length_data);
        break;
    case BLE_GAP_EVENT_DISC_COMPLETE:
        atomic_store(&s_neu_starten, true);
        break;
    default:
        break;
    }
    return 0;
}

static void bei_sync(void) {
    atomic_store(&s_zustand, Z_BEREIT);
    atomic_store(&s_neu_starten, true);
}

static void bei_reset(int grund) {
    ESP_LOGW(TAG, "NimBLE-Reset (Grund %d)", grund);
    atomic_store(&s_zustand, Z_STARTET);
}

static void host_aufgabe(void *arg) {
    (void)arg;
    nimble_port_run();                 // kehrt erst bei nimble_port_stop() zurueck
    nimble_port_freertos_deinit();
}

// Scan mit Filterliste neu aufsetzen. Liefert false bei einem Fehler.
static bool scan_starten(void) {
    if (ble_gap_disc_active()) ble_gap_disc_cancel();
    atomic_store(&s_zustand, Z_BEREIT);

    ble_addr_t liste[BLE_FUEHLER_MAX];
    uint8_t n = 0;
    portENTER_CRITICAL(&s_mux);
    for (int i = 0; i < BLE_FUEHLER_MAX; i++) {
        if (!s_speicher.a[i].id[0]) continue;
        liste[n].type = BLE_ADDR_PUBLIC;
        for (int k = 0; k < BTHOME_MAC_LEN; k++) liste[n].val[k] = s_speicher.a[i].mac[BTHOME_MAC_LEN - 1 - k];
        n++;
    }
    portEXIT_CRITICAL(&s_mux);
    if (n == 0) {                       // nichts angemeldet: Funkzeit dem WLAN lassen
        fehler_setzen("");
        return true;
    }

    int rc = ble_gap_wl_set(liste, n);
    if (rc != 0) {
        ESP_LOGW(TAG, "Filterliste abgelehnt (rc=%d)", rc);
        fehler_setzen("Filterliste abgelehnt");
        return false;
    }
    uint8_t eigene = BLE_OWN_ADDR_PUBLIC;
    if (ble_hs_id_infer_auto(0, &eigene) != 0) eigene = BLE_OWN_ADDR_PUBLIC;
    const struct ble_gap_disc_params p = {
        .itvl = EINHEITEN(SCAN_INTERVALL_MS),
        .window = EINHEITEN(SCAN_FENSTER_MS),
        .filter_policy = BLE_HCI_SCAN_FILT_USE_WL,
        .limited = 0,
        .passive = 1,
        .filter_duplicates = 0,         // jede Wiederholung zaehlt fuer die Statistik
    };
    rc = ble_gap_disc(eigene, BLE_HS_FOREVER, &p, gap_ereignis, NULL);
    if (rc != 0) {
        ESP_LOGW(TAG, "Scan nicht gestartet (rc=%d)", rc);
        fehler_setzen("Scan nicht gestartet");
        return false;
    }
    fehler_setzen("");
    atomic_store(&s_zustand, Z_SCANNT);
    return true;
}

static void zusammenfassen(void) {
    const int64_t jetzt = esp_timer_get_time();
    for (int i = 0; i < BLE_FUEHLER_MAX; i++) {
        char id[RAUMTEMP_ID_MAX];
        statistik_t s;
        portENTER_CRITICAL(&s_mux);
        strlcpy(id, s_speicher.a[i].id, sizeof(id));
        s = s_stat[i];
        portEXIT_CRITICAL(&s_mux);
        if (!id[0]) continue;
        if (!s.letzte_us) {
            ESP_LOGI(TAG, "%s: noch kein gueltiges BLE-Paket (%lu Ereignisse, %lu MIC-Fehler)", id,
                     (unsigned long)s.empfangen, (unsigned long)s.mic_fehler);
            continue;
        }
        ESP_LOGI(TAG, "%s: %lu Meldungen, %lu verpasst, RSSI %d (%d..%d) dBm, zuletzt vor %lld s",
                 id, (unsigned long)s.folge.meldungen, (unsigned long)s.folge.verpasst,
                 s.rssi, s.rssi_min, s.rssi_max, (jetzt - s.letzte_us) / 1000000);
    }
}

static void verwaltung(void *arg) {
    (void)arg;
    // 1. Controller im C6 einschalten. Ab ESP-Hosted 2.5.2 ist er nach dem
    //    Start aus. Der Transport steht erst nach dem WLAN-Aufbau; bis dahin
    //    liefern die Aufrufe einen Fehler und es wird spaeter erneut versucht.
    bool init_ok = false;
    for (int versuch = 1;; versuch++) {
        if (!c6_update_busy()) {
            esp_err_t err = ESP_OK;
            if (!init_ok) {
                err = esp_hosted_bt_controller_init();
                init_ok = err == ESP_OK;
            }
            if (init_ok) err = esp_hosted_bt_controller_enable();
            if (init_ok && err == ESP_OK) break;
            ESP_LOGW(TAG, "BT-Controller im C6 nicht bereit (%s), Versuch %d",
                     esp_err_to_name(err), versuch);
            fehler_setzen(init_ok ? "Controller laesst sich nicht einschalten"
                                  : "Controller laesst sich nicht einrichten");
        }
        if (versuch >= 10) {
            atomic_store(&s_zustand, Z_FEHLER);
            vTaskDelete(NULL);
        }
        vTaskDelay(pdMS_TO_TICKS(versuch == 1 ? 5000 : 30000));
    }

    // 2. NimBLE-Host auf dem P4.
    const esp_err_t err = nimble_port_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "NimBLE startet nicht: %s", esp_err_to_name(err));
        fehler_setzen("NimBLE startet nicht");
        atomic_store(&s_zustand, Z_FEHLER);
        vTaskDelete(NULL);
    }
    ble_hs_cfg.sync_cb = bei_sync;
    ble_hs_cfg.reset_cb = bei_reset;
    nimble_port_freertos_init(host_aufgabe);
    ESP_LOGI(TAG, "BLE-Empfang laeuft (Pakete regeln, Scan %d/%d ms)", SCAN_FENSTER_MS, SCAN_INTERVALL_MS);

    // 3. Scan halten: neu aufsetzen nach Anmeldung, Ende oder Reset; waehrend
    //    eines C6-Updates ruht er.
    int64_t naechster_versuch = 0;
    int64_t naechste_zusammenfassung = esp_timer_get_time() + ZUSAMMENFASSUNG_US;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        const int64_t jetzt = esp_timer_get_time();
        const int z = atomic_load(&s_zustand);
        if (z == Z_BEREIT || z == Z_SCANNT) {
            if (c6_update_busy()) {
                if (ble_gap_disc_active()) ble_gap_disc_cancel();
                atomic_store(&s_zustand, Z_BEREIT);
                atomic_store(&s_neu_starten, true);
            } else if (atomic_load(&s_neu_starten) && jetzt >= naechster_versuch) {
                atomic_store(&s_neu_starten, false);
                if (!scan_starten()) {
                    naechster_versuch = jetzt + NEUVERSUCH_US;
                    atomic_store(&s_neu_starten, true);
                }
            }
        }
        weiterreichen();
        if (jetzt >= naechste_zusammenfassung) {
            naechste_zusammenfassung = jetzt + ZUSAMMENFASSUNG_US;
            zusammenfassen();
        }
    }
}

void ble_empfang_start(void) {
    if (s_gestartet) return;
    speicher_laden();
    if (settings_get().net_mode == NET_MODE_OFF) {
        atomic_store(&s_zustand, Z_AUS);
        return;
    }
    s_gestartet = true;
    atomic_store(&s_zustand, Z_STARTET);
    // 6 kB: raumtemp_extern_melden kann NVS schreiben (Regelfuehler anlernen)
    // und mit Fliesskomma loggen.
    if (xTaskCreate(verwaltung, "ble_verw", 6144, NULL, 4, NULL) != pdPASS) {
        fehler_setzen("Aufgabe nicht angelegt");
        atomic_store(&s_zustand, Z_FEHLER);
    }
}

// --- Diagnose ----------------------------------------------------------------
void ble_empfang_json(cJSON *o) {
    const int z = atomic_load(&s_zustand);
    char fehler[sizeof(s_fehler)];
    portENTER_CRITICAL(&s_mux);
    strlcpy(fehler, s_fehler, sizeof(fehler));
    portEXIT_CRITICAL(&s_mux);

    cJSON_AddStringToObject(o, "zustand", ZUSTAND_TEXT[z >= Z_AUS && z <= Z_FEHLER ? z : Z_FEHLER]);
    cJSON_AddStringToObject(o, "fehler", fehler);
    cJSON_AddBoolToObject(o, "regelt", true);           // die Werte gehen in raumtemp
    cJSON_AddNumberToObject(o, "frisch_s", BLE_FRISCH_S);
    cJSON *scan = cJSON_AddObjectToObject(o, "scan");
    if (scan) {
        cJSON_AddNumberToObject(scan, "intervall_ms", SCAN_INTERVALL_MS);
        cJSON_AddNumberToObject(scan, "fenster_ms", SCAN_FENSTER_MS);
    }
    cJSON_AddNumberToObject(o, "ereignisse", atomic_load(&s_ereignisse));
    cJSON_AddNumberToObject(o, "fremde", atomic_load(&s_fremde));

    raumtemp_fuehler_t gesehen[RAUMTEMP_FUEHLER_MAX];
    const size_t n_gesehen = raumtemp_fuehler_liste(gesehen, RAUMTEMP_FUEHLER_MAX);
    const int64_t jetzt = esp_timer_get_time();

    cJSON *liste = cJSON_AddArrayToObject(o, "fuehler");
    for (int i = 0; liste && i < BLE_FUEHLER_MAX; i++) {
        char id[RAUMTEMP_ID_MAX];
        uint8_t mac[BTHOME_MAC_LEN];
        statistik_t s;
        portENTER_CRITICAL(&s_mux);
        strlcpy(id, s_speicher.a[i].id, sizeof(id));
        memcpy(mac, s_speicher.a[i].mac, sizeof(mac));
        s = s_stat[i];
        portEXIT_CRITICAL(&s_mux);
        if (!id[0]) continue;

        cJSON *f = cJSON_CreateObject();
        if (!f) break;
        cJSON_AddStringToObject(f, "id", id);
        char name[RAUMTEMP_NAME_MAX] = "";
        if (!raumtemp_name(id, name, sizeof(name)))
            for (size_t k = 0; k < n_gesehen; k++)
                if (strcmp(gesehen[k].id, id) == 0) strlcpy(name, gesehen[k].name, sizeof(name));
        cJSON_AddStringToObject(f, "name", name);
        char adr[2 * BTHOME_MAC_LEN + 1];
        bthome_hex_schreiben(mac, sizeof(mac), adr, sizeof(adr));
        cJSON_AddStringToObject(f, "ble", adr);
        cJSON_AddNumberToObject(f, "empfangen", s.empfangen);
        cJSON_AddNumberToObject(f, "meldungen", s.folge.meldungen);
        cJSON_AddNumberToObject(f, "kopien", s.folge.kopien);
        cJSON_AddNumberToObject(f, "verpasst", s.folge.verpasst);
        cJSON_AddNumberToObject(f, "spruenge", s.folge.spruenge);
        cJSON_AddNumberToObject(f, "veraltet", s.folge.veraltet);
        cJSON_AddNumberToObject(f, "mic_fehler", s.mic_fehler);
        cJSON_AddNumberToObject(f, "format_fehler", s.format_fehler);
        cJSON_AddNumberToObject(f, "weitergegeben", s.weitergegeben);
        cJSON_AddBoolToObject(f, "frisch", s.letzte_us != 0 &&
                              jetzt - s.letzte_us <= (int64_t)BLE_FRISCH_S * 1000000);
        if (s.empfangen) {
            cJSON_AddNumberToObject(f, "rssi", s.rssi);
            cJSON_AddNumberToObject(f, "rssi_min", s.rssi_min);
            cJSON_AddNumberToObject(f, "rssi_max", s.rssi_max);
        }
        if (s.letzte_us) {
            cJSON_AddNumberToObject(f, "letzte_s", (double)((jetzt - s.letzte_us) / 1000000));
            cJSON_AddNumberToObject(f, "zaehler", s.zaehler);
            if (s.werte.temp_ok)     cJSON_AddNumberToObject(f, "grad", s.werte.temp_cC / 100.0);
            if (s.werte.feuchte_ok)  cJSON_AddNumberToObject(f, "feuchte", s.werte.feuchte_cP / 100.0);
            if (s.werte.spannung_ok) cJSON_AddNumberToObject(f, "spannung_v", s.werte.spannung_mV / 1000.0);
        }
        cJSON_AddItemToArray(liste, f);
    }
}
