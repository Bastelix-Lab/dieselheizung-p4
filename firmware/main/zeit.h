// =====================================================================
// Zeitverwaltung: DS3231 (gepuffert) + NTP + Ortszeit.
//
// Warum ueberhaupt: Die Zeitschaltuhr soll auch dann laufen, wenn kein
// WLAN da ist (Camping, Baustelle, Stromausfall im Heimnetz). Der ESP32
// selbst startet ohne Uhrzeit — die Quelle ist deshalb die Reihenfolge
//   1. DS3231-Modul   (immer, sofort beim Boot, batteriegepuffert)
//   2. NTP            (sobald WLAN steht — stellt die RTC dann nach)
//   3. Browser        (Notnagel im Hotspot-Betrieb, siehe /api/zeit)
//
// Systemzeit und RTC laufen in UTC, angezeigt wird Ortszeit inkl.
// Sommerzeit.
// =====================================================================
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <time.h>
#include "esp_err.h"

typedef enum {
    ZEIT_QUELLE_KEINE = 0,  // Uhrzeit unbekannt — Zeitschaltuhr ruht
    ZEIT_QUELLE_RTC,        // aus dem DS3231 (auch: von Hand gestellt)
    ZEIT_QUELLE_NTP,        // per NTP gesetzt, RTC wird nachgefuehrt
} zeit_quelle_t;

// Zeitzone setzen, RTC suchen und die Systemzeit stellen. Danach laeuft
// ein Pflege-Task, der RTC und Systemzeit gegeneinander abgleicht.
void zeit_init(void);

// NTP starten (nur im Heim-WLAN sinnvoll). Mehrfachaufrufe sind erlaubt.
void zeit_sntp_start(void);

bool zeit_gueltig(void);
zeit_quelle_t zeit_quelle(void);
const char *zeit_quelle_name(zeit_quelle_t q);

// Ortszeit holen bzw. formatieren (strftime-Format). Liefert false, wenn
// die Uhrzeit unbekannt ist; buf enthaelt dann "--:--".
bool zeit_jetzt(struct tm *lokal);
bool zeit_text(char *buf, size_t n, const char *format);

// "So" ... "Sa" — strftime kennt in der C-Locale nur englische Namen.
const char *zeit_wochentag_kurz(int tm_wday);

// Uhr von Hand stellen (UTC-Zeitstempel, z. B. aus dem Browser).
// Setzt Systemzeit und RTC.
esp_err_t zeit_setzen(time_t utc);

// Steckt ein DS3231-Modul am I2C? Fuer die Diagnose ohne serielle Konsole.
bool zeit_rtc_vorhanden(void);

// Temperatur des RTC-Bausteins. Nur zur Anzeige — der Chip sitzt im
// Gehaeuse und misst dessen Eigenwaerme, nicht die Raumtemperatur.
bool zeit_rtc_temperatur(float *grad_c);
