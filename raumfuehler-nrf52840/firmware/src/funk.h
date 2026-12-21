// Bluetooth-Seite des Raumfuehlers: Kopplung, Messwerte senden, Zustand der
// Heizung empfangen. Vereinbarung: firmware/components/fuehlerfunk.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "bthome.h"
#include "fuehlerfunk.h"

int  funk_start(void);
bool funk_gekoppelt(void);

// Eigene Kennung: Bluetooth-Adresse als 12 Hexziffern.
const char *funk_kennung(void);

// Wartet, bis ein P4 gekoppelt hat. code_zeigen bringt den sechsstelligen Code
// auf das Display (0 = steht dort). offen_zeigen misst und zeigt das Bild ohne
// Kopplung; es kommt sofort und dann jede Minute, solange niemand verbunden ist.
void funk_koppeln(int (*code_zeigen)(uint32_t code), void (*offen_zeigen)(void));

// Eine Meldung senden. Verbindet sich das P4 dabei, wird sein Zustand noch vor
// der Rueckkehr uebernommen.
int  funk_senden(const bthome_werte_t *w);

// Zuletzt empfangener Zustand. false, wenn nie einer kam oder er zu alt ist.
bool funk_status(ff_status_t *s);

// Bindung und Schluessel verwerfen; der naechste P4 bekommt einen neuen.
int  funk_entkoppeln(void);
