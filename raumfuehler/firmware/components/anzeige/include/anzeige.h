// =====================================================================
// Das Bild des Raumfuehlers.
//
// Diese Schicht kennt weder Panel noch Netz — sie bekommt fertige Werte
// und malt daraus ein Bild. Das ist kein Selbstzweck: Ohne
// ESP-Abhaengigkeit laesst sich dasselbe Layout am PC bauen und als PNG
// ansehen (tools/anzeige_vorschau.sh). Jede Layoutfrage sonst kostet
// einen Flashvorgang und einen Gang zum Geraet.
//
// Deshalb stehen die Werte hier auch als einfache Felder und nicht als
// heizung_zustand_t: Dieser Header soll nichts aus dem IDF ziehen.
//
// --- Was auf dem Bild steht ------------------------------------------
//
//   +--------------------------------------------------+
//   | Wohnzimmer                            [###] a1b0 |  Name, Akku, Kennung
//   +--------------------------------------------------+
//   |                                                  |
//   |  22,4 °C                                  48 %rF |  eigene Messung
//   |                                                  |
//   | Soll 21 °C                                heizt  |  von der Heizung
//   +--------------------------------------------------+
//   | meldet, regelt aber nicht                        |  was klemmt
//   +--------------------------------------------------+
//
// Gross ist die EIGENE Messung, denn das ist die Aufgabe des Geraets.
// Alles, was die Heizung sagt, steht kleiner darunter — und der
// Sollwert kommt aus /api/state, nie aus einer eigenen Annahme.
// =====================================================================
#pragma once

#include <stdbool.h>
#include "zeichnen.h"

typedef struct {
    // --- die eigene Messung ---
    float grad;             // NAN = keine gueltige Messung
    float feuchte;          // NAN = unbekannt

    // --- wer wir sind ---
    const char *name;       // Anzeigename, wie er an der Heizung steht
    const char *id;         // eigene MAC, klein und ohne Trenner

    // --- wie es dem Melden geht ---
    bool verbunden;
    bool regelt_uns;        // regelt die Heizung nach diesem Fuehler?
    bool per_ble;           // Heizung empfaengt unsere BLE-Pakete
    bool nur_ble;           // Fuehler ohne WLAN (nRF52840): kein Hotspot im Text
    bool akku_schwach;      // nur Fuehler, die ihre Akkuspannung messen
    bool ungekoppelt;       // nRF52840: noch an keine Heizung gekoppelt
    bool akku_zeigen;       // Akkusymbol im Kopf (nur am Akku, nicht am USB)
    unsigned akku_balken;   // 0..3 gefuellte Balken

    // --- was die Heizung sagt (aus /api/state) ---
    bool        zustand_gueltig;
    float       soll;
    bool        heizung_an;
    bool        fest_hz;    // regelt nach Pumpenfrequenz statt Temperatur
    int         fehler;     // 0 = keiner, sonst "E-XX"
    const char *lauftext;   // run_text der Heizung, darf NULL sein
} anzeige_daten_t;

// Baut das vollstaendige Bild. Die Flaeche wird dabei geloescht — es
// bleibt nichts vom vorigen Bild stehen.
void anzeige_bauen(zeichenflaeche_t *zf, const anzeige_daten_t *daten);

// Hinweisbild ohne Messwert, fuer Kopplung und Dienstfunktionen. gross darf
// NULL sein; sonst sind es Ziffern (die grosse Schrift kennt nur diese), etwa
// der Kopplungscode "123 456".
void anzeige_hinweis(zeichenflaeche_t *zf, const char *kopf, const char *gross,
                     const char *zeile, const char *fuss);
