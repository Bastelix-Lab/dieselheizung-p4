// Lokale Ein-/Ausschaltregelung: reine, auf dem Host pruefbare Zustandslogik.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define AUTOMATIK_MIN_LAUF_S  (10u * 60u)
#define AUTOMATIK_MIN_PAUSE_S (10u * 60u)

typedef enum {
    AUTOMATIK_AUS = 0, AUTOMATIK_WARTE_DATEN, AUTOMATIK_BEREIT,
    AUTOMATIK_HEIZT, AUTOMATIK_MIN_LAUF, AUTOMATIK_NACHLAUF,
    AUTOMATIK_PAUSE, AUTOMATIK_TANK, AUTOMATIK_FEHLER, AUTOMATIK_WARTUNG
} automatik_phase_t;
typedef struct { automatik_phase_t phase; uint32_t rest_s; } automatik_status_t;
typedef enum { AUTOMATIK_KEINE, AUTOMATIK_START, AUTOMATIK_STOP } automatik_aktion_t;
typedef struct {
    int64_t jetzt_us;
    uint32_t generation;
    bool aktiv, bus_ok, temp_gueltig, tank_gesperrt, wartung, start_erlaubt;
    bool an;
    uint8_t run_state, error, ein_c, aus_c;
    int16_t temp_dC;
} automatik_eingang_t;
typedef struct {
    uint32_t generation;
    bool aktiv_zuvor, frisch_zuvor, initialisiert, fehler;
    bool zyklus, start_offen, stopp_erwartet;
    uint8_t letzter_zustand;
    int64_t lauf_seit_us, aus_seit_us, start_us;
    automatik_status_t status;
} automatik_t;

automatik_aktion_t automatik_schritt(automatik_t *a, automatik_eingang_t e);
// Auch ein unterdessen abgelehnter Start darf nicht jede Runde neu versucht werden.
void automatik_start_abgelehnt(automatik_t *a);
