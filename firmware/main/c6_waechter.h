// Waechter fuer den WLAN-Coprozessor (ESP32-C6 ueber ESP-Hosted/SDIO).
//
// Reine Entscheidungslogik ohne ESP-IDF-Abhaengigkeit, damit sie am PC
// getestet werden kann. wifi.c liefert Beobachtungen (Heartbeat, Ergebnis
// einer Probe-RPC, Transportfehler, Eingriffe des Heimnetz-Watchdogs) und
// fuehrt die verlangte Aktion aus.
//
// Hintergrund (Feldbefund 20.11.2026): Startet der C6 neu oder haengt die
// SDIO-Verbindung, erholt sich ESP-Hosted ohne RESTART_ON_FAILURE nie von
// selbst. Der Host haelt den Transport weiter fuer aktiv, jede esp_wifi_*-
// RPC laeuft nach 5 s ins Leere, und WLAN-Ereignisse kommen keine mehr an,
// weil sie selbst vom C6 stammen. Slave 2.3.0 meldet seinen eigenen
// Neustart nicht einmal (ESPInit-Ereignis dort auskommentiert).
//
// Haeufigster belegter Ausloeser mit 2.12.11 (19./20.12.2026): Der P4 hielt
// den gueltigen Zaehlerstand 0xFFFFF fuer einen Busfehler, siehe
// compat/patch_esp_hosted_sdio.py. Der Waechter bleibt fuer den Rest.
//
// Erholung: ein gewoehnlicher P4-Neustart. Er setzt die SDMMC-Einheit des P4
// zurueck (IDF 5.5, esp_restart) und beim Hochfahren den C6 ueber EN. Ein
// Neuaufbau von ESP-Hosted im laufenden Betrieb waere schonender, ist aber in
// Host 2.12.11 nicht sicher (NULL-Zugriff im Deinit bei gefuellter
// Sendewarteschlange, nie freigegebener DMA-Pool, Verbindungszaehler, der
// nach dem ersten Fehlschlag jeden weiteren Versuch scheitern laesst).
//
// Der Neustart kommt NUR bei bestaetigtem Stillstand der Heizung und
// hoechstens C6W_P4_NEUSTARTS_MAX-mal in Folge. Heizt sie, bleibt das WLAN
// bis zum naechsten Stillstand weg; Bus, Regelung und Display laufen weiter.
#pragma once

#include <stdbool.h>
#include <stdint.h>

// Heartbeat-Intervall, das beim C6 bestellt wird (Slave 2.3.0: 10..3600 s).
#define C6W_HEARTBEAT_S          10
// So lange ohne Lebenszeichen (Heartbeat oder erfolgreiche Probe), bevor der
// Waechter selbst nachfragt.
#define C6W_STILLE_MS            30000
// Abstand der Nachfragen, solange es still bleibt. Jede kann bis 5 s dauern.
#define C6W_PROBE_PAUSE_MS       10000
// So viele erfolglose Nachfragen in Folge gelten als Ausfall.
#define C6W_PROBE_FEHLER_MAX     3
// So viele RPCs in Folge mit Transportfehler (Timeout, Sendefehler) gelten
// als Ausfall — auch wenn noch Heartbeats ankommen: die beweisen nur den
// Empfangsweg, nicht den Sendeweg zum C6.
#define C6W_RPC_FEHLER_MAX       3
// So viele Eingriffe des Heimnetz-Watchdogs (trennen + neu verbinden) ohne
// zwischenzeitliche Router-Antwort, bevor der C6 als haengend gilt. Ein
// abgeschalteter Router fuehrt nicht hierher: dann meldet der C6 die
// Trennung, und wifi.c faellt in den Hotspot zurueck.
#define C6W_STA_EINGRIFFE_MAX    3
// Obergrenze fuer P4-Neustarts wegen des C6 ohne zwischenzeitlich gesunde
// Verbindung. Danach bleibt das Geraet ohne WLAN, statt in Schleife zu booten.
#define C6W_P4_NEUSTARTS_MAX     3
// Nach so langer gesunder Verbindung (C6 lebt, kein Watchdog-Eingriff) gilt
// eine Ausfallserie als beendet.
#define C6W_GESUND_MS            (30LL * 60 * 1000)

typedef enum {
    C6W_NICHTS = 0,
    C6W_PROBE,          // eine billige RPC absetzen und Ergebnis melden
    C6W_P4_NEUSTART,    // nur im Stillstand
} c6w_aktion_t;

typedef enum {
    C6W_GRUND_KEINER = 0,
    C6W_GRUND_STILLE,        // weder Heartbeat noch RPC-Antwort
    C6W_GRUND_TRANSPORT,     // ESP_HOSTED_EVENT_TRANSPORT_FAILURE / Aufbau gescheitert
    C6W_GRUND_C6_NEUSTART,   // C6 hat sich neu gestartet und alles vergessen
    C6W_GRUND_HEIMNETZ,      // Watchdog-Neuverbindungen ohne Wirkung
    C6W_GRUND_ANZAHL
} c6w_grund_t;

typedef struct {
    int64_t  lebenszeichen_ms;     // letzter Heartbeat oder Probe-Erfolg
    int64_t  probe_ab_ms;
    int64_t  gesund_seit_ms;       // 0 = aktuell keine gesunde Phase
    unsigned probe_fehler;
    unsigned rpc_fehler;
    unsigned sta_eingriffe;
    unsigned p4_neustarts;         // aus dem RTC-Speicher, in Folge; nach
                                   // C6W_GESUND_MS gesunder Verbindung 0
    c6w_grund_t ausloeser;         // offener Grund, bis neu gestartet wird
    bool     heartbeat_gesehen;
    bool     probe_laeuft;
} c6_waechter_t;

void c6w_init(c6_waechter_t *w, int64_t jetzt_ms, unsigned p4_neustarts);

// Beobachtungen
void c6w_lebenszeichen(c6_waechter_t *w, int64_t jetzt_ms, bool heartbeat);
void c6w_probe_ergebnis(c6_waechter_t *w, int64_t jetzt_ms, bool ok);
// Probe konnte nicht laufen (Scan/Update haelt die Sperre): spaeter erneut.
void c6w_probe_verschoben(c6_waechter_t *w, int64_t jetzt_ms);
// Ergebnis einer gewoehnlichen RPC. transport_ok = Antwort kam an, egal ob
// der C6 inhaltlich einen Fehler meldet (z. B. "nicht verbunden").
void c6w_rpc(c6_waechter_t *w, bool transport_ok);
void c6w_transportfehler(c6_waechter_t *w);
void c6w_c6_neustart(c6_waechter_t *w);
void c6w_sta_eingriff(c6_waechter_t *w);    // Heimnetz-Watchdog hat getrennt
void c6w_sta_gesund(c6_waechter_t *w);      // Router hat geantwortet

// Was ist jetzt zu tun? heizung_steht = bestaetigter Stillstand. Bei
// C6W_P4_NEUSTART reserviert wifi.c vor dem Neustart die Wartung; gelingt
// das nicht, wird nicht neu gestartet und im naechsten Takt neu entschieden.
c6w_aktion_t c6w_entscheiden(c6_waechter_t *w, int64_t jetzt_ms, bool heizung_steht);

// Neustart-Grenze erreicht: Ausfall steht, wird aber nicht mehr behoben.
bool c6w_aufgegeben(const c6_waechter_t *w);

const char *c6w_grund_text(c6w_grund_t g);
