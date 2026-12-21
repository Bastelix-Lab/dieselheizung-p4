// Funkvereinbarung zwischen P4 und nRF-Raumfuehler: Zustand packen und lesen,
// Erkennen eines koppelbereiten Fuehlers.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "fuehlerfunk.h"

static void rundlauf(void) {
    ff_status_t s = { .zustand_gueltig = true, .an = true, .regelt = true, .soll_cC = 2100, .fehler = 7 };
    strcpy(s.name, "Gartenhaus");
    strcpy(s.lauftext, "Läuft");
    uint8_t b[FF_STATUS_BYTES_MAX];
    const size_t n = ff_status_schreiben(&s, b, sizeof(b));
    ff_status_t r;
    assert(n && ff_status_lesen(b, n, &r));
    assert(r.zustand_gueltig && r.an && r.regelt && !r.fest_hz && !r.entkoppeln);
    assert(r.soll_cC == 2100 && r.fehler == 7 && !strcmp(r.name, "Gartenhaus") && !strcmp(r.lauftext, "Läuft"));

    s.soll_cC = -550; s.entkoppeln = true;                      // negativ und alle Flags
    assert(ff_status_lesen(b, ff_status_schreiben(&s, b, sizeof(b)), &r) && r.soll_cC == -550 && r.entkoppeln);

    // Jede Kuerzung, jede Verlaengerung und jede falsche Laenge faellt auf.
    const size_t voll = ff_status_schreiben(&s, b, sizeof(b));
    const ff_status_t vorher = r;
    for (size_t k = 0; k < voll; k++) assert(!ff_status_lesen(b, k, &r));
    uint8_t lang[FF_STATUS_BYTES_MAX + 1] = { 0 };
    memcpy(lang, b, voll);
    assert(!ff_status_lesen(lang, voll + 1, &r));
    lang[0]++; assert(!ff_status_lesen(lang, voll, &r)); lang[0]--;      // andere Version
    lang[1] |= 0x80; assert(!ff_status_lesen(lang, voll, &r)); lang[1] &= 0x7F;
    lang[5] = 200; assert(!ff_status_lesen(lang, voll, &r)); lang[5] = b[5];
    lang[6] = '\n'; assert(!ff_status_lesen(lang, voll, &r));            // Steuerzeichen im Namen
    assert(memcmp(&vorher, &r, sizeof(r)) == 0);                          // Ziel bleibt bei Fehlern unberuehrt
    assert(!ff_status_schreiben(&s, b, voll - 1));
}

static void umlaut_grenze(void) {
    // 23 Byte passen; ein Umlaut auf der Grenze darf nicht zerschnitten werden.
    ff_status_t s = { 0 }, r;
    memset(s.name, 'a', FF_TEXT_MAX);
    s.name[22] = (char)0xC3; s.name[23] = (char)0xBC;           // "ü" genau ueber der Grenze, ohne Ende
    uint8_t b[FF_STATUS_BYTES_MAX];
    assert(ff_status_lesen(b, ff_status_schreiben(&s, b, sizeof(b)), &r));
    assert(strlen(r.name) == 22);
}

static void koppelbereit(void) {
    uint8_t adv[31] = { 2, 0x01, 0x06, 17, 0x07, FF_UUID(FF_UUID_DIENST) };
    const size_t n = 3 + 18;
    assert(ff_adv_will_koppeln(adv, n));
    for (size_t k = 0; k < n; k++) assert(!ff_adv_will_koppeln(adv, k));  // abgeschnitten
    adv[10] ^= 1; assert(!ff_adv_will_koppeln(adv, n)); adv[10] ^= 1;
    adv[4] = 0x16; assert(!ff_adv_will_koppeln(adv, n));                  // UUID in einem anderen Feld
    const uint8_t null[4] = { 0 };
    assert(!ff_adv_will_koppeln(null, 4) && !ff_adv_will_koppeln(NULL, 0));
}

int main(void) {
    rundlauf();
    umlaut_grenze();
    koppelbereit();
    char n[FF_TEXT_MAX];
    ff_werksname("f2b64d6ec170", n, sizeof(n)); assert(!strcmp(n, "Raumfühler c170"));
    ff_werksname("ab", n, sizeof(n)); assert(!strcmp(n, "Raumfühler ab"));
    puts("OK: Fuehlerfunk: Zustand hin und zurueck, jede Verstuemmelung faellt auf, Koppelbereitschaft, Werksname");
}
