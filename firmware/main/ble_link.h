// Verbindungen des P4 zu den reinen Bluetooth-Raumfuehlern (nRF52840):
// Kopplung mit Zahlenvergleich und Rueckkanal. Vereinbarung und Ablauf stehen
// in components/fuehlerfunk/include/fuehlerfunk.h.
//
// Koppeln: Der Fuehler zeigt einen sechsstelligen Code, das P4 denselben auf
// dem Display und auf der Webseite. Eine Bestaetigung an einer der beiden
// Stellen genuegt.
//
// Rueckkanal: Der Fuehler ist nur waehrend seiner Meldung jede Minute kurz
// erreichbar. Hat sich der Zustand der Heizung geaendert oder ist der letzte
// zehn Minuten alt, verbindet sich das P4 in genau diesem Moment, schreibt ihn
// und trennt wieder.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "raumtemp.h"

typedef enum {
    KOPPLUNG_AUS,
    KOPPLUNG_SUCHT,
    KOPPLUNG_VERBINDET,
    KOPPLUNG_CODE,        // wartet auf die Bestaetigung
    KOPPLUNG_PRUEFT,
    KOPPLUNG_FERTIG,      // name ist gesetzt
    KOPPLUNG_FEHLER,      // text ist gesetzt
} kopplung_phase_t;

typedef struct {
    kopplung_phase_t phase;
    uint32_t    code;                     // nur in KOPPLUNG_CODE
    uint16_t    rest_s;                   // bis die laufende Phase abbricht
    const char *text;                     // Fehlertext, deutsch, uebersetzbar
    char        name[RAUMTEMP_NAME_MAX];  // gekoppelter Fuehler
} kopplung_t;

// Alle Aufrufe sind aus jeder Aufgabe erlaubt und kehren sofort zurueck.
kopplung_t kopplung_stand(void);
void kopplung_starten(void);              // Hinderungsgruende stehen danach in text
bool kopplung_antworten(uint32_t code, bool stimmt);   // false: dieser Code steht nicht an
void kopplung_beenden(void);              // abbrechen oder Ergebnis wegraeumen

// Entfernt den Fuehler sofort aus Regelung und Listen. Ein gekoppelter wird
// bei seiner naechsten Meldung abgemeldet (er ist nur dann erreichbar) und
// danach geloescht. Gelingt das eine halbe Stunde lang nicht, loescht ihn das
// P4 trotzdem; der Fuehler haelt sich dann weiter fuer gekoppelt.
bool ble_fuehler_entfernen(const char *id);
