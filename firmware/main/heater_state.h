// Thread-sicherer Anzeige-Zustand der Heizung.
// Writer: Bus-Master-Task (Antwort-Frames + eigener Ist/Soll) und WLAN-Modul.
// Reader: HTTP-Handler. Geschuetzt durch portMUX (cross-core), Zugriff nur
// ueber die Funktionen unten — nie direkt.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "bluewire.h"
#include "verbrauch.h"

typedef struct {
    // aus dem Antwort-Frame der Heizung (RESP)
    uint8_t  run_state;
    bool     on;
    uint16_t voltage_dV;        // 0,1 V
    uint16_t fan_rpm;
    uint16_t fan_voltage_dV;    // 0,1 V
    uint16_t hx_temp_C;         // Waermetauscher °C
    uint16_t glow_voltage_dV;   // 0,1 V
    uint16_t glow_current_cA;   // 10 mA (0,01 A)
    uint8_t  pump_dHz;          // 0,1 Hz — tatsaechliche Foerderrate
    uint8_t  error;
    uint8_t  fixed_dHz;         // 0,1 Hz — Sollwert, den die Heizung im
                                // Fest-Hz-Betrieb zurueckmeldet (Rx-Byte 19)
    int64_t  last_resp_us;      // esp_timer_get_time() der letzten Antwort (bus_ok)
    // Sollzustand, den der P4 als Controller haelt/sendet
    int8_t   ist_temp;
    uint8_t  soll_temp;
    uint8_t  soll_dHz;          // 0,1 Hz — manuelle/Ersatz-/Regler-Anforderung
    bool     sanft_aktiv;
    int16_t  ist_dC;
    bool     fest_hz;           // true = Fest-Hz-Betrieb statt Thermostat
    // Woher die Regelgroesse kommt. Ohne gueltige Quelle laeuft die Heizung
    // mit fester Foerderrate, weil eine geratene Temperatur gefaehrlich waere.
    bool     temp_gueltig;
    char     temp_quelle[24];
    uint32_t temp_alter_s;
    // WLAN
    bool     wifi_link;
    int8_t   wifi_rssi;         // dBm
} heater_state_t;

void heater_state_init(void);
void heater_state_set_resp(const bluewire_resp_t *r);   // Bus-Master
void heater_state_set_soll_ist(int8_t ist, uint8_t soll); // Bus-Master
// Betriebsart und gewaehlte Frequenz mitfuehren (Bus-Master).
void heater_state_set_modus(bool fest_hz, uint8_t soll_dHz);
// Herkunft der Regelgroesse mitfuehren (Bus-Master).
void heater_state_set_temp_quelle(bool gueltig, const char *name, uint32_t alter_s);
void heater_state_set_wifi(bool link, int8_t rssi);     // WLAN-Modul
heater_state_t heater_state_snapshot(void);             // HTTP-Handler

void heater_state_set_regler(bool aktiv, int16_t ist_dC);
verbrauch_t heater_state_verbrauch(void);

typedef struct {
    double netto_kg; // Historischer Feldname: Eingang ist BRUTTO inkl. Behaelter.
    bool gueltig;
    int64_t stand_us;
} tankgewicht_t;
void heater_state_set_tank(double brutto_kg, bool gueltig);
tankgewicht_t heater_state_tank(void);
