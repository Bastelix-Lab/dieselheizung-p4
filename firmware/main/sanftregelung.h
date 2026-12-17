#pragma once
#include <stdbool.h>
#include <stdint.h>

// Reine P-Regelung: 4 K unter Soll = Maximum, am/ueber Soll = Minimum.
// 0,1 Hz je 10 s; kein Integrator, kein selbsttaetiges Starten/Abschalten.
typedef struct {
    bool bereit;
    int32_t temperatur_mC;
    uint8_t ausgabe_dHz;
    int64_t takt_us;
} sanftregler_t;

uint8_t sanftregler_schritt(sanftregler_t *r, int64_t jetzt_us,
    int16_t ist_dC, uint8_t soll_C, uint8_t min_dHz, uint8_t max_dHz,
    uint8_t gemeldet_dHz, bool bus_frisch);
