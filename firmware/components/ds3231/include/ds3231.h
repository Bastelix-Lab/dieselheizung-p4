// =====================================================================
// DS3231 — Echtzeituhr mit eigenem Quarzofen (Steckmodul ZS-042).
//
// Das Guition-Board hat keine RTC. Ohne WLAN weiss die Firmware nach dem
// Einschalten also nicht, wie spaet es ist — fuer die Zeitschaltuhr ist
// das der entscheidende Baustein.
//
// Die Uhr laeuft hier in UTC, nicht in Ortszeit. Grund: Sommer-/Winterzeit
// wird beim Anzeigen aus der Zeitzone berechnet; eine RTC in Ortszeit
// muesste zweimal im Jahr umgestellt werden und waere in der doppelten
// Stunde im Oktober mehrdeutig. Wer das Modul vorher mit einem
// Arduino-Sketch auf Ortszeit gestellt hat, korrigiert das einmalig
// ueber die Zeitsynchronisation (NTP) oder das Einstellungsmenue.
// =====================================================================
#pragma once

#include <time.h>
#include <stdbool.h>
#include "esp_err.h"
#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DS3231_I2C_ADDR     0x68

// Sucht die Uhr am uebergebenen Bus und richtet sie ein: Oszillator laeuft
// auch im Batteriebetrieb weiter, Rechteckausgang und Alarme aus.
// ESP_ERR_NOT_FOUND, wenn kein Modul steckt — das ist kein Fehlerfall,
// die Firmware laeuft dann ohne gepufferte Uhr weiter.
esp_err_t ds3231_init(i2c_master_bus_handle_t bus);

// True, sobald ds3231_init() ein Modul gefunden hat.
bool ds3231_present(void);

// Zeit lesen (UTC). ESP_ERR_INVALID_STATE, wenn die Uhr seit dem letzten
// Stellen stromlos war (Oscillator-Stop-Flag) — der Inhalt ist dann Muell
// und darf nicht uebernommen werden.
esp_err_t ds3231_get_time(struct tm *utc);

// Zeit stellen (UTC) und das Oscillator-Stop-Flag loeschen.
esp_err_t ds3231_set_time(const struct tm *utc);

// Temperatur des Chips in °C (Aufloesung 0,25 K, Genauigkeit ±3 K).
// Taugt zur Anzeige und als Notbehelf, NICHT als Raumtemperatur fuer die
// Regelung — der Baustein sitzt im Gehaeuse und misst dessen Eigenwaerme.
esp_err_t ds3231_read_temperature(float *grad_c);

#ifdef __cplusplus
}
#endif
