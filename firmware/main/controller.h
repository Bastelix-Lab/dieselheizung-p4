// Bus-Master: der P4 spielt den Controller. Sendet zyklisch Controller-Frames
// auf den 25000-Baud-Blue-Wire-Bus, verwirft sein eigenes Echo (Single-Wire)
// und liest die Antwort-Frames der Heizung/des Emulators.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include "automatik.h"

typedef enum {
    CTRL_CMD_START,         // von Hand: laesst den eingestellten Sollwert stehen
    CTRL_CMD_START_PLAN,    // Zeitschaltuhr: laesst den geplanten Sollwert stehen
    CTRL_CMD_STOP,
    CTRL_CMD_SOLL_UP,       // je nach Betriebsart Temperatur, Frequenz oder Ersatzfrequenz
    CTRL_CMD_SOLL_DOWN,
    CTRL_CMD_SOLL_SET,      // mit Wert — siehe controller_post_soll()
    CTRL_CMD_HZ_SET,        // mit Wert — siehe controller_post_hz()
    CTRL_CMD_STOP_PLAN,
    CTRL_CMD_PRIME_ON,
    CTRL_CMD_PRIME_OFF,
    CTRL_CMD_UEBERNAHME,
} controller_cmd_t;

// Grenzen der Soll-Temperatur. Die Heizung nimmt nur 8..35 °C an; genau
// diese Werte sendet jedes Original-Bedienteil in den Bytes 14 und 15.
#define CTRL_SOLL_MIN   8
#define CTRL_SOLL_MAX   35

// Zustand der Verbindung zur Heizung. Ohne frische Antwort wissen wir NICHT,
// was die Heizung gerade tut — der letzte gemeldete RunState kann beliebig
// alt sein, und beim Boot hat es ueberhaupt noch keinen gegeben. Alles, was
// Kraftstoff foerdert (Start, Priming), haengt deshalb an CTRL_BUS_OK.
typedef enum {
    CTRL_BUS_UNBEKANNT = 0,   // seit dem Boot keine einzige Antwort gesehen
    CTRL_BUS_OK,              // Antwort juenger als CONTROLLER_BUS_TIMEOUT_MS
    CTRL_BUS_STILL,           // Antworten bleiben aus (Kabel, Heizung, Stoerung)
} controller_bus_t;

// Ab wann eine Antwort als veraltet gilt. Die Heizung antwortet auf jeden
// Controller-Frame, also alle 300 ms — 2 s sind rund sechs verpasste Frames.
#define CONTROLLER_BUS_TIMEOUT_MS   2000

controller_bus_t controller_bus_state(void);

// Pruefstand-Build (nur mit -DPRUEFSTAND_OHNE_HEIZUNG=1 gebaut): Displayboard
// ohne Heizung auf dem Tisch. Wartung — C6- und Firmware-Update — gilt dort
// als Stillstand, solange seit dem Boot keine einzige Busantwort kam. Starts
// und Vorfuellen bleiben gesperrt, und sobald eine Heizung antwortet, gilt
// wieder die normale Regel. Im normalen Build immer false.
bool controller_pruefstand_ohne_bus(void);

// Startet UART + Bus-Master-Task. Einmal beim Boot aufrufen. false heisst:
// Queue oder Task liessen sich nicht anlegen — dann geht nichts auf den Bus,
// und die Kommando-Funktionen unten lehnen alles ab.
bool controller_start(void);

// Kommando aus dem Web/HA in die Queue legen (non-blocking). true = angenommen.
bool controller_post_cmd(controller_cmd_t cmd);

// Soll-Temperatur direkt setzen (Zeitschaltuhr, Web). Werte ausserhalb
// CTRL_SOLL_MIN..MAX werden abgelehnt.
bool controller_post_soll(uint8_t grad_c);

// Zeitschaltuhr: Sollwert und Start in EINER Nachricht. Getrennt gepostet
// koennte der Sollwert durchgehen und der Start an einer vollen Queue
// scheitern (oder umgekehrt) — die Heizung liefe dann mit dem alten Wert,
// waehrend das Log den geplanten meldet.
bool controller_post_start_plan(uint8_t grad_c);

// Nimmt die Heizung gerade ein START an? Nur im Stillstand — waehrend
// Nachlauf, Abkuehlen oder Betrieb verwirft der Sendepfad das Kommando —
// und nur bei bestaetigt frischer Verbindung (siehe controller_bus_t).
// Display, Webseite und App fragen genau hier, damit der Knopf nicht aktiv
// aussieht und dann nichts tut: Anzeige und Bedienung muessen dieselbe
// Bedingung teilen.
bool controller_start_moeglich(void);

// Pumpenfrequenz im Fest-Hz-Betrieb setzen, in 0,1 Hz. Wird auf die
// eingestellten Pumpengrenzen begrenzt.
bool controller_post_hz(uint8_t dHz);

// Betriebsparameter bewusst an die Heizung uebertragen: fuer ein paar Frames
// wird Startbyte 0x76 gesendet, womit die Heizung sie annimmt und dauerhaft
// speichert. Sonst laeuft alles mit 0x78 und laesst ihr EEPROM in Ruhe.
// Passiert automatisch nach jeder Aenderung — dieser Aufruf ist fuer den
// Fall, dass man es von Hand anstossen will.
bool controller_uebernahme_anstossen(void);
bool controller_uebernahme_laeuft(void);

// Priming (Kraftstoffleitung vorfuellen): setzt Byte 17 des Controller-Frames
// auf 0x5A, solange es laeuft. Nur im bestaetigten Stillstand erlaubt und nach
// CONTROLLER_PRIMING_MAX_S automatisch beendet — die Pumpe foerdert dabei in
// die Brennkammer, ohne dass gezuendet wird. Bleiben die Antworten waehrend
// des Primings aus, bricht es ebenfalls ab.
#define CONTROLLER_PRIMING_MAX_S    30
// false = abgelehnt (Heizung laeuft oder Verbindung nicht bestaetigt frei)
bool controller_set_priming(bool an);
bool controller_priming_aktiv(void);

// --- Bus-Watchdog ueber dem Bus-Master -------------------------------------------
// Der Task-Watchdog der IDF ueberwacht hier nur die Leerlauf-Tasks und meldet
// einen Stillstand als Logzeile — er startet nichts neu (Panic bewusst aus:
// beim Loeschen der Flash-Partition waehrend eines Updates kommt die
// Leerlauf-Task sekundenlang nicht dran, das darf keinen Reset ausloesen).
//
// Haengt aber ausgerechnet der Bus-Master, ist das Geraet gefaehrlich nutzlos:
// Es kann der laufenden Heizung kein STOP mehr schicken, und die Heizung
// laeuft ohne Controller stur weiter. Deshalb schaut ein eigener Bus-Watchdog
// nach, ob der Bus-Master seine Runde noch dreht, und startet das Geraet
// sonst neu — nach dem Neustart steht der Bus binnen Sekunden wieder, und
// den Sollwert holt sich der Controller aus dem NVS zurueck.
#define CONTROLLER_HANG_MS   20000    // ~66 verpasste Runden a 300 ms

// Bus-Watchdog fuer eine Weile stillhalten lassen. Gedacht fuer das Schreiben
// eines Firmware-Updates: dabei steht der Flash-Cache, und dann kommt auch
// der Bus-Master minutenlang nicht dazu, seine Runde zu melden. Ohne diese
// Pause riefe ein Update den Neustart mitten im Schreiben herbei.
void controller_bus_watchdog_pausieren(bool pause);

// Beim Boot einmal abfragen: 0 = der letzte Start kam nicht vom Bus-Watchdog,
// sonst die Zahl der Watchdog-Neustarts in Folge. Der Merker liegt im
// RTC-Speicher, nicht im NVS — die Begruendung steht in controller.c.
uint32_t controller_bus_watchdog_neustarts(void);

// Atomare Wartungsreservierung: nur frisch bestaetigter Stillstand ohne
// ausstehende Befehle. Sperrt Start/Priming bis zum Ende bzw. Neustart.
bool controller_wartung_beginnen(void);
void controller_wartung_beenden(void);
bool controller_wartung_aktiv(void);
// Fuer die OTA-Probe: Task laeuft und hat mindestens drei Frames uebertragen.
bool controller_bereit(void);

// Snapshot ohne neue Task/Timer. Automatikzustand wird im Bus-Master gepflegt.
automatik_status_t controller_automatik_status(void);
