"""BLE-Empfang: gueltige Pakete regeln, alles andere nicht.

Uebersetzt den echten Produktionscode aus firmware/main/ble_empfang.c (Speicher,
Anmeldung, Paketpruefung, Weitergabe an raumtemp, Frische) mit der echten
BTHome-Komponente. Die Pakete baut derselbe Code, mit dem der Raumfuehler
sendet. Geprueft wird von Ende zu Ende: Anmeldung -> Paket -> raumtemp.
"""
from pathlib import Path
import subprocess, tempfile

repo = Path(__file__).resolve().parents[1]
quelle = (repo / 'firmware/main/ble_empfang.c').read_text(encoding='utf-8')
a = quelle.index('static const char *TAG = "ble";')
b = quelle.index('static int gap_ereignis(')
ausschnitt = quelle[a:b]
# Entfernen und Abmelden (liegen hinter dem GAP-Teil)
c = quelle.index('static void aus_regelung_nehmen(')
ausschnitt_entfernen = quelle[c:quelle.index('static void bei_sync(')]

web = (repo / 'firmware/main/webserver.c').read_text(encoding='utf-8')
h = web.index('static esp_err_t api_raumtemp_get(')
handler = web[h:web.index('\n}\n', h)]
# Die Antwort traegt die Bestaetigung nur fuer einen Melder mit id, und der
# Name geht mit in die Anmeldung (sonst hiessen BLE-Meldungen "Raumfühler").
assert 'ble_empfang_anmelden(id, name, ble_adr, ble_key)' in handler
assert '"ble_empfang", ble_empfang_frisch(id)' in handler
assert '"wlan_takt_s", BLE_WLAN_TAKT_S' in handler
assert handler.index('if (ok && id[0]) {') < handler.index('"ble_empfang"')

code = r'''
#define _GNU_SOURCE
#include <assert.h>
#include <math.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "esp_err.h"
#include "esp_log.h"
#include "nvs.h"
#include "bthome.h"
#include "raumtemp.h"
#include "mqtt.h"
#include "ble_empfang.h"
#include "ble_intern.h"
#include "fuehlerfunk.h"

// Schreibsperre: Der Test laeuft in einer Aufgabe, prueft aber die Paarung.
typedef struct { int offen; } StaticSemaphore_t;
typedef StaticSemaphore_t *SemaphoreHandle_t;
#ifndef portMAX_DELAY
#define portMAX_DELAY 0xffffffffu
#endif
#define xSemaphoreTake(h, t) ((void)(t), assert((h)->offen == 0), (h)->offen = 1)
#define xSemaphoreGive(h)    (assert((h)->offen == 1), (h)->offen = 0)

#define ESP_ERR_NVS_NOT_FOUND 0x1102
static const char *esp_err_to_name(esp_err_t e) { (void)e; return "?"; }

// glibc vor 2.38 kennt kein strlcpy (die Stub-Kopfdatei deklariert es).
size_t strlcpy(char *d, const char *q, size_t n) {
    size_t l = strlen(q);
    if (n) { size_t k = l < n - 1 ? l : n - 1; memcpy(d, q, k); d[k] = 0; }
    return l;
}

// --- Zeit ---
static int64_t jetzt_us = 1000000;
int64_t esp_timer_get_time(void) { return jetzt_us; }

// --- NVS: ein Blob ---
static uint8_t nvs_blob[1024];
static size_t nvs_len;
static int nvs_schreibvorgaenge;
esp_err_t nvs_open(const char *b, int m, nvs_handle_t *h) { (void)b; (void)m; *h = 1; return ESP_OK; }
void nvs_close(nvs_handle_t h) { (void)h; }
esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return ESP_OK; }
esp_err_t nvs_get_blob(nvs_handle_t h, const char *k, void *out, size_t *len) {
    (void)h; (void)k;
    if (!nvs_len) return ESP_ERR_NVS_NOT_FOUND;
    if (*len < nvs_len) return ESP_FAIL;
    memcpy(out, nvs_blob, nvs_len); *len = nvs_len; return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t h, const char *k, const void *v, size_t len) {
    (void)h; (void)k; assert(len <= sizeof(nvs_blob));
    memcpy(nvs_blob, v, len); nvs_len = len; nvs_schreibvorgaenge++; return ESP_OK;
}

// --- raumtemp / mqtt: mitschreiben ---
static int meldungen; static float zuletzt_grad, zuletzt_feuchte;
static char zuletzt_id[32], zuletzt_name[32]; static bool zuletzt_ohne_name;
static bool melden_ok = true;
static int feuchte_meldungen, mqtt_gesehen;
bool raumtemp_extern_melden(float g, const char *name, const char *id) {
    if (!melden_ok) return false;
    meldungen++; zuletzt_grad = g; strlcpy(zuletzt_id, id, sizeof(zuletzt_id));
    zuletzt_ohne_name = !name; strlcpy(zuletzt_name, name ? name : "", sizeof(zuletzt_name));
    return true;
}
bool raumtemp_feuchte_melden(float p) { feuchte_meldungen++; zuletzt_feuchte = p; return true; }
void mqtt_raumsensor_gesehen(void) { mqtt_gesehen++; }
static char regel_stub[32], vergessen_id[32]; static int bindungen_geloescht;
void raumtemp_regelfuehler(char *id, size_t len) { strlcpy(id, regel_stub, len); }
void raumtemp_regelfuehler_setzen(const char *id) { strlcpy(regel_stub, id ? id : "", sizeof(regel_stub)); }
void raumtemp_fuehler_vergessen(const char *id) { strlcpy(vergessen_id, id, sizeof(vergessen_id)); }
int ble_store_util_delete_peer(const ble_addr_t *a) { (void)a; bindungen_geloescht++; return 0; }
static raumtemp_fuehler_t liste[RAUMTEMP_FUEHLER_MAX]; static size_t liste_n;
size_t raumtemp_fuehler_liste(raumtemp_fuehler_t *l, size_t max) {
    size_t n = liste_n < max ? liste_n : max; memcpy(l, liste, n * sizeof(*l)); return n;
}

''' + ausschnitt + ausschnitt_entfernen + r'''

static const uint8_t MAC[6] = {0xaa,0xbb,0xcc,0x00,0xa1,0xb2};
static const uint8_t KEY[16] = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16};
static const char *KEY_HEX = "0102030405060708090a0b0c0d0e0f10";

static void senden(const uint8_t mac[6], const uint8_t key[16], uint32_t zaehler, float grad, float feuchte) {
    bthome_werte_t w = { .temp_ok = true, .temp_cC = (int16_t)lroundf(grad * 100),
                         .feuchte_ok = true, .feuchte_cP = (uint16_t)lroundf(feuchte * 100) };
    uint8_t adv[BTHOME_ADV_MAX];
    size_t n = bthome_adv_bauen(adv, sizeof(adv), mac, key, zaehler, &w);
    assert(n > 0);
    ble_addr_t a = { .type = 0 };
    for (int i = 0; i < 6; i++) a.val[i] = mac[5 - i];     // NimBLE: niederwertig zuerst
    bool sprung;
    paket(&a, -60, adv, (uint8_t)n, &sprung);
}

static bool letzter_sprung;
static int senden_von(const ble_addr_t *a, const uint8_t mac[6], const uint8_t key[16], uint32_t zaehler,
                      float grad, float feuchte) {
    bthome_werte_t w = { .temp_ok = true, .temp_cC = (int16_t)lroundf(grad * 100),
                         .feuchte_ok = true, .feuchte_cP = (uint16_t)lroundf(feuchte * 100) };
    uint8_t adv[BTHOME_ADV_MAX];
    return paket(a, -70, adv, (uint8_t)bthome_adv_bauen(adv, sizeof(adv), mac, key, zaehler, &w), &letzter_sprung);
}

static int fehler;
#define PRUEFE(b, t) do { if (!(b)) { printf("  FAIL %s (Zeile %d)\n", t, __LINE__); fehler++; } } while (0)

int main(void) {
    speicher_laden();
    PRUEFE(ble_empfang_anmelden("aabbcc00a1b0", "x", "aabbcc00a1b2", KEY_HEX) == BLE_ANM_SPEICHER,
           "vor dem Start nimmt der Empfang nichts an");
    s_schreibsperre = &s_schreibsperre_speicher;
    PRUEFE(!ble_empfang_frisch("aabbcc00a1b0"), "ohne Anmeldung nichts frisch");

    // Anmeldung per WLAN
    PRUEFE(ble_empfang_anmelden("aabbcc00a1b0", "Raumfühler a1b0", "aabbcc00a1b2", KEY_HEX) == BLE_ANM_NEU,
           "Anmeldung neu");
    PRUEFE(atomic_load(&s_neu_starten), "neue Anmeldung setzt den Scan neu auf");
    PRUEFE(nvs_len == sizeof(speicher_t) && nvs_blob[0] == SPEICHER_VERSION, "gespeichert als Version 3");
    PRUEFE(ble_empfang_anmelden("aabbcc00a1b0", "Raumfühler a1b0", "aabbcc00a1b2", KEY_HEX) == BLE_ANM_UNVERAENDERT,
           "gleiche Anmeldung schreibt nicht");
    PRUEFE(!ble_empfang_frisch("aabbcc00a1b0"), "angemeldet, aber noch kein Paket");

    // Erstes Paket -> geht in raumtemp ein
    senden(MAC, KEY, 5, 21.37f, 45.5f);
    PRUEFE(meldungen == 0, "nicht aus der NimBLE-Aufgabe heraus melden");
    weiterreichen();
    PRUEFE(meldungen == 1 && strcmp(zuletzt_id, "aabbcc00a1b0") == 0, "Paket meldet unter der WLAN-id");
    PRUEFE(fabsf(zuletzt_grad - 21.37f) < 0.001f, "Temperatur mit Hundertsteln");
    PRUEFE(strcmp(zuletzt_name, "Raumfühler a1b0") == 0, "gemeldeter Name aus der Anmeldung");
    PRUEFE(feuchte_meldungen == 1 && fabsf(zuletzt_feuchte - 45.5f) < 0.01f && mqtt_gesehen == 1, "Feuchte weitergegeben");
    PRUEFE(ble_empfang_frisch("aabbcc00a1b0"), "frisch nach dem Paket");
    PRUEFE(s_stat[0].weitergegeben == 1, "Zaehler weitergegeben");
    weiterreichen();
    PRUEFE(meldungen == 1, "ohne neues Paket keine zweite Meldung");

    // Kopien desselben Zaehlers, aeltere Zaehler, falscher Schluessel, fremde Adresse
    senden(MAC, KEY, 5, 30.0f, 45.5f); weiterreichen();
    PRUEFE(meldungen == 1, "Wiederholung desselben Zaehlers regelt nicht");
    senden(MAC, KEY, 4, 30.0f, 45.5f); weiterreichen();
    PRUEFE(meldungen == 1 && s_stat[0].folge.veraltet == 1, "aelterer Zaehler (Wiederholungsangriff) regelt nicht");
    uint8_t falsch[16]; memcpy(falsch, KEY, 16); falsch[15] ^= 1;
    senden(MAC, falsch, 9, 30.0f, 45.5f); weiterreichen();
    PRUEFE(meldungen == 1 && s_stat[0].mic_fehler == 1, "falscher Schluessel regelt nicht");
    const uint8_t fremd[6] = {0x11,0x22,0x33,0x44,0x55,0x66};
    senden(fremd, KEY, 10, 30.0f, 45.5f); weiterreichen();
    PRUEFE(meldungen == 1 && atomic_load(&s_fremde) == 1, "fremde Adresse regelt nicht");

    // Naechste Minute
    jetzt_us += 60 * 1000000LL;
    senden(MAC, KEY, 6, 21.6f, 46.0f); weiterreichen();
    PRUEFE(meldungen == 2 && fabsf(zuletzt_grad - 21.6f) < 0.001f, "naechstes Paket regelt");

    // Frische: 150 s gelten, 151 s nicht mehr
    jetzt_us += 150 * 1000000LL;
    PRUEFE(ble_empfang_frisch("aabbcc00a1b0"), "nach 150 s noch frisch");
    jetzt_us += 1000000;
    PRUEFE(!ble_empfang_frisch("aabbcc00a1b0"), "nach 151 s nicht mehr frisch");
    PRUEFE(!ble_empfang_frisch("anderer") && !ble_empfang_frisch("") && !ble_empfang_frisch(NULL),
           "unbekannte id nie frisch");

    // Name aendert sich: gespeichert, Statistik bleibt, Scan bleibt
    atomic_store(&s_neu_starten, false);
    const int schreib = nvs_schreibvorgaenge;
    PRUEFE(ble_empfang_anmelden("aabbcc00a1b0", "Gartenhaus", "aabbcc00a1b2", KEY_HEX) == BLE_ANM_NEU,
           "neuer Name wird gespeichert");
    PRUEFE(nvs_schreibvorgaenge == schreib + 1, "genau ein Schreibvorgang");
    PRUEFE(s_stat[0].folge.meldungen == 2 && s_stat[0].weitergegeben == 2, "Namensaenderung nullt die Statistik nicht");
    PRUEFE(!atomic_load(&s_neu_starten), "Namensaenderung startet den Scan nicht neu");
    jetzt_us += 60 * 1000000LL;
    senden(MAC, KEY, 7, 22.0f, 46.0f); weiterreichen();
    PRUEFE(meldungen == 3 && strcmp(zuletzt_name, "Gartenhaus") == 0, "neuer Name gilt fuer BLE-Meldungen");

    // Unplausibler Wert (raumtemp lehnt ab) zaehlt nicht als weitergegeben
    melden_ok = false;
    senden(MAC, KEY, 8, 22.0f, 46.0f); weiterreichen();
    PRUEFE(s_stat[0].weitergegeben == 3 && feuchte_meldungen == 3, "abgelehnter Wert: keine Feuchte, nicht gezaehlt");
    melden_ok = true;

    // Neuer Schluessel (Fuehler-NVS geloescht): alles von vorn
    PRUEFE(ble_empfang_anmelden("aabbcc00a1b0", "Gartenhaus", "aabbcc00a1b2",
                                "ffeeddccbbaa99887766554433221100") == BLE_ANM_NEU, "neuer Schluessel");
    PRUEFE(!ble_empfang_frisch("aabbcc00a1b0") && s_stat[0].weitergegeben == 0, "neuer Schluessel nullt die Statistik");
    senden(MAC, KEY, 9, 22.0f, 46.0f); weiterreichen();
    PRUEFE(meldungen == 3 && s_stat[0].mic_fehler == 1, "Paket mit altem Schluessel regelt nicht mehr");

    // --- Uebernahme einer Anmeldung aus Speicherversion 1 (ohne Namen) ---
    speicher_v1_t alt; memset(&alt, 0, sizeof(alt));
    alt.version = 1;
    strlcpy(alt.a[2].id, "aabbcc00a1b0", sizeof(alt.a[2].id));
    memcpy(alt.a[2].mac, MAC, 6); memcpy(alt.a[2].schluessel, KEY, 16);
    memcpy(nvs_blob, &alt, sizeof(alt)); nvs_len = sizeof(alt);
    memset(s_stat, 0, sizeof(s_stat));
    speicher_laden();
    PRUEFE(strcmp(s_speicher.a[2].id, "aabbcc00a1b0") == 0 && !s_speicher.a[2].name[0] &&
           memcmp(s_speicher.a[2].schluessel, KEY, 16) == 0, "V1-Anmeldung uebernommen");
    liste_n = 1; strlcpy(liste[0].id, "aabbcc00a1b0", sizeof(liste[0].id));
    strlcpy(liste[0].name, "Gartenhaus", sizeof(liste[0].name));
    const int vorher = meldungen;
    senden(MAC, KEY, 1000, 19.5f, 50.0f); weiterreichen();
    PRUEFE(meldungen == vorher + 1 && strcmp(zuletzt_name, "Gartenhaus") == 0,
           "ohne gespeicherten Namen gilt der zuletzt gesehene");
    liste_n = 0;
    senden(MAC, KEY, 1001, 19.6f, 50.0f); weiterreichen();
    PRUEFE(meldungen == vorher + 2 && zuletzt_ohne_name, "ganz ohne Namen meldet raumtemp den Werksnamen");

    // --- Uebernahme aus Speicherversion 2 (mit Namen, ohne Kopplung) ---
    speicher_v2_t v2; memset(&v2, 0, sizeof(v2));
    v2.version = 2;
    strlcpy(v2.a[1].kern.id, "aabbcc00a1b0", sizeof(v2.a[1].kern.id));
    memcpy(v2.a[1].kern.mac, MAC, 6); memcpy(v2.a[1].kern.schluessel, KEY, 16);
    strlcpy(v2.a[1].name, "Gartenhaus", sizeof(v2.a[1].name));
    memcpy(nvs_blob, &v2, sizeof(v2)); nvs_len = sizeof(v2);
    memset(s_stat, 0, sizeof(s_stat));
    speicher_laden();
    PRUEFE(strcmp(s_speicher.a[1].name, "Gartenhaus") == 0 && !s_speicher.a[1].gekoppelt &&
           s_speicher.a[1].adr_typ == 0 && memcmp(s_speicher.a[1].schluessel, KEY, 16) == 0,
           "V2-Anmeldung mit Namen uebernommen");
    PRUEFE(ble_empfang_anmelden("aabbcc00a1b0", "Gartenhaus", "aabbcc00a1b2", KEY_HEX) == BLE_ANM_UNVERAENDERT,
           "uebernommene Anmeldung ist unveraendert");

    // --- Kopplung eines reinen Bluetooth-Fuehlers (statische Zufallsadresse) ---
    const uint8_t NRF[6] = {0xf2,0xb6,0x4d,0x6e,0xc1,0x70};
    const ble_addr_t nrf = { .type = 1, .val = {0x70,0xc1,0x6e,0x4d,0xb6,0xf2} };
    const uint8_t KEY2[16] = {9,9,9,9,9,9,9,9,9,9,9,9,9,9,9,9};
    atomic_store(&s_neu_starten, false);
    const int nrf_platz = ble_platz_koppeln(&nrf, KEY2);
    ble_platz_t bp;
    PRUEFE(nrf_platz == 0 && ble_platz(nrf_platz, &bp) && bp.gekoppelt &&
           strcmp(bp.id, "f2b64d6ec170") == 0 && strcmp(bp.name, "Raumfühler c170") == 0,
           "gekoppelt mit Kennung und Werksnamen");
    PRUEFE(atomic_load(&s_neu_starten), "Kopplung setzt den Scan neu auf");
    const ble_addr_t zurueck = adresse(&s_speicher.a[nrf_platz]);
    PRUEFE(memcmp(&zurueck, &nrf, sizeof(nrf)) == 0, "Adresse mit Typ fuer Filterliste und Verbindung");
    speicher_laden();
    PRUEFE(s_speicher.a[nrf_platz].gekoppelt && s_speicher.a[nrf_platz].adr_typ == 1, "Kopplung uebersteht den Neustart");
    const int davor = meldungen;
    PRUEFE(senden_von(&nrf, NRF, KEY2, 3, 18.4f, 55.0f) == nrf_platz, "neues Paket: fuer den Rueckkanal erreichbar");
    weiterreichen();
    PRUEFE(meldungen == davor + 1 && strcmp(zuletzt_id, "f2b64d6ec170") == 0, "gekoppelter Fuehler regelt");
    PRUEFE(senden_von(&nrf, NRF, KEY2, 3, 18.4f, 55.0f) == -1, "Wiederholung loest keine Verbindung aus");
    // Neustart des Fuehlers: Sein Zaehler springt um BTHOME_SPRUNG_AB. Das P4
    // schickt dann gleich seinen Zustand, eine normale Folge loest das nicht aus.
    PRUEFE(senden_von(&nrf, NRF, KEY2, 4, 18.4f, 55.0f) == nrf_platz && !letzter_sprung, "naechstes Paket ist kein Neustart");
    PRUEFE(senden_von(&nrf, NRF, KEY2, 4 + 1 + BTHOME_SPRUNG_AB, 18.4f, 55.0f) == nrf_platz && letzter_sprung,
           "Zaehlersprung nach Neustart erkannt");
    PRUEFE(senden_von(&nrf, NRF, KEY2, 4 + 2 + BTHOME_SPRUNG_AB, 18.4f, 55.0f) == nrf_platz && !letzter_sprung,
           "danach wieder normale Folge");
    uint8_t unecht[16]; memcpy(unecht, KEY2, 16); unecht[0] ^= 1;
    PRUEFE(senden_von(&nrf, NRF, unecht, 200, 18.4f, 55.0f) == -1, "ungueltiges Paket loest keine Verbindung aus");
    const ble_addr_t c3 = { .type = 0, .val = {0xb2,0xa1,0x00,0xcc,0xbb,0xaa} };
    PRUEFE(senden_von(&c3, MAC, KEY, 50, 20.0f, 50.0f) == -1, "C3 hat keinen Rueckkanal");

    // Eine WLAN-Meldung darf weder Kennung noch Adresse des Gekoppelten uebernehmen
    PRUEFE(ble_empfang_anmelden("f2b64d6ec170", "x", "f2b64d6ec170", KEY_HEX) == BLE_ANM_UNGUELTIG &&
           ble_empfang_anmelden("fremd", "x", "f2b64d6ec170", KEY_HEX) == BLE_ANM_UNGUELTIG &&
           memcmp(s_speicher.a[nrf_platz].schluessel, KEY2, 16) == 0,
           "WLAN-Meldung ueberschreibt keinen gekoppelten Fuehler");
    const uint8_t KEY3[16] = {7,7,7,7,7,7,7,7,7,7,7,7,7,7,7,7};
    PRUEFE(ble_platz_koppeln(&nrf, KEY3) == nrf_platz && memcmp(s_speicher.a[nrf_platz].schluessel, KEY3, 16) == 0,
           "neue Kopplung ersetzt die alte auf demselben Platz");

    // Entfernen: sofort aus Regelung und Auswahl, die Abmeldung ist gespeichert
    raumtemp_regelfuehler_setzen("f2b64d6ec170");
    const int schreib_ab = nvs_schreibvorgaenge, geloescht = bindungen_geloescht;
    ble_platz_t pl;
    PRUEFE(ble_platz_abmelden("f2b64d6ec170") && nvs_schreibvorgaenge == schreib_ab + 1, "Abmeldung gespeichert");
    PRUEFE(ble_platz(nrf_platz, &pl) && pl.gekoppelt && pl.abmelden && bindungen_geloescht == geloescht,
           "bleibt gekoppelt, bis der Fuehler Bescheid weiss");
    PRUEFE(!regel_stub[0] && strcmp(vergessen_id, "f2b64d6ec170") == 0, "regelt sofort nicht mehr und steht nicht mehr zur Wahl");
    speicher_laden();
    PRUEFE(ble_platz(nrf_platz, &pl) && pl.abmelden, "Abmeldung uebersteht den Neustart");
    weiterreichen();                     // Ausstehendes vom C3 oben zuerst
    const int m = meldungen;
    PRUEFE(senden_von(&nrf, NRF, KEY3, 300, 18.0f, 50.0f) == nrf_platz, "Paket loest weiter die Abmeldung aus");
    weiterreichen();
    PRUEFE(meldungen == m, "Werte gehen nicht mehr in die Regelung");
    PRUEFE(!ble_platz_abmelden("aabbcc00a1b0"), "ungekoppelter Fuehler wird nicht vorgemerkt");
    PRUEFE(ble_platz_koppeln(&nrf, KEY3) == nrf_platz && ble_platz(nrf_platz, &pl) && pl.gekoppelt && !pl.abmelden,
           "neue Kopplung hebt die Abmeldung auf");

    // Alle Plaetze belegt
    for (int i = 2; i < BLE_FUEHLER_MAX; i++) {
        ble_addr_t v = nrf; v.val[0] = (uint8_t)i;
        PRUEFE(ble_platz_frei() && ble_platz_koppeln(&v, KEY2) == i, "naechster freier Platz");
    }
    ble_addr_t zuviel = nrf; zuviel.val[0] = 0xEE;
    PRUEFE(!ble_platz_frei() && ble_platz_koppeln(&zuviel, KEY2) == -1, "voll: keine Kopplung");

    // Kaputter Speicher wird nicht uebernommen
    nvs_blob[0] = 7; speicher_laden();
    PRUEFE(!s_speicher.a[2].id[0], "unbekannte Speicherversion wird verworfen");

    if (fehler) { printf("BLE-Regelung: %d Fehler\n", fehler); return 1; }
    puts("OK: BLE-Regelung: Anmeldung mit Namen, Weitergabe an raumtemp ausserhalb von NimBLE, "
         "Kopien/alte Zaehler/falscher Schluessel/fremde Adresse regeln nicht, Frische 150 s, "
         "Namens- und Schluesselwechsel, Uebernahme der V1- und V2-Anmeldungen, Kopplung mit Schutz vor WLAN-Meldungen, "
         "/api/raumtemp-Felder");
    return 0;
}
'''

with tempfile.TemporaryDirectory() as tmp:
    p = Path(tmp)
    (p / 'test.c').write_text(code, encoding='utf-8')
    (p / 'cJSON.h').write_text('#pragma once\ntypedef struct cJSON cJSON;\n')   # nur der Typ
    # Von NimBLE braucht der Ausschnitt nur die Adresse.
    (p / 'host').mkdir()
    (p / 'host/ble_hs.h').write_text('#pragma once\n#include <stdint.h>\n'
        'typedef struct { uint8_t type; uint8_t val[6]; } ble_addr_t;\nstruct ble_gap_disc_desc;\n')
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                    '-Wno-unused-variable', '-Wno-unused-const-variable', '-fsanitize=address,undefined', '-g',
                    '-I' + str(p), '-I' + str(repo / 'tests/stubs'), '-I' + str(repo / 'firmware/main'),
                    '-I' + str(repo / 'firmware/components/bthome/include'),
                    '-I' + str(repo / 'firmware/components/fuehlerfunk/include'),
                    str(p / 'test.c'), str(repo / 'firmware/components/bthome/bthome.c'),
                    str(repo / 'firmware/components/fuehlerfunk/fuehlerfunk.c'),
                    '-lmbedcrypto', '-lm', '-o', str(p / 'test')], check=True)
    subprocess.run([str(p / 'test')], check=True)
