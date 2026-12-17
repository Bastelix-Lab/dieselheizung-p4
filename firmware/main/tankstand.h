#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"
#include "verbrauch.h"

typedef enum {
    TANK_FREI, TANK_UNBEKANNT, TANK_RESERVE, TANK_TARA_FEHLT, TANK_WAAGE_FEHLT,
    TANK_WAAGE_UEBER_KAPAZITAET
} tank_sperre_t;
typedef struct {
    bool bekannt, start_ok, waage, waage_frisch, tara_gueltig;
    double liter, brutto_kg, netto_kg;
    tank_sperre_t sperre;
    uint32_t revision; // dauerhafter Schutz vor doppelten Nachfuell-Requests
    bool zyklus_bekannt, zyklus_teilweise;
    uint32_t zyklus_luecken_s;
    uint32_t kapazitaet_ml;
    tank_quelle_t quelle;
    char waage_id[TANK_WAAGE_ID_LEN];
    int64_t gewicht_us; // letzter gueltiger Rohwert der ausgewaehlten Quelle
} tankstand_t;

void tankstand_init(void);
tankstand_t tankstand_get(void);
void tankstand_erfassen(const verbrauch_t *gesamt, uint8_t run_state);
verbrauch_t tankstand_verbrauch(void); // aktueller/letzter Heizzyklus, nicht Display-Laufzeit
void tankstand_gewicht(double brutto_kg, bool gueltig);
esp_err_t tankstand_manuell(double liter, bool nachfuellen, uint32_t revision);
void tankstand_sichern(void);
void tankstand_vor_neustart_sichern(void);
esp_err_t tankstand_quelle_setzen(bool waage, uint16_t tara_g, bool tara_gueltig, uint32_t kapazitaet_ml);
const char *tankstand_sperrtext(tank_sperre_t sperre); // DE-Basis fuer ui_tr

#define TANK_WAAGEN_MAX 4
#define TANK_WAAGE_NAME_LEN 24
typedef struct {
    char id[TANK_WAAGE_ID_LEN], name[TANK_WAAGE_NAME_LEN];
    uint32_t alter_s;
    bool ausgewaehlt;
} tank_waage_info_t;
// Meldet nur Identitaet (messung=false) oder Messung/Ausfall. Fremde Quellen
// duerfen weder Gueltigkeit noch Alter oder Tankinhalt beeinflussen.
esp_err_t tankstand_waage_melden(const char *id, const char *name, bool messung,
    double brutto_kg, bool gueltig, bool *ausgewaehlt);
esp_err_t tankstand_waagen_liste(tank_waage_info_t *liste, size_t max, size_t *anzahl);
esp_err_t tankstand_quelle_waehlen(tank_quelle_t quelle, const char *id,
    uint16_t tara_g, bool tara_gueltig, uint32_t kapazitaet_ml);
