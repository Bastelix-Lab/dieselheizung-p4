// Nur fuer ble_empfang.c (Speicher, Scan, Pakete) und ble_link.c
// (Verbindungen). Beide teilen sich Funk und Anmeldungen.
#pragma once

#include "cJSON.h"
#include "host/ble_hs.h"
#include "ble_empfang.h"
#include "raumtemp.h"

// --- ble_empfang.c -------------------------------------------------------
typedef struct {
    char id[RAUMTEMP_ID_MAX];
    char name[RAUMTEMP_NAME_MAX];
    bool gekoppelt;                       // per Bluetooth gekoppelt, hat Rueckkanal
    bool abmelden;                        // entfernt, Abmeldung beim Fuehler steht aus
} ble_platz_t;

bool ble_platz(int platz, ble_platz_t *p);             // false = frei
bool ble_platz_frei(void);
int  ble_platz_koppeln(const ble_addr_t *adr, const uint8_t schluessel[16]);   // Platz oder -1
bool ble_platz_leeren(const char *id);                 // auch die Bindung
// Gekoppelten Fuehler zum Abmelden vormerken (gespeichert, uebersteht einen
// Neustart). Ab sofort regelt er nicht mehr und steht in keiner Liste mehr.
bool ble_platz_abmelden(const char *id);
bool ble_empfang_bereit(void);
void ble_scan_neu(void);

// --- ble_link.c ----------------------------------------------------------
void ble_link_einrichten(void);                        // vor dem Start des NimBLE-Hosts
void ble_link_takt(void);                              // Verwaltungsaufgabe
int  ble_link_takt_ms(void);
bool ble_link_sucht(void);                             // Scan ohne Filterliste
void ble_link_anzeige(const struct ble_gap_disc_desc *d);      // Advertising beim Suchen
void ble_link_meldung(int platz, const ble_addr_t *adr, bool sprung);   // gueltiges neues Paket

// Scan und Verbindung schliessen sich aus. Wer den Funk umstellt, belegt ihn.
bool ble_funk_belegen(void);
void ble_funk_freigeben(void);

void ble_link_json(cJSON *o);
void ble_link_fuehler_json(cJSON *f, int platz);
