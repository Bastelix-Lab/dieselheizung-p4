// Alles, was am Board haengt: SHT40, E-Paper, Akkumessung, Stromschalter,
// Watchdog. Darueber liegt nur noch Ablauf (main.c) und Funk (funk.c). Fuer die
// Funksimulation gibt es eine zweite Umsetzung in hardware_sim.c.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "zeichnen.h"

int  hw_start(void);

// SHT40 messen. 0 = gueltig (Pruefsumme stimmt), sonst Werte unveraendert.
int  hw_messen(int16_t *temp_cC, uint16_t *feuchte_cP);

// Akkuspannung ueber den internen VDDH-Teiler, ohne Zusatzbauteile. false am
// USB-Kabel (dort liegt die USB-Spannung an) und bei Messfehlern.
bool hw_akku(uint16_t *mV);

// Bild anzeigen, falls es sich vom gezeigten unterscheidet. Entscheidet selbst
// zwischen stillem Teilaufbau und vollem Aufbau. Ein haengendes oder fehlendes
// Panel kostet hoechstens Zeit; danach ruht es zehn Minuten.
int  hw_zeigen(const zeichenflaeche_t *bild);

// Lebenszeichen. Bleibt es drei Minuten aus, startet der Watchdog neu.
void hw_lebt(void);
