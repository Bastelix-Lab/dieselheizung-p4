// Gemeinsame Funkvereinbarung — siehe fuehlerfunk.h.
#include "fuehlerfunk.h"

#include <stdio.h>
#include <string.h>

#define KOPF 5                          // Version, Flags, Soll (2), Fehler

enum { F_ENTKOPPELN = 1, F_GUELTIG = 2, F_AN = 4, F_FEST_HZ = 8, F_REGELT = 16, F_ALLE = 31 };

// Laenge bis max Byte, ohne ein UTF-8-Zeichen zu zerschneiden.
static size_t textlaenge(const char *t, size_t max) {
    size_t n = 0;
    while (n < max && t[n]) n++;
    if (n == max && t[n])
        while (n > 0 && ((uint8_t)t[n] & 0xC0) == 0x80) n--;
    return n;
}

size_t ff_status_schreiben(const ff_status_t *s, uint8_t *out, size_t max) {
    if (!s || !out) return 0;
    const size_t nn = textlaenge(s->name, FF_TEXT_MAX - 1);
    const size_t nt = textlaenge(s->lauftext, FF_TEXT_MAX - 1);
    const size_t gesamt = KOPF + 1 + nn + 1 + nt;
    if (gesamt > max) return 0;

    const uint16_t soll = (uint16_t)s->soll_cC;
    out[0] = FF_STATUS_VERSION;
    out[1] = (uint8_t)((s->entkoppeln ? F_ENTKOPPELN : 0) | (s->zustand_gueltig ? F_GUELTIG : 0) |
                       (s->an ? F_AN : 0) | (s->fest_hz ? F_FEST_HZ : 0) | (s->regelt ? F_REGELT : 0));
    out[2] = (uint8_t)soll;
    out[3] = (uint8_t)(soll >> 8);
    out[4] = s->fehler;
    uint8_t *p = out + KOPF;
    *p++ = (uint8_t)nn;
    memcpy(p, s->name, nn);
    p += nn;
    *p++ = (uint8_t)nt;
    memcpy(p, s->lauftext, nt);
    return gesamt;
}

// Ein Textfeld: Laenge, dann Bytes. Steuerzeichen gehoeren nicht auf ein Display.
static const uint8_t *text_lesen(const uint8_t *p, const uint8_t *ende, char out[FF_TEXT_MAX]) {
    if (p >= ende) return NULL;
    const size_t n = *p++;
    if (n >= FF_TEXT_MAX || n > (size_t)(ende - p)) return NULL;
    for (size_t i = 0; i < n; i++)
        if (p[i] < 0x20 || p[i] == 0x7F) return NULL;
    memcpy(out, p, n);
    out[n] = '\0';
    return p + n;
}

bool ff_status_lesen(const uint8_t *d, size_t len, ff_status_t *s) {
    if (!d || !s || len < KOPF + 2 || d[0] != FF_STATUS_VERSION || (d[1] & ~F_ALLE)) return false;
    ff_status_t n;
    memset(&n, 0, sizeof(n));
    n.entkoppeln      = d[1] & F_ENTKOPPELN;
    n.zustand_gueltig = d[1] & F_GUELTIG;
    n.an              = d[1] & F_AN;
    n.fest_hz         = d[1] & F_FEST_HZ;
    n.regelt          = d[1] & F_REGELT;
    n.soll_cC         = (int16_t)(uint16_t)(d[2] | (d[3] << 8));
    n.fehler          = d[4];
    const uint8_t *ende = d + len;
    const uint8_t *p = text_lesen(d + KOPF, ende, n.name);
    if (p) p = text_lesen(p, ende, n.lauftext);
    if (p != ende) return false;        // auch NULL; keine ueberzaehligen Bytes
    *s = n;
    return true;
}

bool ff_adv_will_koppeln(const uint8_t *adv, size_t len) {
    static const uint8_t dienst[16] = { FF_UUID(FF_UUID_DIENST) };
    for (size_t i = 0; adv && i < len;) {
        const size_t l = adv[i];
        if (l == 0 || i + 1 + l > len) return false;
        const uint8_t typ = adv[i + 1];
        if (typ == 0x06 || typ == 0x07)         // 128-Bit-UUIDs, Teil-/Gesamtliste
            for (size_t k = i + 2; k + 16 <= i + 1 + l; k += 16)
                if (memcmp(adv + k, dienst, 16) == 0) return true;
        i += 1 + l;
    }
    return false;
}

void ff_werksname(const char *id, char *out, size_t max) {
    const size_t n = id ? strlen(id) : 0;
    snprintf(out, max, "Raumfühler %s", n >= 4 ? id + n - 4 : (id ? id : ""));
}
