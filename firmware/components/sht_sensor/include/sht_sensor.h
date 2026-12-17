// =====================================================================
// Temperatur-/Feuchtefuehler von Sensirion am gemeinsamen I2C-Bus.
//
// Deckt beide Familien ab, weil sie sich denselben Steckplatz teilen und
// aeusserlich kaum zu unterscheiden sind:
//
//   SHT3x  (SHT30/31/35) — 16-Bit-Kommandos, Feuchte = 100 * S / 65535
//   SHT4x  (SHT40/41/45) —  8-Bit-Kommandos, Feuchte = -6 + 125 * S / 65535
//
// Welcher steckt, entscheidet sich beim Start durch einen Messversuch: die
// Antwort traegt zu jedem Wert eine CRC-8: passt sie, hat der Sensor das
// Kommando verstanden. Das ist zuverlaessiger als ein Kennungsregister
// abzufragen — beide sitzen auf derselben Adresse 0x44 und quittieren
// fremde Kommandos einfach nicht.
//
// Der Fuehler ist die RUECKFALLEBENE fuer die Raumtemperatur (siehe
// raumtemp.h): Ohne Netz und ohne externen Fuehler regelt die Heizung
// sonst gar nicht. Er sitzt im Gehaeuse neben Rechner und Display und
// misst deren Abwaerme mit — dafuer gibt es den Korrekturwert in
// raumtemp.h, nicht hier.
// =====================================================================
#pragma once

#include <stdbool.h>
#include "esp_err.h"
#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

// Beide Familien sitzen ab Werk auf 0x44; 0x45 gibt es als Variante
// (SHT3x mit ADDR an VDD, SHT41-B).
#define SHT_I2C_ADDR_A  0x44
#define SHT_I2C_ADDR_B  0x45

typedef enum {
    SHT_TYP_KEINER = 0,
    SHT_TYP_SHT3X,
    SHT_TYP_SHT4X,
} sht_typ_t;

// Sucht den Fuehler auf beiden Adressen und stellt durch einen Messversuch
// fest, welche Familie antwortet.
// ESP_ERR_NOT_FOUND, wenn keiner steckt — das ist kein Fehlerfall, die
// Firmware laeuft dann ohne lokalen Fuehler weiter.
esp_err_t sht_sensor_init(i2c_master_bus_handle_t bus);

// Gefundener Typ bzw. SHT_TYP_KEINER.
sht_typ_t sht_sensor_typ(void);

// Klartext fuer Log und Oberflaeche ("SHT3x", "SHT4x", "keiner").
const char *sht_sensor_typ_name(void);

// Eine Messung (blockiert ~10-20 ms). Beide Zeiger duerfen NULL sein.
// Fehler, wenn keine Antwort kommt oder eine CRC nicht passt — dann ist
// KEIN Wert gesetzt, statt einen falschen zu liefern.
esp_err_t sht_sensor_messen(float *grad_c, float *feuchte_prozent);

// Handle vergessen, damit sht_sensor_init() erneut suchen kann (Fuehler
// abgezogen und wieder gesteckt).
void sht_sensor_vergessen(void);

#ifdef __cplusplus
}
#endif
