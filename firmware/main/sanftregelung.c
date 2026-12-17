#include "sanftregelung.h"

static uint8_t begrenzen(int n, int min, int max) {
    return n < min ? min : n > max ? max : n;
}

uint8_t sanftregler_schritt(sanftregler_t *r, int64_t jetzt,
    int16_t ist, uint8_t soll, uint8_t min, uint8_t max, uint8_t gemeldet, bool bus_frisch) {
    if (max <= min) { *r = (sanftregler_t){0}; return min; }
    if (!r->bereit || jetzt < r->takt_us) {
        *r = (sanftregler_t){ .bereit = true, .temperatur_mC = ist * 100,
            .ausgabe_dHz = begrenzen(gemeldet, min, max), .takt_us = jetzt };
    }
    r->ausgabe_dHz = begrenzen(r->ausgabe_dHz, min, max);
    if (!bus_frisch) { r->takt_us = jetzt; return r->ausgabe_dHz; }
    // Fester Takt, unabhaengig von UART-/HTTP-Last. Nach einer Pause keine
    // aufgesparten Leistungsspruenge nachholen.
    if (jetzt - r->takt_us < 10000000) return r->ausgabe_dHz;
    r->takt_us = jetzt;
    r->temperatur_mC += (ist * 100 - r->temperatur_mC) / 3; // ca. 30 s Filter
    int fehler = soll * 1000 - r->temperatur_mC;
    if (fehler < 0) fehler = 0;
    if (fehler > 4000) fehler = 4000;
    const int ziel = min + ((max - min) * fehler + 2000) / 4000;
    if (ziel > r->ausgabe_dHz) r->ausgabe_dHz++;
    if (ziel < r->ausgabe_dHz) r->ausgabe_dHz--;
    return r->ausgabe_dHz;
}
