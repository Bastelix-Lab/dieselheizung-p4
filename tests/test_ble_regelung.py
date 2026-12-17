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
static uint8_t nvs_blob[512];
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
static raumtemp_fuehler_t liste[RAUMTEMP_FUEHLER_MAX]; static size_t liste_n;
size_t raumtemp_fuehler_liste(raumtemp_fuehler_t *l, size_t max) {
    size_t n = liste_n < max ? liste_n : max; memcpy(l, liste, n * sizeof(*l)); return n;
}

// --- NimBLE: nur die Adresse ---
typedef struct { uint8_t type; uint8_t val[6]; } ble_addr_t;

''' + ausschnitt + r'''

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
    paket(&a, -60, adv, (uint8_t)n);
}

static int fehler;
#define PRUEFE(b, t) do { if (!(b)) { printf("  FAIL %s (Zeile %d)\n", t, __LINE__); fehler++; } } while (0)

int main(void) {
    speicher_laden();
    PRUEFE(!ble_empfang_frisch("aabbcc00a1b0"), "ohne Anmeldung nichts frisch");

    // Anmeldung per WLAN
    PRUEFE(ble_empfang_anmelden("aabbcc00a1b0", "Raumfühler a1b0", "aabbcc00a1b2", KEY_HEX) == BLE_ANM_NEU,
           "Anmeldung neu");
    PRUEFE(atomic_load(&s_neu_starten), "neue Anmeldung setzt den Scan neu auf");
    PRUEFE(nvs_len == sizeof(speicher_t) && nvs_blob[0] == SPEICHER_VERSION, "gespeichert als Version 2");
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

    // Kaputter Speicher wird nicht uebernommen
    nvs_blob[0] = 7; speicher_laden();
    PRUEFE(!s_speicher.a[2].id[0], "unbekannte Speicherversion wird verworfen");

    if (fehler) { printf("BLE-Regelung: %d Fehler\n", fehler); return 1; }
    puts("OK: BLE-Regelung: Anmeldung mit Namen, Weitergabe an raumtemp ausserhalb von NimBLE, "
         "Kopien/alte Zaehler/falscher Schluessel/fremde Adresse regeln nicht, Frische 150 s, "
         "Namens- und Schluesselwechsel, Uebernahme der V1-Anmeldungen, /api/raumtemp-Felder");
    return 0;
}
'''

with tempfile.TemporaryDirectory() as tmp:
    p = Path(tmp)
    (p / 'test.c').write_text(code, encoding='utf-8')
    (p / 'cJSON.h').write_text('#pragma once\ntypedef struct cJSON cJSON;\n')   # nur der Typ
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                    '-Wno-unused-variable', '-Wno-unused-const-variable', '-fsanitize=address,undefined', '-g',
                    '-I' + str(p), '-I' + str(repo / 'tests/stubs'), '-I' + str(repo / 'firmware/main'),
                    '-I' + str(repo / 'firmware/components/bthome/include'),
                    str(p / 'test.c'), str(repo / 'firmware/components/bthome/bthome.c'),
                    '-lmbedcrypto', '-lm', '-o', str(p / 'test')], check=True)
    subprocess.run([str(p / 'test')], check=True)
