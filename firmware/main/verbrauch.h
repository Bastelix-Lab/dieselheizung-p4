#pragma once
#include <stdint.h>
#include <stdbool.h>

#define TANK_KAPAZITAET_STANDARD_ML 20000u
#define TANK_KAPAZITAET_MIN_ML 1000u
#define TANK_KAPAZITAET_MAX_ML 100000u
#define TANK_GEWICHT_MAX_KG 200.0

typedef enum { TANK_QUELLE_MANUELL = 0, TANK_QUELLE_MQTT = 1, TANK_QUELLE_DIREKT = 2 } tank_quelle_t;
#define TANK_WAAGE_ID_LEN 13
// Genau eine MAC als 12 Hexzeichen; Ausgabe ist kanonisch kleingeschrieben.
static inline bool tank_waage_id_lesen(const char *id, char aus[TANK_WAAGE_ID_LEN]) {
    if (!id) return false;
    for (unsigned i = 0; i < 12; ++i) {
        char c = id[i];
        if (c >= 'A' && c <= 'F') c += 'a' - 'A';
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
        if (aus) aus[i] = c;
    }
    if (id[12]) return false;
    if (aus) aus[12] = 0;
    return true;
}
static inline bool tank_kapazitaet_gueltig(uint32_t ml) {
    return ml >= TANK_KAPAZITAET_MIN_ML && ml <= TANK_KAPAZITAET_MAX_ML;
}

// Frequenzintegration, kein Durchflussmesser. Nur beobachtete Intervalle
// bis 2 s werden gezaehlt; Busluecken bleiben ausdruecklich unbekannt.
typedef struct {
    double huebe;
    int64_t letzter_us;
    int64_t luecken_us;
    uint8_t letzte_dHz;
    bool bekannt;
} verbrauch_t;
void verbrauch_erfassen(verbrauch_t *v, int64_t jetzt_us, uint8_t dHz);
int64_t verbrauch_luecken_us(const verbrauch_t *v, int64_t jetzt_us);

// Netto-Dieselmasse; Dichte als Annahme, kein exakter Literstand.
double tank_liter(double netto_kg, uint16_t dichte_g_l);
// Bruttowert der Waage, mit ausdruecklich konfiguriertem Behaeltergewicht.
double tank_waage_liter(double brutto_kg, uint16_t tara_g, uint16_t dichte_g_l, uint32_t kapazitaet_ml);
bool tank_reserve_frei(bool bekannt, double liter, uint32_t kapazitaet_ml);
bool tank_nachfuellen(bool bekannt, double bisher_l, double menge_l, uint32_t kapazitaet_ml, double *neu_l);

bool tank_kg_lesen(const char *payload, double *kg);
bool tank_ist_frisch(bool gueltig, int64_t stand_us, int64_t jetzt_us);

// Gemeinsame Schaetzung fuer Webseite und MQTT. NAN bedeutet unbekannte Rate.
double verbrauch_rate_l_h(const verbrauch_t *v, int64_t jetzt_us, uint16_t dml);
double verbrauch_liter(const verbrauch_t *v, uint16_t dml);
