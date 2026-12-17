// BTHome v2, verschluesselt — siehe bthome.h.
#include "bthome.h"

#include <string.h>
#include "mbedtls/ccm.h"

#define AD_FLAGS          0x01
#define AD_SERVICE_DATA   0x16
#define UUID_LO           (BTHOME_UUID16 & 0xFF)
#define UUID_HI           (BTHOME_UUID16 >> 8)
#define MIC_LEN           4
#define ZAEHLER_LEN       4
#define NONCE_LEN         13

// Objekt-IDs nach bthome.io. Nur die hier bekannten werden gelesen; ein
// unbekanntes beendet die Auswertung, weil seine Laenge nicht feststeht.
#define OBJ_PAKET_ID      0x00   // uint8, wird ueberlesen
#define OBJ_AKKU_PROZENT  0x01   // uint8, wird ueberlesen
#define OBJ_TEMPERATUR    0x02   // sint16, 0,01 °C
#define OBJ_FEUCHTE       0x03   // uint16, 0,01 %
#define OBJ_SPANNUNG      0x0C   // uint16, 0,001 V

static void nonce_bauen(uint8_t nonce[NONCE_LEN], const uint8_t mac[BTHOME_MAC_LEN],
                        uint8_t info, const uint8_t zaehler[ZAEHLER_LEN]) {
    memcpy(nonce, mac, BTHOME_MAC_LEN);
    nonce[6] = UUID_LO;
    nonce[7] = UUID_HI;
    nonce[8] = info;
    memcpy(nonce + 9, zaehler, ZAEHLER_LEN);
}

static void u16_le(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static uint16_t le_u16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

size_t bthome_adv_bauen(uint8_t *out, size_t max,
                        const uint8_t mac[BTHOME_MAC_LEN],
                        const uint8_t schluessel[BTHOME_SCHLUESSEL_LEN],
                        uint32_t zaehler, const bthome_werte_t *werte) {
    if (!out || !mac || !schluessel || !werte) return 0;

    // Klartext: Objekte aufsteigend nach ID, wie BTHome es verlangt.
    uint8_t klar[9];
    size_t n = 0;
    if (werte->temp_ok)     { klar[n++] = OBJ_TEMPERATUR; u16_le(klar + n, (uint16_t)werte->temp_cC); n += 2; }
    if (werte->feuchte_ok)  { klar[n++] = OBJ_FEUCHTE;    u16_le(klar + n, werte->feuchte_cP);       n += 2; }
    if (werte->spannung_ok) { klar[n++] = OBJ_SPANNUNG;   u16_le(klar + n, werte->spannung_mV);      n += 2; }
    if (n == 0) return 0;     // ein leeres Paket meldet nichts

    // Flags (3) + Service Data: Laenge, Typ, UUID (2), Info, Daten, Zaehler, MIC
    const size_t sd_len = 1 + 2 + 1 + n + ZAEHLER_LEN + MIC_LEN;
    const size_t gesamt = 3 + 1 + sd_len;
    if (gesamt > max || gesamt > BTHOME_ADV_MAX) return 0;

    uint8_t z[ZAEHLER_LEN] = { (uint8_t)zaehler, (uint8_t)(zaehler >> 8),
                               (uint8_t)(zaehler >> 16), (uint8_t)(zaehler >> 24) };
    uint8_t nonce[NONCE_LEN];
    nonce_bauen(nonce, mac, BTHOME_INFO_VERSCHLUESSELT, z);

    uint8_t *p = out;
    *p++ = 2; *p++ = AD_FLAGS; *p++ = 0x06;   // LE General Discoverable, kein BR/EDR
    *p++ = (uint8_t)sd_len;
    *p++ = AD_SERVICE_DATA;
    *p++ = UUID_LO;
    *p++ = UUID_HI;
    *p++ = BTHOME_INFO_VERSCHLUESSELT;
    uint8_t *geheim = p;
    p += n;
    memcpy(p, z, ZAEHLER_LEN);
    p += ZAEHLER_LEN;
    uint8_t *mic = p;

    mbedtls_ccm_context ctx;
    mbedtls_ccm_init(&ctx);
    int err = mbedtls_ccm_setkey(&ctx, MBEDTLS_CIPHER_ID_AES, schluessel, 128);
    if (err == 0)
        err = mbedtls_ccm_encrypt_and_tag(&ctx, n, nonce, NONCE_LEN, NULL, 0,
                                          klar, geheim, mic, MIC_LEN);
    mbedtls_ccm_free(&ctx);
    memset(klar, 0, sizeof(klar));
    return err == 0 ? gesamt : 0;
}

// Sucht im Advertising das Service-Data-Feld mit der BTHome-UUID.
static bthome_ergebnis_t feld_suchen(const uint8_t *adv, size_t len,
                                     const uint8_t **daten, size_t *daten_len) {
    size_t i = 0;
    bool gefunden = false;
    while (i < len) {
        const size_t l = adv[i];
        if (l == 0) break;                         // Rest ist Fuellung
        if (i + 1 + l > len) return BTHOME_FORMAT;
        if (adv[i + 1] == AD_SERVICE_DATA && l >= 3 &&
            adv[i + 2] == UUID_LO && adv[i + 3] == UUID_HI) {
            if (gefunden) return BTHOME_FORMAT;    // zweimal BTHome: mehrdeutig
            *daten = adv + i + 4;
            *daten_len = l - 3;
            gefunden = true;
        }
        i += 1 + l;
    }
    return gefunden ? BTHOME_OK : BTHOME_KEIN_BTHOME;
}

static bthome_ergebnis_t objekte_lesen(const uint8_t *p, size_t n, bthome_werte_t *w) {
    memset(w, 0, sizeof(*w));
    size_t i = 0;
    while (i < n) {
        const uint8_t id = p[i++];
        switch (id) {
        case OBJ_PAKET_ID:
        case OBJ_AKKU_PROZENT:
            if (i + 1 > n) return BTHOME_OBJEKT;
            i += 1;
            break;
        case OBJ_TEMPERATUR:
            if (i + 2 > n) return BTHOME_OBJEKT;
            w->temp_ok = true;
            w->temp_cC = (int16_t)le_u16(p + i);
            i += 2;
            break;
        case OBJ_FEUCHTE:
            if (i + 2 > n) return BTHOME_OBJEKT;
            w->feuchte_ok = true;
            w->feuchte_cP = le_u16(p + i);
            i += 2;
            break;
        case OBJ_SPANNUNG:
            if (i + 2 > n) return BTHOME_OBJEKT;
            w->spannung_ok = true;
            w->spannung_mV = le_u16(p + i);
            i += 2;
            break;
        default:
            return BTHOME_OBJEKT;
        }
    }
    return BTHOME_OK;
}

bthome_ergebnis_t bthome_adv_lesen(const uint8_t *adv, size_t len,
                                   const uint8_t mac[BTHOME_MAC_LEN],
                                   const uint8_t schluessel[BTHOME_SCHLUESSEL_LEN],
                                   uint32_t *zaehler, bthome_werte_t *werte) {
    if (!adv || !mac || !schluessel || !zaehler || !werte) return BTHOME_FORMAT;
    if (len > BTHOME_ADV_MAX) return BTHOME_FORMAT;

    const uint8_t *d = NULL;
    size_t dl = 0;
    bthome_ergebnis_t e = feld_suchen(adv, len, &d, &dl);
    if (e != BTHOME_OK) return e;

    if (dl < 1) return BTHOME_FORMAT;
    const uint8_t info = d[0];
    if ((info & 0xE0) != 0x40) return BTHOME_FORMAT;       // nur Version 2
    if (!(info & 0x01)) return BTHOME_UNVERSCHLUESSELT;
    if (dl < 1 + 1 + ZAEHLER_LEN + MIC_LEN) return BTHOME_FORMAT;

    const size_t n = dl - 1 - ZAEHLER_LEN - MIC_LEN;
    const uint8_t *geheim = d + 1;
    const uint8_t *z = geheim + n;
    const uint8_t *mic = z + ZAEHLER_LEN;

    uint8_t nonce[NONCE_LEN];
    nonce_bauen(nonce, mac, info, z);

    uint8_t klar[BTHOME_ADV_MAX];
    mbedtls_ccm_context ctx;
    mbedtls_ccm_init(&ctx);
    int err = mbedtls_ccm_setkey(&ctx, MBEDTLS_CIPHER_ID_AES, schluessel, 128);
    if (err == 0)
        err = mbedtls_ccm_auth_decrypt(&ctx, n, nonce, NONCE_LEN, NULL, 0,
                                       geheim, klar, mic, MIC_LEN);
    mbedtls_ccm_free(&ctx);
    if (err != 0) { memset(klar, 0, sizeof(klar)); return BTHOME_MIC; }

    bthome_werte_t w;
    e = objekte_lesen(klar, n, &w);
    memset(klar, 0, sizeof(klar));
    if (e != BTHOME_OK) return e;

    *zaehler = (uint32_t)z[0] | ((uint32_t)z[1] << 8) | ((uint32_t)z[2] << 16) | ((uint32_t)z[3] << 24);
    *werte = w;
    return BTHOME_OK;
}

const char *bthome_ergebnis_text(bthome_ergebnis_t e) {
    switch (e) {
    case BTHOME_OK:               return "ok";
    case BTHOME_KEIN_BTHOME:      return "kein BTHome";
    case BTHOME_FORMAT:           return "Format";
    case BTHOME_UNVERSCHLUESSELT: return "unverschluesselt";
    case BTHOME_MIC:              return "Schluessel/MIC";
    case BTHOME_OBJEKT:           return "Objekt";
    }
    return "?";
}

bthome_folge_ergebnis_t bthome_folge_pruefen(bthome_folge_t *f, uint32_t zaehler) {
    if (!f->hat) {
        f->hat = true;
        f->letzter = zaehler;
        f->meldungen++;
        return BTHOME_FOLGE_NEU;
    }
    if (zaehler == f->letzter) { f->kopien++; return BTHOME_FOLGE_KOPIE; }
    if (zaehler < f->letzter)  { f->veraltet++; return BTHOME_FOLGE_VERALTET; }
    const uint32_t luecke = zaehler - f->letzter - 1;
    if (luecke >= BTHOME_SPRUNG_AB) f->spruenge++;
    else                            f->verpasst += luecke;
    f->letzter = zaehler;
    f->meldungen++;
    return BTHOME_FOLGE_NEU;
}

static int hexwert(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool bthome_hex_lesen(const char *text, uint8_t *out, size_t n) {
    if (!text || !out || strlen(text) != 2 * n) return false;
    for (size_t i = 0; i < n; i++) {
        const int hi = hexwert(text[2 * i]), lo = hexwert(text[2 * i + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = (uint8_t)(hi << 4 | lo);
    }
    return true;
}

bool bthome_hex_schreiben(const uint8_t *daten, size_t n, char *out, size_t max) {
    static const char ziffern[] = "0123456789abcdef";
    if (!daten || !out || max < 2 * n + 1) return false;
    for (size_t i = 0; i < n; i++) {
        out[2 * i]     = ziffern[daten[i] >> 4];
        out[2 * i + 1] = ziffern[daten[i] & 15];
    }
    out[2 * n] = '\0';
    return true;
}
