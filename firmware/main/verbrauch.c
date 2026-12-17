#include "verbrauch.h"
#include <math.h>
#include <stdlib.h>
#include <ctype.h>

void verbrauch_erfassen(verbrauch_t *v, int64_t jetzt, uint8_t dHz) {
    if (jetzt < 0 || dHz > 100) return;
    if (!v->bekannt) {
        v->luecken_us = jetzt;
        v->bekannt = true;
    } else {
        int64_t dt = jetzt - v->letzter_us;
        if (dt < 0) return;
        if (dt <= 2000000)
            v->huebe += (v->letzte_dHz + dHz) * 0.05 * dt / 1000000.0;
        else v->luecken_us += dt;
    }
    v->letzter_us = jetzt;
    v->letzte_dHz = dHz;
}

int64_t verbrauch_luecken_us(const verbrauch_t *v, int64_t jetzt) {
    if (!v->bekannt) return jetzt > 0 ? jetzt : 0;
    int64_t dt = jetzt - v->letzter_us;
    return v->luecken_us + (dt > 2000000 ? dt : 0);
}

double tank_liter(double kg, uint16_t dichte) {
    if (!isfinite(kg) || kg < 0 || kg > TANK_GEWICHT_MAX_KG || dichte < 800 || dichte > 900) return -1;
    return kg * 1000.0 / dichte;
}

double tank_waage_liter(double kg, uint16_t tara_g, uint16_t dichte, uint32_t kapazitaet_ml) {
    if (!tank_kapazitaet_gueltig(kapazitaet_ml) || !isfinite(kg) || kg < 0 ||
        kg > TANK_GEWICHT_MAX_KG || tara_g > 30000 || dichte < 800 || dichte > 900)
        return -1;
    const double kapazitaet_l = kapazitaet_ml / 1000.0;
    double liter = fmax(0, kg * 1000.0 - tara_g) / dichte;
    // Relative 2,5-%-Toleranz fuer Waagen-/Dichteschwankungen. Ein kleiner
    // Tank darf nicht dieselbe absolute Ueberfuelltoleranz wie 100 l erhalten.
    if (liter > kapazitaet_l * 1.025) return -1;
    return fmin(liter, kapazitaet_l);
}

bool tank_reserve_frei(bool bekannt, double liter, uint32_t kapazitaet_ml) {
    // Direkt in Litern rechnen: 5 l -> 0,25 l; 20 l -> 1 l; 100 l -> 5 l.
    return tank_kapazitaet_gueltig(kapazitaet_ml) && bekannt && isfinite(liter) &&
           liter >= kapazitaet_ml / 20000.0 && liter <= kapazitaet_ml / 1000.0;
}

bool tank_nachfuellen(bool bekannt, double bisher, double menge, uint32_t kapazitaet_ml, double *neu) {
    if (!tank_kapazitaet_gueltig(kapazitaet_ml)) return false;
    const double kapazitaet_l = kapazitaet_ml / 1000.0;
    if (!neu || !isfinite(menge) || menge <= 0 || menge > kapazitaet_l ||
        (bekannt && (!isfinite(bisher) || bisher < 0 || bisher > kapazitaet_l))) return false;
    double stand = (bekannt ? bisher : 0) + menge;
    if (stand > kapazitaet_l + 0.000001) return false;
    *neu = fmin(stand, kapazitaet_l);
    return true;
}

bool tank_kg_lesen(const char *payload, double *kg) {
    if (!payload || !kg) return false;
    char *ende;
    double wert = strtod(payload, &ende);
    bool gelesen = ende != payload;
    while (isspace((unsigned char)*ende)) ende++;
    if (!gelesen || *ende || !isfinite(wert) || wert < 0 || wert > TANK_GEWICHT_MAX_KG) return false;
    *kg = wert;
    return true;
}
bool tank_ist_frisch(bool gueltig, int64_t stand, int64_t jetzt) {
    return gueltig && stand >= 0 && jetzt >= stand && jetzt - stand <= 180000000;
}

double verbrauch_rate_l_h(const verbrauch_t *v, int64_t jetzt, uint16_t dml) {
    if (!v->bekannt || jetzt < v->letzter_us || jetzt - v->letzter_us > 2000000) return NAN;
    return v->letzte_dHz * dml * 0.000036;
}
double verbrauch_liter(const verbrauch_t *v, uint16_t dml) {
    return v->huebe * dml / 10000000.0;
}
