// BLE-Empfang der Raumfuehler. Siehe ble_empfang.h.
#include "ble_empfang.h"

#include <stdatomic.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include "esp_hosted.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "ble_intern.h"
#include "bthome.h"
#include "c6_update.h"
#include "fuehlerfunk.h"
#include "mqtt.h"
#include "raumtemp.h"
#include "settings.h"

static const char *TAG = "ble";

#define NVS_BEREICH   "ble"
#define NVS_SCHLUESSEL "fuehler"
#define SPEICHER_VERSION 3              // 2 = mit gemeldetem Namen, 3 = mit Kopplung

// Passiver Scan: 40 ms von 160 ms (25 %). Der Fuehler sendet jede Meldung
// rund 300 ms lang alle 20 ms; selbst bei diesem Anteil faellt eine ganze
// Meldung nur aus, wenn alle ~15 Ereignisse daneben liegen. Mehr Scanzeit
// nimmt dem WLAN im C6 Sendezeit weg, weniger kostet Treffer — Stufe 1 soll
// genau das am echten Geraet zeigen.
#define SCAN_INTERVALL_MS   160
#define SCAN_FENSTER_MS      40
// Beim Koppeln hoert der P4 hoechstens eine Minute lang alles mit, dafuer dichter.
#define SUCH_INTERVALL_MS   100
#define SUCH_FENSTER_MS      60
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
    // Per Bluetooth gekoppelte Fuehler: Sie haben eine statische Zufallsadresse
    // und einen Rueckkanal (ble_link.c). 0/0 = per WLAN angemeldeter C3.
    uint8_t adr_typ;
    uint8_t gekoppelt;                // GEKOPPELT, dazu ABMELDEN
} anmeldung_t;
// ABMELDEN: entfernt, aber der Fuehler weiss es noch nicht. Gibt es nur
// zusammen mit GEKOPPELT; aeltere Fassungen lesen den Wert als gekoppelt.
#define GEKOPPELT 1u
#define ABMELDEN  2u

typedef struct {
    uint8_t     version;
    anmeldung_t a[BLE_FUEHLER_MAX];
} speicher_t;

// Version 1 speicherte ohne Namen, Version 2 ohne Kopplung. Solche Anmeldungen
// werden uebernommen, statt sie zu verwerfen — sonst empfinge ein Fuehler nach
// dem Update bis zu seinem naechsten WLAN-Kontakt nichts.
typedef struct {
    char    id[RAUMTEMP_ID_MAX];
    uint8_t mac[BTHOME_MAC_LEN];
    uint8_t schluessel[BTHOME_SCHLUESSEL_LEN];
} anmeldung_v1_t;

typedef struct {
    anmeldung_v1_t kern;
    char           name[RAUMTEMP_NAME_MAX];
} anmeldung_v2_t;

typedef struct {
    uint8_t        version;
    anmeldung_v1_t a[BLE_FUEHLER_MAX];
} speicher_v1_t;

typedef struct {
    uint8_t        version;
    anmeldung_v2_t a[BLE_FUEHLER_MAX];
} speicher_v2_t;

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
// Anmeldungen aendern HTTP-Aufgabe (C3) und Verwaltungsaufgabe (Kopplung).
static SemaphoreHandle_t s_schreibsperre;
static StaticSemaphore_t s_schreibsperre_speicher;

static void fehler_setzen(const char *text) {
    portENTER_CRITICAL(&s_mux);
    strlcpy(s_fehler, text, sizeof(s_fehler));
    portEXIT_CRITICAL(&s_mux);
}

// --- Speicher ------------------------------------------------------------
static void uebernehmen(anmeldung_t *a, const anmeldung_v1_t *alt, const char *name) {
    memcpy(a->id, alt->id, sizeof(a->id));
    memcpy(a->mac, alt->mac, sizeof(a->mac));
    memcpy(a->schluessel, alt->schluessel, sizeof(a->schluessel));
    if (name) memcpy(a->name, name, sizeof(a->name));
}

static void speicher_laden(void) {
    nvs_handle_t h;
    static union { speicher_t neu; speicher_v1_t v1; speicher_v2_t v2; } roh;   // ausserhalb des Stacks
    speicher_t s = { 0 };
    memset(&roh, 0, sizeof(roh));
    size_t len = sizeof(roh);
    if (nvs_open(NVS_BEREICH, NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_blob(h, NVS_SCHLUESSEL, &roh, &len) == ESP_OK) {
            const uint8_t version = roh.neu.version;
            if (len == sizeof(speicher_t) && version == SPEICHER_VERSION) {
                s = roh.neu;
            } else if ((len == sizeof(speicher_v1_t) && version == 1) ||
                       (len == sizeof(speicher_v2_t) && version == 2)) {
                s.version = SPEICHER_VERSION;
                for (int i = 0; i < BLE_FUEHLER_MAX; i++)
                    uebernehmen(&s.a[i], version == 1 ? &roh.v1.a[i] : &roh.v2.a[i].kern,
                                version == 1 ? NULL : roh.v2.a[i].name);
                ESP_LOGI(TAG, "BLE-Anmeldungen aus Speicherversion %u uebernommen", version);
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

static speicher_t speicher_kopie(void) {
    portENTER_CRITICAL(&s_mux);
    const speicher_t s = s_speicher;
    portEXIT_CRITICAL(&s_mux);
    return s;
}

// Schreibt die geaenderte Kopie und uebernimmt sie erst nach Erfolg. Nur bei
// geaenderten Funkdaten beginnt die Statistik von vorn und muss die Filterliste
// neu in den C6. Ein neuer Name allein nicht. Mit gehaltener Schreibsperre.
static esp_err_t speicher_uebernehmen(speicher_t *s) {
    s->version = SPEICHER_VERSION;
    const esp_err_t err = speicher_schreiben(s);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "BLE-Anmeldung nicht gespeichert: %s", esp_err_to_name(err));
        return err;
    }
    bool funk_neu = false;
    portENTER_CRITICAL(&s_mux);
    for (int i = 0; i < BLE_FUEHLER_MAX; i++)
        if (!funkdaten_gleich(&s_speicher.a[i], &s->a[i])) {
            const uint32_t gen = s_stat[i].generation + 1;
            memset(&s_stat[i], 0, sizeof(s_stat[i]));
            s_stat[i].generation = gen;
            funk_neu = true;
        }
    s_speicher = *s;
    portEXIT_CRITICAL(&s_mux);
    if (funk_neu) atomic_store(&s_neu_starten, true);
    return ESP_OK;
}

// Legt eine Anmeldung unter ihrer id ab, sonst auf einem freien Platz.
static ble_anmeldung_t ablegen(const anmeldung_t *neu, int *wohin) {
    if (!s_schreibsperre) return BLE_ANM_SPEICHER;      // noch nicht geladen
    xSemaphoreTake(s_schreibsperre, portMAX_DELAY);
    speicher_t s = speicher_kopie();
    ble_anmeldung_t erg;
    int platz = -1, frei = -1;
    bool gehoert_gekoppeltem = false;
    for (int i = 0; i < BLE_FUEHLER_MAX; i++) {
        if (!s.a[i].id[0]) { if (frei < 0) frei = i; continue; }
        const bool id_gleich = strcmp(s.a[i].id, neu->id) == 0;
        if (id_gleich) platz = i;
        if (s.a[i].gekoppelt && (id_gleich || memcmp(s.a[i].mac, neu->mac, BTHOME_MAC_LEN) == 0))
            gehoert_gekoppeltem = true;
    }
    if (platz < 0 ? frei < 0 : memcmp(&s.a[platz], neu, sizeof(*neu)) == 0) {
        erg = platz < 0 ? BLE_ANM_VOLL : BLE_ANM_UNVERAENDERT;
    } else if (gehoert_gekoppeltem && !neu->gekoppelt) {
        // Einen gekoppelten Fuehler ersetzt nur eine neue Kopplung, keine
        // WLAN-Meldung, die seine Kennung benutzt.
        erg = BLE_ANM_UNGUELTIG;
    } else {
        if (platz < 0) platz = frei;
        // Dieselbe BLE-Adresse unter einer anderen ID gibt es nicht zweimal.
        for (int i = 0; i < BLE_FUEHLER_MAX; i++)
            if (i != platz && s.a[i].id[0] && memcmp(s.a[i].mac, neu->mac, BTHOME_MAC_LEN) == 0)
                memset(&s.a[i], 0, sizeof(s.a[i]));
        s.a[platz] = *neu;
        erg = speicher_uebernehmen(&s) == ESP_OK ? BLE_ANM_NEU : BLE_ANM_SPEICHER;
    }
    memset(&s, 0, sizeof(s));
    xSemaphoreGive(s_schreibsperre);
    if (erg == BLE_ANM_NEU) ESP_LOGI(TAG, "Fuehler %s angemeldet (\"%s\")", neu->id, neu->name);
    if (wohin) *wohin = platz;
    return erg;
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
    const ble_anmeldung_t erg = ablegen(&neu, NULL);
    memset(&neu, 0, sizeof(neu));
    return erg;
}

// --- Plaetze fuer ble_link.c ----------------------------------------------
static ble_addr_t adresse(const anmeldung_t *a) {
    ble_addr_t adr = { .type = a->adr_typ };
    for (int i = 0; i < BTHOME_MAC_LEN; i++) adr.val[i] = a->mac[BTHOME_MAC_LEN - 1 - i];
    return adr;
}

int ble_platz_koppeln(const ble_addr_t *adr, const uint8_t schluessel[16]) {
    anmeldung_t neu = { .adr_typ = adr->type, .gekoppelt = GEKOPPELT };   // eine neue Kopplung hebt ABMELDEN auf
    for (int i = 0; i < BTHOME_MAC_LEN; i++) neu.mac[i] = adr->val[BTHOME_MAC_LEN - 1 - i];
    memcpy(neu.schluessel, schluessel, sizeof(neu.schluessel));
    bthome_hex_schreiben(neu.mac, sizeof(neu.mac), neu.id, sizeof(neu.id));
    ff_werksname(neu.id, neu.name, sizeof(neu.name));
    int platz = -1;
    const ble_anmeldung_t erg = ablegen(&neu, &platz);
    memset(&neu, 0, sizeof(neu));
    return erg == BLE_ANM_NEU || erg == BLE_ANM_UNVERAENDERT ? platz : -1;
}

bool ble_platz(int platz, ble_platz_t *p) {
    if (platz < 0 || platz >= BLE_FUEHLER_MAX) return false;
    portENTER_CRITICAL(&s_mux);
    const anmeldung_t *a = &s_speicher.a[platz];
    strlcpy(p->id, a->id, sizeof(p->id));
    strlcpy(p->name, a->name, sizeof(p->name));
    p->gekoppelt = a->gekoppelt & GEKOPPELT;
    p->abmelden = a->gekoppelt & ABMELDEN;
    portEXIT_CRITICAL(&s_mux);
    return p->id[0] != '\0';
}

bool ble_platz_frei(void) {
    ble_platz_t p;
    for (int i = 0; i < BLE_FUEHLER_MAX; i++)
        if (!ble_platz(i, &p)) return true;
    return false;
}

// --- Empfang ---------------------------------------------------------------
// Laeuft in der NimBLE-Host-Aufgabe. Kurz halten: eine Entschluesselung von
// hoechstens 31 Byte, Zaehler und Statistik.
// Rueckgabe: Platz eines gekoppelten Fuehlers, wenn das Paket gueltig und neu
// war, sonst -1. Genau dann ist er fuer den Rueckkanal erreichbar.
// *sprung: Der Zaehler ist weit gesprungen, der Fuehler kam also eben aus
// einem Neustart (oder war lange weg) und kennt den Zustand der Heizung nicht.
static int paket(const ble_addr_t *adr, int8_t rssi, const uint8_t *daten, uint8_t len, bool *sprung) {
    *sprung = false;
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
    if (platz < 0) { atomic_fetch_add(&s_fremde, 1); return -1; }

    uint32_t zaehler = 0;
    bthome_werte_t werte;
    const bthome_ergebnis_t erg = bthome_adv_lesen(daten, len, mac, anm.schluessel, &zaehler, &werte);
    memset(anm.schluessel, 0, sizeof(anm.schluessel));

    const int64_t jetzt = esp_timer_get_time();
    bool erste = false, neu = false;
    portENTER_CRITICAL(&s_mux);
    statistik_t *s = &s_stat[platz];
    if (s->generation == gen) {          // zwischendurch neu angemeldet: verwerfen
        if (s->empfangen++ == 0) s->rssi_min = s->rssi_max = rssi;
        s->rssi = rssi;
        if (rssi < s->rssi_min) s->rssi_min = rssi;
        if (rssi > s->rssi_max) s->rssi_max = rssi;
        if (erg == BTHOME_OK) {
            const uint32_t spruenge = s->folge.spruenge;
            if (bthome_folge_pruefen(&s->folge, zaehler) == BTHOME_FOLGE_NEU) {
                neu = true;
                *sprung = s->folge.spruenge != spruenge;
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
    return neu && anm.gekoppelt ? platz : -1;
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
            los = !(s_speicher.a[i].gekoppelt & ABMELDEN);     // entfernt: regelt nicht mehr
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

bool ble_empfang_akku(const char *id, uint16_t *mV) {
    if (!id || !id[0]) return false;
    const int64_t jetzt = esp_timer_get_time();
    bool ok = false;
    portENTER_CRITICAL(&s_mux);
    for (int i = 0; i < BLE_FUEHLER_MAX; i++)
        if (s_speicher.a[i].id[0] && strcmp(s_speicher.a[i].id, id) == 0) {
            ok = s_stat[i].letzte_us != 0 && jetzt - s_stat[i].letzte_us <= 1800LL * 1000000 &&
                 s_stat[i].werte.spannung_ok;
            if (ok) *mV = s_stat[i].werte.spannung_mV;
            break;
        }
    portEXIT_CRITICAL(&s_mux);
    return ok;
}

static int gap_ereignis(struct ble_gap_event *e, void *arg) {
    (void)arg;
    switch (e->type) {
    case BLE_GAP_EVENT_DISC: {
        ble_link_anzeige(&e->disc);
        bool sprung;
        const int platz = paket(&e->disc.addr, e->disc.rssi, e->disc.data, e->disc.length_data, &sprung);
        if (platz >= 0) ble_link_meldung(platz, &e->disc.addr, sprung);
        break;
    }
    case BLE_GAP_EVENT_DISC_COMPLETE:
        atomic_store(&s_neu_starten, true);
        break;
    default:
        break;
    }
    return 0;
}

bool ble_empfang_bereit(void) {
    const int z = atomic_load(&s_zustand);
    return z == Z_BEREIT || z == Z_SCANNT;
}

void ble_scan_neu(void) { atomic_store(&s_neu_starten, true); }

// Loescht Anmeldung und Bindung. War er der Regelfuehler, gilt wieder der
// naechste Melder.
// Regelt nicht mehr und steht nicht mehr zur Auswahl.
static void aus_regelung_nehmen(const char *id) {
    char regel[RAUMTEMP_ID_MAX];
    raumtemp_regelfuehler(regel, sizeof(regel));
    if (strcmp(regel, id) == 0) raumtemp_regelfuehler_setzen("");
    raumtemp_fuehler_vergessen(id);
}

bool ble_platz_leeren(const char *id) {
    if (!s_schreibsperre) return false;
    ble_addr_t adr = { 0 };
    bool gekoppelt = false, ok = false;
    xSemaphoreTake(s_schreibsperre, portMAX_DELAY);
    speicher_t s = speicher_kopie();
    for (int i = 0; i < BLE_FUEHLER_MAX; i++) {
        if (!s.a[i].id[0] || strcmp(s.a[i].id, id) != 0) continue;
        gekoppelt = s.a[i].gekoppelt;
        adr = adresse(&s.a[i]);
        memset(&s.a[i], 0, sizeof(s.a[i]));
        ok = speicher_uebernehmen(&s) == ESP_OK;
        break;
    }
    memset(&s, 0, sizeof(s));
    xSemaphoreGive(s_schreibsperre);
    if (!ok) return false;
    if (gekoppelt) ble_store_util_delete_peer(&adr);
    aus_regelung_nehmen(id);
    return true;
}

bool ble_platz_abmelden(const char *id) {
    if (!s_schreibsperre || !id || !id[0]) return false;
    bool ok = false;
    xSemaphoreTake(s_schreibsperre, portMAX_DELAY);
    speicher_t s = speicher_kopie();
    for (int i = 0; i < BLE_FUEHLER_MAX; i++) {
        if (!s.a[i].id[0] || strcmp(s.a[i].id, id) != 0 || !(s.a[i].gekoppelt & GEKOPPELT)) continue;
        s.a[i].gekoppelt |= ABMELDEN;
        ok = speicher_uebernehmen(&s) == ESP_OK;
        break;
    }
    memset(&s, 0, sizeof(s));
    xSemaphoreGive(s_schreibsperre);
    if (ok) aus_regelung_nehmen(id);
    return ok;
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

// Scan neu aufsetzen: im Betrieb mit Filterliste, beim Koppeln offen. Liefert
// false bei einem Fehler. Nur mit belegtem Funk (ble_funk_belegen).
static bool scan_starten(void) {
    if (ble_gap_disc_active()) ble_gap_disc_cancel();
    atomic_store(&s_zustand, Z_BEREIT);

    ble_addr_t liste[BLE_FUEHLER_MAX];
    uint8_t n = 0;
    portENTER_CRITICAL(&s_mux);
    for (int i = 0; i < BLE_FUEHLER_MAX; i++) {
        if (!s_speicher.a[i].id[0]) continue;
        liste[n++] = adresse(&s_speicher.a[i]);
    }
    portEXIT_CRITICAL(&s_mux);
    const bool sucht = ble_link_sucht();
    if (n == 0 && !sucht) {             // nichts angemeldet: Funkzeit dem WLAN lassen
        fehler_setzen("");
        return true;
    }

    int rc = sucht ? 0 : ble_gap_wl_set(liste, n);
    if (rc != 0) {
        ESP_LOGW(TAG, "Filterliste abgelehnt (rc=%d)", rc);
        fehler_setzen("Filterliste abgelehnt");
        return false;
    }
    uint8_t eigene = BLE_OWN_ADDR_PUBLIC;
    if (ble_hs_id_infer_auto(0, &eigene) != 0) eigene = BLE_OWN_ADDR_PUBLIC;
    const struct ble_gap_disc_params p = {
        .itvl = EINHEITEN(sucht ? SUCH_INTERVALL_MS : SCAN_INTERVALL_MS),
        .window = EINHEITEN(sucht ? SUCH_FENSTER_MS : SCAN_FENSTER_MS),
        .filter_policy = sucht ? BLE_HCI_SCAN_FILT_NO_WL : BLE_HCI_SCAN_FILT_USE_WL,
        .limited = 0,
        .passive = 1,
        // Im Betrieb zaehlt jede Wiederholung fuer die Statistik. Beim Suchen
        // reicht jedes Geraet einmal, das schont die SDIO-Strecke zum C6.
        .filter_duplicates = sucht,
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
    ble_link_einrichten();
    nimble_port_freertos_init(host_aufgabe);
    ESP_LOGI(TAG, "BLE-Empfang laeuft (Pakete regeln, Scan %d/%d ms)", SCAN_FENSTER_MS, SCAN_INTERVALL_MS);

    // 3. Scan halten: neu aufsetzen nach Anmeldung, Ende oder Reset; waehrend
    //    eines C6-Updates ruht er.
    int64_t naechster_versuch = 0;
    int64_t naechste_zusammenfassung = esp_timer_get_time() + ZUSAMMENFASSUNG_US;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(ble_link_takt_ms()));
        const int64_t jetzt = esp_timer_get_time();
        const int z = atomic_load(&s_zustand);
        if (z == Z_BEREIT || z == Z_SCANNT) {
            if (c6_update_busy()) {
                if (ble_gap_disc_active()) ble_gap_disc_cancel();
                atomic_store(&s_zustand, Z_BEREIT);
                atomic_store(&s_neu_starten, true);
            } else if (atomic_load(&s_neu_starten) && (jetzt >= naechster_versuch || ble_link_sucht()) &&
                       ble_funk_belegen()) {          // sonst laeuft gerade eine Verbindung
                atomic_store(&s_neu_starten, false);
                if (!scan_starten()) {
                    naechster_versuch = jetzt + NEUVERSUCH_US;
                    atomic_store(&s_neu_starten, true);
                }
                ble_funk_freigeben();
            }
        }
        ble_link_takt();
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
    if (!s_schreibsperre) s_schreibsperre = xSemaphoreCreateMutexStatic(&s_schreibsperre_speicher);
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

    ble_link_json(o);

    raumtemp_fuehler_t gesehen[RAUMTEMP_FUEHLER_MAX];
    const size_t n_gesehen = raumtemp_fuehler_liste(gesehen, RAUMTEMP_FUEHLER_MAX);
    const int64_t jetzt = esp_timer_get_time();

    cJSON *liste = cJSON_AddArrayToObject(o, "fuehler");
    for (int i = 0; liste && i < BLE_FUEHLER_MAX; i++) {
        char id[RAUMTEMP_ID_MAX];
        uint8_t mac[BTHOME_MAC_LEN];
        statistik_t s;
        portENTER_CRITICAL(&s_mux);
        const bool gekoppelt = s_speicher.a[i].gekoppelt & GEKOPPELT;
        const bool abmelden = s_speicher.a[i].gekoppelt & ABMELDEN;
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
        cJSON_AddBoolToObject(f, "gekoppelt", gekoppelt);
        cJSON_AddBoolToObject(f, "wird_entfernt", abmelden);
        ble_link_fuehler_json(f, i);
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
            if (s.werte.spannung_ok) {
                cJSON_AddNumberToObject(f, "spannung_v", s.werte.spannung_mV / 1000.0);
                cJSON_AddBoolToObject(f, "akku_schwach", s.werte.spannung_mV < FF_AKKU_WARN_MV);
            }
        }
        cJSON_AddItemToArray(liste, f);
    }
}
