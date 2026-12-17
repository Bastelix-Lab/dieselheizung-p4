// Kleines dokumentiertes ECU-Modell fuer den Pruefstand, kein Verbrennungsmodell.
#pragma once
#include <stdbool.h>
#include <stdint.h>
typedef struct {
    uint8_t pump_min, pump_max;
    uint16_t fan_min, fan_max;
    bool hoch;
} emulator_regler_t;
static inline void emulator_parameter(emulator_regler_t *r, const uint8_t f[24]) {
    if (f[0] != 0x76) return; // Drehknopf laesst die gespeicherten Grenzen unberuehrt.
    if (f[5] > 0 && f[6] > f[5] &&
        ((f[9] << 8) | f[10]) > ((f[7] << 8) | f[8]) && ((f[7] << 8) | f[8]) > 0) {
        r->pump_min = f[5]; r->pump_max = f[6];
        r->fan_min = (uint16_t)((f[7] << 8) | f[8]);
        r->fan_max = (uint16_t)((f[9] << 8) | f[10]);
    }
}
static inline float emulator_anforderung(emulator_regler_t *r, const uint8_t f[24]) {
    if (f[13] == 0xCD) {
        int soll = f[4];
        if (soll < 8) soll = 8;
        if (soll > 35) soll = 35;
        return (soll - 8) / 27.0f;
    }
    // Laut Protokollbeschreibung: Voll-/Mindestleistung mit +/-1 Grad Hysterese.
    if ((int)f[3] >= (int)f[4] + 1) r->hoch = false;
    else if ((int)f[3] <= (int)f[4] - 1) r->hoch = true;
    return r->hoch ? 1.0f : 0.0f;
}
