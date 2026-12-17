#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>
#define ZEITPLAN_SLOTS      4

// Wochentage als Bitmaske, Bit 0 = Sonntag ... Bit 6 = Samstag
// (gleiche Zaehlung wie tm_wday).
#define ZEITPLAN_TAG(wday)  (1u << (wday))
#define ZEITPLAN_WERKTAGS   0x3E    // Mo-Fr
#define ZEITPLAN_WOCHENENDE 0x41    // Sa+So
#define ZEITPLAN_ALLE       0x7F

typedef struct {
    bool    aktiv;
    uint8_t tage;           // Bitmaske, siehe oben
    uint8_t ein_std, ein_min;
    uint8_t aus_std, aus_min;
    uint8_t soll_temp;      // °C, wird beim Einschalten mitgesetzt
} zeitplan_t;


typedef struct {
    bool aktiv;
    time_t aktiv_bis;       // Ende der zusammenhaengenden, ueberlappenden Heizphase
    int start_slot;        // -1, sonst Startpunkt in der aktuellen Minute
    time_t start_zeit;
    time_t naechster;
    bool naechster_ein;
} zeitplan_lage_t;

void zeitplan_berechnen(const zeitplan_t plan[ZEITPLAN_SLOTS], time_t jetzt,
                        zeitplan_lage_t *lage);
