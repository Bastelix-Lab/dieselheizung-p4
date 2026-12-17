// Hosttest fuer firmware/components/bthome: Kodieren, Entschluesseln,
// Ablehnung manipulierter Pakete und Zaehlerfolge.
//
// Die Sollpakete stammen NICHT aus diesem Code, sondern aus einer
// unabhaengigen AES-CCM-Implementierung (Python "cryptography", AESCCM mit
// 4-Byte-Tag; Nonce = MAC + D2 FC + 41 + Zaehler). Vektor 1 benutzt die
// Beispielwerte von bthome.io (Schluessel, MAC, 25,06 °C / 50,55 %).
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "bthome.h"

static void hex(const char *s, uint8_t *out, size_t n) { assert(bthome_hex_lesen(s, out, n)); }

static const char *V1_MAC = "5448e68f80a5";
static const char *V1_KEY = "231d39c1d7cc1ab1aee224cd096db932";
static const char *V1_ADV = "0201061216d2fc41a47266c95f730011223378237214";
static const char *V2_MAC = "aabbcc00a1b2";
static const char *V2_KEY = "00112233445566778899aabbccddeeff";
static const char *V2_ADV = "0201061516d2fc41289131e4faf80b49dfe80300001546fe77";

static void vektoren(void) {
    uint8_t mac[6], key[16], soll[31], ist[31];
    // Vektor 1: Temperatur + Feuchte, Zaehler 0x33221100
    hex(V1_MAC, mac, 6); hex(V1_KEY, key, 16); hex(V1_ADV, soll, 22);
    bthome_werte_t w = { .temp_ok = true, .temp_cC = 2506, .feuchte_ok = true, .feuchte_cP = 5055 };
    assert(bthome_adv_bauen(ist, sizeof(ist), mac, key, 0x33221100u, &w) == 22);
    assert(memcmp(ist, soll, 22) == 0);
    uint32_t z = 0; bthome_werte_t r;
    assert(bthome_adv_lesen(soll, 22, mac, key, &z, &r) == BTHOME_OK);
    assert(z == 0x33221100u && r.temp_ok && r.temp_cC == 2506 && r.feuchte_ok && r.feuchte_cP == 5055 && !r.spannung_ok);

    // Vektor 2: negative Temperatur, Feuchte, Spannung, Zaehler 1000
    hex(V2_MAC, mac, 6); hex(V2_KEY, key, 16); hex(V2_ADV, soll, 25);
    bthome_werte_t w2 = { .temp_ok = true, .temp_cC = -1234, .feuchte_ok = true, .feuchte_cP = 6120,
                          .spannung_ok = true, .spannung_mV = 3312 };
    assert(bthome_adv_bauen(ist, sizeof(ist), mac, key, 1000, &w2) == 25);
    assert(memcmp(ist, soll, 25) == 0);
    assert(bthome_adv_lesen(soll, 25, mac, key, &z, &r) == BTHOME_OK);
    assert(z == 1000 && r.temp_cC == -1234 && r.feuchte_cP == 6120 && r.spannung_ok && r.spannung_mV == 3312);
    puts("OK: BTHome-v2-Vektoren aus unabhaengiger AES-CCM (bthome.io-Beispiel, negative Temperatur, Spannung)");
}

static void ablehnung(void) {
    uint8_t mac[6], key[16], adv[31], kopie[31];
    hex(V2_MAC, mac, 6); hex(V2_KEY, key, 16); hex(V2_ADV, adv, 25);
    uint32_t z = 77; bthome_werte_t r = { .temp_ok = true, .temp_cC = 42 };

    // Jedes einzelne Bit im Service-Data-Teil (ab Info-Byte) verfaelscht -> nie OK
    for (size_t byte = 8; byte < 25; byte++)
        for (int bit = 0; bit < 8; bit++) {
            memcpy(kopie, adv, 25);
            kopie[byte] ^= (uint8_t)(1u << bit);
            assert(bthome_adv_lesen(kopie, 25, mac, key, &z, &r) != BTHOME_OK);
        }
    assert(z == 77 && r.temp_cC == 42);                 // Ausgaben unberuehrt

    // Falscher Schluessel, falsche Adresse (anderer Sender mit fremdem Paket)
    uint8_t falsch[16]; memcpy(falsch, key, 16); falsch[15] ^= 1;
    assert(bthome_adv_lesen(adv, 25, mac, falsch, &z, &r) == BTHOME_MIC);
    uint8_t andere[6]; memcpy(andere, mac, 6); andere[0] ^= 0x80;
    assert(bthome_adv_lesen(adv, 25, andere, key, &z, &r) == BTHOME_MIC);

    // Abgeschnitten, AD-Laenge ueber das Ende, kein BTHome, leer
    for (size_t l = 0; l < 25; l++) assert(bthome_adv_lesen(adv, l, mac, key, &z, &r) != BTHOME_OK);
    memcpy(kopie, adv, 25); kopie[3] = 30;
    assert(bthome_adv_lesen(kopie, 25, mac, key, &z, &r) == BTHOME_FORMAT);
    const uint8_t fremd[] = { 2, 1, 6, 5, 0x16, 0x0F, 0x18, 0x01, 0x02 };
    assert(bthome_adv_lesen(fremd, sizeof(fremd), mac, key, &z, &r) == BTHOME_KEIN_BTHOME);
    assert(bthome_adv_lesen(adv, 0, mac, key, &z, &r) == BTHOME_KEIN_BTHOME);
    assert(bthome_adv_lesen(adv, 32, mac, key, &z, &r) == BTHOME_FORMAT);

    // Unverschluesselt (Info 0x40) wird nie angenommen, Version 1 auch nicht
    const uint8_t offen[] = { 2, 1, 6, 7, 0x16, 0xD2, 0xFC, 0x40, 0x02, 0xCA, 0x09 };
    assert(bthome_adv_lesen(offen, sizeof(offen), mac, key, &z, &r) == BTHOME_UNVERSCHLUESSELT);
    memcpy(kopie, adv, 25); kopie[7] = 0x21;
    assert(bthome_adv_lesen(kopie, 25, mac, key, &z, &r) == BTHOME_FORMAT);

    // Doppeltes BTHome-Feld ist mehrdeutig
    uint8_t doppelt[31] = { 4, 0x16, 0xD2, 0xFC, 0x41 };
    memcpy(doppelt + 5, adv + 3, 22);
    assert(bthome_adv_lesen(doppelt, 27, mac, key, &z, &r) == BTHOME_FORMAT);

    // Fuellbytes nach dem letzten AD-Feld sind erlaubt
    memset(kopie, 0, sizeof(kopie)); memcpy(kopie, adv, 25);
    assert(bthome_adv_lesen(kopie, 31, mac, key, &z, &r) == BTHOME_OK && z == 1000);
    puts("OK: BTHome lehnt jedes verfaelschte Bit, fremde Schluessel/Adressen, Kuerzungen, Klartext und Mehrdeutigkeit ab");
}

static void eigene_runden(void) {
    uint8_t mac[6] = { 1, 2, 3, 4, 5, 6 }, key[16] = { 9 }, adv[31];
    const int16_t temps[] = { -4000, -1, 0, 1, 2506, 6000, INT16_MIN, INT16_MAX };
    for (size_t i = 0; i < sizeof(temps) / sizeof(temps[0]); i++)
        for (uint32_t zz = 0; zz < 3; zz++) {
            bthome_werte_t w = { .temp_ok = true, .temp_cC = temps[i], .feuchte_ok = (i & 1),
                                 .feuchte_cP = (uint16_t)(i * 1234) };
            const size_t l = bthome_adv_bauen(adv, sizeof(adv), mac, key, zz * 0x01010101u, &w);
            assert(l == (w.feuchte_ok ? 22u : 19u));
            uint32_t z; bthome_werte_t r;
            assert(bthome_adv_lesen(adv, l, mac, key, &z, &r) == BTHOME_OK);
            assert(z == zz * 0x01010101u && r.temp_cC == temps[i] && r.feuchte_ok == w.feuchte_ok);
            if (w.feuchte_ok) assert(r.feuchte_cP == w.feuchte_cP);
        }
    bthome_werte_t leer = { 0 };
    assert(bthome_adv_bauen(adv, sizeof(adv), mac, key, 1, &leer) == 0);
    bthome_werte_t w = { .temp_ok = true };
    assert(bthome_adv_bauen(adv, 18, mac, key, 1, &w) == 0);
    assert(bthome_adv_bauen(adv, 19, mac, key, 1, &w) == 19);
    puts("OK: BTHome-Rundlauf ueber Grenzwerte, ohne Messwert kein Paket, Puffergrenze exakt");
}

static void folge(void) {
    bthome_folge_t f = { 0 };
    assert(bthome_folge_pruefen(&f, 500) == BTHOME_FOLGE_NEU);
    assert(bthome_folge_pruefen(&f, 500) == BTHOME_FOLGE_KOPIE);
    assert(bthome_folge_pruefen(&f, 501) == BTHOME_FOLGE_NEU);
    assert(bthome_folge_pruefen(&f, 504) == BTHOME_FOLGE_NEU);          // 2 verpasst
    assert(bthome_folge_pruefen(&f, 503) == BTHOME_FOLGE_VERALTET);     // Wiederholung
    assert(bthome_folge_pruefen(&f, 504 + BTHOME_SPRUNG_AB + 1) == BTHOME_FOLGE_NEU);  // Kaltstart
    assert(bthome_folge_pruefen(&f, 504 + BTHOME_SPRUNG_AB) == BTHOME_FOLGE_VERALTET);
    assert(f.meldungen == 4 && f.kopien == 1 && f.verpasst == 2 && f.spruenge == 1 && f.veraltet == 2);
    assert(f.letzter == 504 + BTHOME_SPRUNG_AB + 1);
    bthome_folge_t g = { 0 };
    assert(bthome_folge_pruefen(&g, 0) == BTHOME_FOLGE_NEU);
    assert(bthome_folge_pruefen(&g, BTHOME_SPRUNG_AB) == BTHOME_FOLGE_NEU);   // Luecke 99: verpasst
    assert(g.verpasst == BTHOME_SPRUNG_AB - 1 && g.spruenge == 0);
    puts("OK: Zaehlerfolge: Kopien, Luecken, Kaltstartsprung, veraltete Pakete verworfen");
}

static void hexhilfen(void) {
    uint8_t b[6];
    assert(bthome_hex_lesen("AABBCC00a1b0", b, 6) && b[0] == 0xaa && b[5] == 0xb0);
    assert(!bthome_hex_lesen("aabbcc00a1b", b, 6));
    assert(!bthome_hex_lesen("aabbcc00a1b00", b, 6));
    assert(!bthome_hex_lesen("aabbcc00a1zz", b, 6));
    assert(!bthome_hex_lesen("aa:bb:cc:01", b, 6));
    assert(!bthome_hex_lesen(NULL, b, 6));
    char s[13];
    assert(bthome_hex_schreiben(b, 6, s, sizeof(s)) && strcmp(s, "aabbcc00a1b0") == 0);
    assert(!bthome_hex_schreiben(b, 6, s, 12));
    puts("OK: Hex-Lesen/Schreiben exakt, ohne Trenner und mit Puffergrenze");
}

int main(void) {
    vektoren();
    ablehnung();
    eigene_runden();
    folge();
    hexhilfen();
    return 0;
}
