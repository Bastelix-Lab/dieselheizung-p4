#include "heater_state.h"
#include "tankstand.h"
#include <string.h>
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

static heater_state_t s_state;
static verbrauch_t s_verbrauch;
static portMUX_TYPE    s_mux = portMUX_INITIALIZER_UNLOCKED;

void heater_state_init(void) {
    portENTER_CRITICAL(&s_mux);
    s_state = (heater_state_t){0};
    s_verbrauch = (verbrauch_t){0};
    portEXIT_CRITICAL(&s_mux);
}

void heater_state_set_resp(const bluewire_resp_t *r) {
    int64_t now = esp_timer_get_time();      // vor der Critical Section
    portENTER_CRITICAL(&s_mux);
    s_state.run_state       = r->run_state;
    s_state.on              = r->on;
    s_state.voltage_dV      = r->voltage_dV;
    s_state.fan_rpm         = r->fan_rpm;
    s_state.fan_voltage_dV  = r->fan_voltage_dV;
    s_state.hx_temp_C       = r->hx_temp_C;
    s_state.glow_voltage_dV = r->glow_voltage_dV;
    s_state.glow_current_cA = r->glow_current_cA;
    s_state.pump_dHz        = r->pump_dHz;
    s_state.error           = r->error;
    s_state.fixed_dHz       = r->fixed_dHz;
    s_state.last_resp_us    = now;
    verbrauch_erfassen(&s_verbrauch, now, r->pump_dHz);
    const verbrauch_t gesamt = s_verbrauch;
    portEXIT_CRITICAL(&s_mux);
    tankstand_erfassen(&gesamt, r->run_state); // Kein Mutex/NVS-Zugriff im portMUX.
}

void heater_state_set_modus(bool fest_hz, uint8_t soll_dHz) {
    portENTER_CRITICAL(&s_mux);
    s_state.fest_hz  = fest_hz;
    s_state.soll_dHz = soll_dHz;
    portEXIT_CRITICAL(&s_mux);
}

void heater_state_set_temp_quelle(bool gueltig, const char *name, uint32_t alter_s) {
    portENTER_CRITICAL(&s_mux);
    s_state.temp_gueltig = gueltig;
    s_state.temp_alter_s = alter_s;
    if (name) {
        // strncpy in der Critical Section ist vertretbar: der Name ist auf
        // 23 Zeichen begrenzt, das sind ein paar Dutzend Takte.
        strncpy(s_state.temp_quelle, name, sizeof(s_state.temp_quelle) - 1);
        s_state.temp_quelle[sizeof(s_state.temp_quelle) - 1] = '\0';
    }
    portEXIT_CRITICAL(&s_mux);
}

void heater_state_set_soll_ist(int8_t ist, uint8_t soll) {
    portENTER_CRITICAL(&s_mux);
    s_state.ist_temp  = ist;
    s_state.soll_temp = soll;
    portEXIT_CRITICAL(&s_mux);
}

void heater_state_set_wifi(bool link, int8_t rssi) {
    portENTER_CRITICAL(&s_mux);
    s_state.wifi_link = link;
    s_state.wifi_rssi = rssi;
    portEXIT_CRITICAL(&s_mux);
}

heater_state_t heater_state_snapshot(void) {
    heater_state_t copy;
    portENTER_CRITICAL(&s_mux);
    copy = s_state;
    portEXIT_CRITICAL(&s_mux);
    return copy;
}

void heater_state_set_regler(bool aktiv, int16_t ist_dC) {
    portENTER_CRITICAL(&s_mux);
    s_state.sanft_aktiv = aktiv;
    s_state.ist_dC = ist_dC;
    portEXIT_CRITICAL(&s_mux);
}
verbrauch_t heater_state_verbrauch(void) {
    return tankstand_verbrauch();
}

void heater_state_set_tank(double kg, bool gueltig) {
    // Legacy-Eingang ist MQTT. Die zentrale Quellenpruefung gilt auch fuer
    // retained/ungueltige Nachrichten und haelt Direktmessungen unangetastet.
    tankstand_gewicht(kg, gueltig);
}
tankgewicht_t heater_state_tank(void) {
    const tankstand_t tank = tankstand_get();
    return (tankgewicht_t){ .netto_kg = tank.brutto_kg, .gueltig = tank.waage_frisch, .stand_us = tank.gewicht_us };
}
