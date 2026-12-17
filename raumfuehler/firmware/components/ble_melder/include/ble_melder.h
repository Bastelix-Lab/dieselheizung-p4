// BLE-Melder des Raumfuehlers: ein verschluesseltes BTHome-v2-Paket
// kurz als Advertising senden und den Funk wieder ausschalten.
//
// Der Fuehler sendet bei jedem Aufwachen ein BLE-Paket. Die Heizung regelt
// danach, sobald sie den Empfang bestaetigt ("ble_empfang" in der
// WLAN-Antwort); WLAN dient dann nur noch alle 15 min fuer Anzeige und
// Anmeldung. Wann gewechselt wird, entscheidet components/meldetakt.
//
// Schluessel: 16 Zufallsbytes, beim ersten Senden erzeugt (der Funk laeuft
// dann, esp_fill_random liefert echte Zufallszahlen) und im NVS gemerkt.
// Die Heizung bekommt ihn mit der WLAN-Meldung (siehe heizung.c).
//
// Zaehler: muss je Schluessel streng steigen, sonst verwirft die Heizung
// das Paket als Wiederholung. Er lebt im RTC-Speicher; im NVS steht nur eine
// Reserve in 1000er-Schritten. Nach einem Kaltstart geht es bei der Reserve
// weiter — die Luecke erkennt die Heizung als Neustart, nicht als Verlust.
// So wird der Flash nur alle 1000 Pakete beschrieben.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
#include "bthome.h"

// So lange wird jede Meldung wiederholt (alle 20 ms ein Advertising-Ereignis).
// Die Heizung scannt 40 von 160 ms; bei ~15 Ereignissen geht eine Meldung nur
// verloren, wenn alle danebenliegen.
#define BLE_MELDER_DAUER_MS   300

// Controller ein, Paket senden, Controller aus. Blockiert rund 0,3–0,4 s.
esp_err_t ble_melder_senden(const bthome_werte_t *werte);

// Adresse (12 Hexziffern) und Schluessel (32 Hexziffern) fuer die Anmeldung
// bei der Heizung. false, solange in diesem Lauf noch nichts gesendet wurde.
bool ble_melder_anmeldedaten(char *adresse, size_t adr_len,
                             char *schluessel, size_t schl_len);
