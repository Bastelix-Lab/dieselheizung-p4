// WLAN ueber den ESP32-C6 (esp_wifi_remote / ESP-Hosted, SDIO).
// Non-fatal: schlaegt der Aufbau fehl, laeuft der Rest der Firmware weiter.
//
// Zwei Betriebslagen:
//   STA — verbindet mit dem im NVS gespeicherten Netz (settings_get_wifi)
//   AP  — eigener Hotspot mit Captive Portal zum Einrichten
// Gewechselt wird nach AP, wenn kein Netz gespeichert ist, die Betriebsart
// auf Hotspot steht, oder die Verbindung wiederholt scheitert.
//
// Der eigene AP laeuft in BEIDEN Lagen — der Raumfuehler haengt dauerhaft an
// ihm, statt sich ins Heimnetz einbuchen zu muessen. Unterschieden wird nur
// die Sichtbarkeit: in der Lage AP steht die SSID in den Netzwerklisten (dort
// soll ein Mensch das Geraet finden), in der Lage STA bleibt sie verborgen.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#define WIFI_SCAN_MAX   16      // so viele Netze meldet der Scan hoechstens

typedef struct {
    char    ssid[33];
    int8_t  rssi;
    bool    offen;              // true = ohne Passwort
} wifi_scan_eintrag_t;

void wifi_start(void);

// Firmware-Upload und STA-Neuverbindung schliessen sich gegenseitig aus.
bool wifi_ota_sperren(void);
void wifi_ota_freigeben(void);

// Ist der Hotspot die BETRIEBSLAGE? (Die Webseite blendet danach den
// Einrichtungsabschnitt anders ein, und das Captive Portal haengt daran.)
// Nicht zu verwechseln mit "laeuft ein AP" — der laeuft im Heimnetz-Betrieb
// ebenfalls, nur versteckt und ohne Portal.
bool wifi_ist_hotspot(void);

// Zugangsdaten des eigenen Hotspots, damit Webseite und Display sie anzeigen
// koennen statt sie doppelt fest einzutragen. Zeiger auf konstante Strings.
void wifi_ap_zugang(const char **ssid, const char **passwort);

// Umgebung absuchen. Blockiert bis zu ~3 s, deshalb nur aus einem
// Webserver-Handler heraus aufrufen, nie aus einem Zeitgeber.
// *anzahl ist beim Aufruf die Kapazitaet von liste, danach der Fuellstand.
esp_err_t wifi_scan(wifi_scan_eintrag_t *liste, uint16_t *anzahl);

// Zustand des C6-Waechters fuer Webseite und Diagnose (siehe c6_waechter.h).
typedef struct {
    bool        heartbeat;      // C6 schickt seit dem Boot Heartbeats
    bool        stoerung;       // Ausfall erkannt, Neustart im Stillstand steht an
    uint32_t    still_s;        // Sekunden seit dem letzten Lebenszeichen
    unsigned    p4_neustarts;   // in Folge wegen des C6
    const char *stoerung_grund; // Grund der offenen Stoerung, sonst "-"
    const char *letzter_grund;  // Grund des letzten P4-Neustarts der Serie, sonst "-"
} wifi_c6_diagnose_t;
void wifi_c6_diagnose(wifi_c6_diagnose_t *d);
