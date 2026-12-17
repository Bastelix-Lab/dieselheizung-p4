// =====================================================================
// Meldetakt des Raumfuehlers am Akku — wann wird wie gefunkt?
//
// Der Fuehler wacht jede Minute kurz auf, misst und sendet die Messung als
// verschluesseltes BLE-Paket (ein paar hundert Millisekunden). Das teure
// WLAN (mehrere Sekunden bei 80 mA) braucht es nur noch fuer drei Dinge:
//
//   - Anmeldung: BLE-Adresse und Schluessel gehen per WLAN an die Heizung.
//   - Bestaetigung: Die Antwort sagt, ob die Heizung unsere BLE-Pakete
//     tatsaechlich empfaengt ("ble_empfang").
//   - Anzeige: Soll, Heizungszustand und Name kommen aus /api/state.
//
// Zwei Betriebsarten, und der Wechsel geschieht von selbst:
//
//   BLE regelt (bestaetigt) — WLAN nur alle wlan_takt_s (Vorgabe der
//       Heizung, sonst 15 min). Die Regelung lebt von den BLE-Paketen.
//   WLAN regelt (Rueckfall) — WLAN-Meldung bei 0,2 °C
//       Aenderung, spaetestens nach 240 s. Gilt nach jedem Kaltstart, wenn
//       die Heizung BLE nicht kennt oder nicht empfaengt, und wenn das
//       Senden per BLE mehrmals in Folge scheitert.
//
// Damit kann der Fuehler nie in einem Zustand haengen, in dem niemand
// mehr regelt: Kommt BLE nicht an, sagt die naechste WLAN-Antwort das, und
// er meldet wieder per WLAN.
//
// Ohne ESP-IDF-Abhaengigkeit, damit tests/test_meldetakt.c es am PC prueft.
// =====================================================================
#pragma once

#include <math.h>
#include <stdbool.h>
#include <stdint.h>

// Kurzes Aufwachen: messen und per BLE senden.
#define MELDETAKT_KURZ_S                60

// Ohne BLE-Bestaetigung (Rueckfall). Die Heizung verwirft einen
// externen Wert nach 600 s; mit 240 s darf eine Meldung ausfallen.
#define MELDETAKT_WLAN_SPAETESTENS_S   240
#define MELDETAKT_AB_AENDERUNG_C       0.2f

// Mit BLE-Bestaetigung: WLAN-Abstand, wenn die Heizung keinen vorgibt,
// und die Grenzen fuer ihre Vorgabe.
#define MELDETAKT_WLAN_BLE_STANDARD_S  900
#define MELDETAKT_WLAN_BLE_MIN_S       240
#define MELDETAKT_WLAN_BLE_MAX_S      3600

// Zwischen zwei WLAN-Kontakten wird das Bild nur bei so viel Aenderung der
// eigenen Messung neu aufgebaut (Soll und Zustand stammen dann aus dem
// letzten Kontakt).
#define MELDETAKT_BILD_AB_AENDERUNG_C  0.2f

// So viele BLE-Sendungen duerfen in Folge scheitern, bevor der Fuehler
// wieder per WLAN meldet.
#define MELDETAKT_BLE_FEHLER_MAX         3

// Findet der Fuehler die Heizung so oft in Folge nicht, wird gespart:
//   WLAN-Betrieb: SPAR_S lang schlafen, Kurzmessungen auslassen (Sommer,
//       Heizung aus).
//   BLE-Betrieb: Die Kurzmessungen mit BLE laufen weiter — die Heizung
//       regelt womoeglich gerade danach, und sie verwirft einen Wert nach
//       600 s. Nur das WLAN versucht es dann bloss noch alle WLAN_BLE_MAX_S.
#define MELDETAKT_OHNE_NETZ_BIS_SPAR     5
#define MELDETAKT_SPAR_S               600

// Im BLE-Betrieb behaelt das Bild nach einem einzelnen gescheiterten
// WLAN-Kontakt den letzten Stand der Heizung (Soll, Zustand). Erst ab so
// vielen Fehlanlaeufen in Folge zeigt es "keine Verbindung".
#define MELDETAKT_KONTAKT_HALTEN         2

typedef struct {
    uint32_t seit_wlan_ms;      // seit dem letzten vollen Aufwachen (gesaettigt)
    float    zuletzt_gemeldet;  // zuletzt per WLAN zu melden versuchter Wert
    float    angezeigt;         // Temperatur, die auf dem Papier steht
    bool     ble_regelt;        // Heizung hat den BLE-Empfang bestaetigt
    uint16_t wlan_takt_s;       // WLAN-Abstand im BLE-Betrieb
    uint8_t  ble_fehler;        // BLE-Sendungen in Folge gescheitert
    uint16_t ohne_netz;         // volle Anlaeufe in Folge ohne WLAN
} meldetakt_t;

// Anfangszustand nach einem Kaltstart (auch als Initialisierer fuer
// RTC_DATA_ATTR geeignet).
#define MELDETAKT_ANFANG { .zuletzt_gemeldet = NAN, .angezeigt = NAN, \
                           .wlan_takt_s = MELDETAKT_WLAN_BLE_STANDARD_S }

void     meldetakt_anfang(meldetakt_t *t);

bool     meldetakt_sparbetrieb(const meldetakt_t *t);

// Schlafdauer bis zum naechsten Aufwachen.
uint32_t meldetakt_schlaf_s(const meldetakt_t *t);

// Groesster Abstand zwischen zwei WLAN-Kontakten in der aktuellen Betriebsart.
uint32_t meldetakt_wlan_abstand_s(const meldetakt_t *t);

// Kurzes Aufwachen: Ist jetzt ein volles (WLAN) noetig?
bool meldetakt_wlan_noetig(const meldetakt_t *t, bool messung_ok, float grad);

// Kurzes Aufwachen ohne WLAN: Soll das Bild trotzdem neu? Nur im
// BLE-Betrieb — sonst kommt bei Aenderung ohnehin das volle Aufwachen.
bool meldetakt_bild_noetig(const meldetakt_t *t, bool messung_ok, float grad);

// Ergebnis einer BLE-Sendung. true = der BLE-Betrieb wurde deshalb
// verlassen (Rueckfall auf WLAN).
bool meldetakt_ble_ergebnis(meldetakt_t *t, bool gesendet);

// Was ein volles Aufwachen ergeben hat.
typedef struct {
    bool     netz;           // WLAN-Verbindung kam zustande
    bool     erreicht;       // die Heizung hat auf die Meldung geantwortet
    bool     ble_bekannt;    // ihre Antwort enthielt "ble_empfang"
    bool     ble_empfang;    // ... und zwar true
    uint32_t wlan_takt_s;    // ihre Vorgabe, 0 = keine
    float    gemeldet;       // gemessener Wert, NAN = keine gueltige Messung
} meldetakt_kontakt_t;

// Nach dem vollen Aufwachen. true = die Betriebsart hat gewechselt.
bool meldetakt_kontakt(meldetakt_t *t, const meldetakt_kontakt_t *k);

// Nach einem gescheiterten WLAN-Kontakt: Gilt fuers Bild weiter, was die
// Heizung beim letzten Kontakt sagte? Nur im BLE-Betrieb und nur fuer
// einzelne Aussetzer.
bool meldetakt_alter_kontakt_gilt(const meldetakt_t *t);

// Ein Bild mit dieser Temperatur steht jetzt auf dem Papier.
void meldetakt_bild_gezeigt(meldetakt_t *t, float grad);

// Wach- und kommende Schlafzeit gutschreiben, unmittelbar vor dem Schlafen.
void meldetakt_gutschreiben(meldetakt_t *t, uint64_t wach_ms, uint32_t schlaf_s);
