// Reine Zustandslogik: keine Hardware, kein RTOS. Alle Aufrufe unter Controller-Sperre.
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef enum { BETRIEB_RUHE, BETRIEB_START, BETRIEB_STOP } betrieb_befehl_t;
typedef struct {
    betrieb_befehl_t befehl;
    int64_t start_bis_us;
    bool priming;
    bool priming_abgelaufen;
    int64_t priming_bis_us;
    bool wartung;
} betriebslogik_t;
typedef struct {
    int64_t jetzt_us;
    bool bus_ok;
    uint8_t run_state;
    bool an;
    bool tank_gesperrt; // zentrale Startsperre; beeinflusst keinen laufenden Heizbetrieb
} betriebsstand_t;

bool betrieb_start_moeglich(const betriebslogik_t *b, betriebsstand_t s);
bool betrieb_starten(betriebslogik_t *b, betriebsstand_t s);
void betrieb_stoppen(betriebslogik_t *b);
bool betrieb_priming(betriebslogik_t *b, betriebsstand_t s, bool an);
bool betrieb_wartung_beginnen(betriebslogik_t *b, betriebsstand_t s);
void betrieb_wartung_beenden(betriebslogik_t *b);
uint8_t betrieb_kommando(betriebslogik_t *b, betriebsstand_t s);
