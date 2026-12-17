#include "automatik.h"
#include "bluewire.h"
#include <string.h>

static uint32_t rest(int64_t jetzt, int64_t seit, uint32_t dauer_s) {
    const int64_t fehlt = (int64_t)dauer_s * 1000000 - (jetzt - seit);
    return fehlt > 0 ? (uint32_t)((fehlt + 999999) / 1000000) : 0;
}
static automatik_aktion_t lage(automatik_t *a, automatik_phase_t p, uint32_t s) {
    a->status = (automatik_status_t){p, s};
    return AUTOMATIK_KEINE;
}
void automatik_start_abgelehnt(automatik_t *a) {
    a->fehler = true;
    a->start_offen = false;
    a->status = (automatik_status_t){AUTOMATIK_FEHLER, 0};
}

automatik_aktion_t automatik_schritt(automatik_t *a, automatik_eingang_t e) {
    if (!e.aktiv) {
        memset(a, 0, sizeof(*a));
        return lage(a, AUTOMATIK_AUS, 0);
    }
    if (!a->aktiv_zuvor || a->generation != e.generation) {
        memset(a, 0, sizeof(*a));
        a->aktiv_zuvor = true;
        a->generation = e.generation;
    }
    const bool frisch = e.bus_ok && e.run_state <= BLUEWIRE_RS_COOLDOWN;
    const bool off = frisch && e.run_state == BLUEWIRE_RS_OFF && !e.an;
    const bool run = frisch && e.run_state == BLUEWIRE_RS_RUN;
    const bool nachlauf = frisch && e.run_state >= BLUEWIRE_RS_STOPACK;
    const bool startphase = frisch && e.run_state >= BLUEWIRE_RS_START && e.run_state < BLUEWIRE_RS_RUN;
    const bool neue_lage = !a->initialisiert || !a->frisch_zuvor || a->letzter_zustand != e.run_state;
    if (frisch) {
        if (e.error > 1) a->fehler = true;
        if (off && neue_lage) {
            a->aus_seit_us = e.jetzt_us;
            if ((a->zyklus && !a->stopp_erwartet) || a->start_offen) a->fehler = true;
            a->zyklus = false;
            a->start_offen = false;
            a->stopp_erwartet = false;
        }
        if (run) {
            if (neue_lage) a->lauf_seit_us = e.jetzt_us;
            a->zyklus = true; // Auch einen beim P4-Neustart laufenden Brenner uebernehmen.
            a->start_offen = false;
        }
        if (startphase && a->start_offen) a->zyklus = true;
        // Ein unerwarteter Nachlauf/Flammenverlust wird nicht durch neue Starts kaschiert.
        if (nachlauf && a->zyklus && !a->stopp_erwartet) a->fehler = true;
        if (off && a->start_offen && e.jetzt_us - a->start_us >= 20LL * 1000000)
            automatik_start_abgelehnt(a);
        a->letzter_zustand = e.run_state;
        a->initialisiert = true;
    }
    a->frisch_zuvor = frisch;
    if (e.wartung) return lage(a, AUTOMATIK_WARTUNG, 0);
    if (!frisch) return lage(a, AUTOMATIK_WARTE_DATEN, 0);
    if (nachlauf || a->stopp_erwartet) return lage(a, AUTOMATIK_NACHLAUF, 0);
    if (e.ein_c < BLUEWIRE_TEMP_MIN_C || e.aus_c > BLUEWIRE_TEMP_MAX_C || e.ein_c >= e.aus_c)
        return lage(a, AUTOMATIK_FEHLER, 0);
    if (startphase || a->start_offen)
        return lage(a, a->fehler ? AUTOMATIK_FEHLER : AUTOMATIK_HEIZT, 0);
    if (run) {
        const uint32_t bleibt = rest(e.jetzt_us, a->lauf_seit_us, AUTOMATIK_MIN_LAUF_S);
        if (!e.temp_gueltig) return lage(a, AUTOMATIK_WARTE_DATEN, 0);
        if (bleibt) return lage(a, AUTOMATIK_MIN_LAUF, bleibt);
        if (e.temp_dC >= (int16_t)e.aus_c * 10) {
            a->stopp_erwartet = true;
            lage(a, AUTOMATIK_NACHLAUF, 0);
            return AUTOMATIK_STOP;
        }
        return lage(a, a->fehler ? AUTOMATIK_FEHLER : AUTOMATIK_HEIZT, 0);
    }
    if (a->fehler) return lage(a, AUTOMATIK_FEHLER, 0);
    if (!off || !e.temp_gueltig) return lage(a, AUTOMATIK_WARTE_DATEN, 0);
    if (e.tank_gesperrt) return lage(a, AUTOMATIK_TANK, 0);
    const uint32_t bleibt = rest(e.jetzt_us, a->aus_seit_us, AUTOMATIK_MIN_PAUSE_S);
    if (bleibt) return lage(a, AUTOMATIK_PAUSE, bleibt);
    if (e.temp_dC <= (int16_t)e.ein_c * 10 && e.start_erlaubt) {
        a->start_offen = true;
        a->start_us = e.jetzt_us;
        lage(a, AUTOMATIK_HEIZT, 0);
        return AUTOMATIK_START;
    }
    return lage(a, AUTOMATIK_BEREIT, 0);
}
