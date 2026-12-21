// BLE-Empfang der Raumfuehler: Gueltige Pakete regeln die Heizung.
//
// Der Raumfuehler sendet seine Messwerte jede Minute als verschluesseltes
// BTHome-v2-Advertising (siehe components/bthome). Hier hoert der P4 ueber
// den Bluetooth-Controller im C6 mit (NimBLE auf dem P4, HCI ueber dieselbe
// SDIO-Verbindung wie das WLAN). Jedes gueltige neue Paket — Adresse
// angemeldet, MIC stimmt, Zaehler hoeher als der letzte — geht als Meldung
// dieses Fuehlers an raumtemp, genau wie eine WLAN-Meldung mit seiner id.
// Ob er regelt, entscheidet dort wie bisher der eingestellte Regelfuehler.
//
// Der Fuehler schaltet erst auf BLE um, wenn die Heizung ihm in der Antwort
// auf /api/raumtemp bestaetigt, dass seine Pakete ankommen ("ble_empfang").
// Bleiben sie aus, sagt die naechste Antwort das, und er meldet wieder per
// WLAN — die Regelung haengt also nie an einem Weg, der nicht funktioniert.
//
// Anmeldung: Der Fuehler schickt seine BLE-Adresse und seinen Schluessel bei
// der WLAN-Meldung mit (/api/raumtemp?...&ble=..&key=..). Damit gilt fuer
// BLE dieselbe Vertrauensgrenze wie bisher: Wer im Netz der Heizung ist, darf
// Temperaturen melden. Gescannt wird ausschliesslich nach angemeldeten
// Adressen (Filterliste im Controller), damit fremde Geraete in der Naehe
// keinen Verkehr auf der SDIO-Strecke zum C6 erzeugen.
//
// Der reine Bluetooth-Fuehler (nRF52840) kennt kein WLAN. Er wird per Bluetooth
// gekoppelt und bekommt den Zustand der Heizung zurueck, siehe ble_link.h. Seine
// Messwerte nehmen danach denselben Weg wie oben.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"

#define BLE_FUEHLER_MAX   4

// Ein Paket gilt als "frisch empfangen", wenn es hoechstens so alt ist. Der
// Fuehler sendet jede Minute; 150 s verzeihen ein verpasstes Paket.
#define BLE_FRISCH_S      150

// WLAN-Abstand, den die Heizung einem Fuehler im BLE-Betrieb vorgibt
// (Anzeige und Anmeldung auffrischen). Der Fuehler begrenzt auf 240..3600 s.
#define BLE_WLAN_TAKT_S   900

// Startet den Empfang im Hintergrund. Ohne Funk (Betriebsart "Aus") tut es
// nichts. Fehler beim Einschalten des C6-Controllers sind nicht fatal: das
// WLAN laeuft weiter, der Zustand steht in /api/ble.
void ble_empfang_start(void);

typedef enum {
    BLE_ANM_NEU,          // gespeichert
    BLE_ANM_UNVERAENDERT, // war schon so angemeldet, nichts geschrieben
    BLE_ANM_UNGUELTIG,    // id/Adresse/Schluessel fehlerhaft
    BLE_ANM_VOLL,         // alle Plaetze belegt
    BLE_ANM_SPEICHER,     // NVS-Fehler, nichts geaendert
} ble_anmeldung_t;

// Fuehler anmelden: id wie bei /api/raumtemp (WLAN-MAC), name = der dort
// gemeldete Name (darf NULL sein; er gilt dann auch fuer die BLE-Meldungen),
// ble_hex = 12 Hexziffern der BLE-Adresse, schluessel_hex = 32 Hexziffern.
ble_anmeldung_t ble_empfang_anmelden(const char *id, const char *name,
                                     const char *ble_hex, const char *schluessel_hex);

// Kam vom Fuehler mit dieser id in den letzten BLE_FRISCH_S Sekunden ein
// gueltiges Paket an?
bool ble_empfang_frisch(const char *id);

// Akkuspannung dieses Fuehlers in mV, wenn er sie in der letzten halben Stunde
// gemeldet hat. Am USB-Kabel meldet der Fuehler keine.
bool ble_empfang_akku(const char *id, uint16_t *mV);

// Diagnose fuer GET /api/ble. Schluessel tauchen darin nie auf.
void ble_empfang_json(cJSON *o);
