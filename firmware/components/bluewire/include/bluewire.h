// =====================================================================
// bluewire — Protokoll-Kern der chinesischen Diesel-Standheizung
//
// Portiert aus esphome/heizung-emulator.yaml (am 15.07.2026 live gegen das
// Original-Display verifiziert). Reines C, keine ESP-IDF-Abhaengigkeit,
// damit der Kern auch host-seitig testbar bleibt.
//
// Bus: "Blue Wire", 25000 Baud, half-duplex, 24-Byte-Frames.
//   Controller -> Heizung : Startbyte 0x76 (LCD) / 0x78 (Drehknopf), [1]=0x16
//   Heizung -> Controller : Startbyte 0x76, [1]=0x16
//   CRC-16/MODBUS ueber Bytes 0..21, Byte 22 = MSB, Byte 23 = LSB.
// =====================================================================
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BLUEWIRE_FRAME_LEN     24
#define BLUEWIRE_BAUD          25000

// Byte 0 (Startbyte) — unterscheidet den Controller-TYP, nicht die Richtung.
#define BLUEWIRE_START_LCD     0x76   // LCD-Bedienteil (unser Fall)
#define BLUEWIRE_START_ROTARY  0x78   // Drehknopf-Bedienteil
#define BLUEWIRE_MARK          0x16   // Byte 1, immer

// Byte 2 im Controller-Frame = Kommando
#define BLUEWIRE_CMD_START     0xA0
#define BLUEWIRE_CMD_STOP      0x05
#define BLUEWIRE_CMD_IDLE      0x00

// Byte 17 im Controller-Frame = 0x5A waehrend des Priming (Pumpen-Vorfuellen)
#define BLUEWIRE_PRIME_FLAG    0x5A

// Byte 13 — Betriebsart. 0xCD ist das Einerkomplement von 0x32.
// Im Fest-Hz-Betrieb sendet das Bedienteil Byte 3 (gemessene Temperatur)
// als 0; Byte 4 fuehrt weiter den Sollwert und waehlt darueber die
// Pumpenfrequenz. (Die Doku schreibt "Byte 4", zaehlt dort aber ab 1 —
// die mitgeschnittenen Frames im Selbsttest belegen Byte 3.)
#define BLUEWIRE_MODE_THERMOSTAT 0x32
#define BLUEWIRE_MODE_FIXED_HZ   0xCD

// Bytes 14/15 — Grenzen der einstellbaren Solltemperatur. Laut Ray Jones
// senden alle Original-Bedienteile hier konstant 8 °C und 35 °C; die Werte
// gehen ausserdem in die Fest-Hz-Formel der Heizung ein (Rx-Byte 19).
#define BLUEWIRE_TEMP_MIN_C      8
#define BLUEWIRE_TEMP_MAX_C      35

// Bytes 18/19 — Bedeutung unbekannt, aber nicht beliebig: alte Bedienteile
// (Rotary, alte LCD) senden konstant 0x012C, die neue LCD-Generation 0xEB47
// (an einer schwarzen Icon-LCD live bestaetigt, deckt sich mit
// Ray Jones' "new blue LCD"). Wir ersetzen ein neues Bedienteil und senden
// dessen Kennung.
#define BLUEWIRE_ID_18_19_ALT    0x012C
#define BLUEWIRE_ID_18_19_NEU    0xEB47
#define BLUEWIRE_UNKNOWN_18_19   BLUEWIRE_ID_18_19_NEU

// Bytes 20/21 — Hoehe in Metern. Bedienteile ohne Barometer senden konstant
// 3500; nur das blaue LCD mit BMP180 misst wirklich.
#define BLUEWIRE_ALTITUDE_DEFAULT 3500

// RunState (Byte 2 im Antwort-Frame). Werte laut Protokolldoku; 3 und 6
// hat der Emulator nie erzeugt, an einer echten Heizung treten sie auf.
typedef enum {
    BLUEWIRE_RS_OFF      = 0,   // Aus / Standby
    BLUEWIRE_RS_START    = 1,   // Start quittiert
    BLUEWIRE_RS_GLOW     = 2,   // Vorgluehen
    BLUEWIRE_RS_RETRY    = 3,   // Zuendung fehlgeschlagen, Pause vor neuem Versuch
    BLUEWIRE_RS_IGNITE   = 4,   // Zuendung / Aufheizen
    BLUEWIRE_RS_RUN      = 5,   // Laeuft (geregelt)
    BLUEWIRE_RS_STOPACK  = 6,   // Stop quittiert
    BLUEWIRE_RS_AFTERGLOW= 7,   // Nachlauf-Gluehen
    BLUEWIRE_RS_COOLDOWN = 8,   // Abkuehlen
} bluewire_runstate_t;

// ---- CRC-16/MODBUS -------------------------------------------------
// Exakt die im Emulator bewaehrte Implementierung (Poly 0xA001, init 0xFFFF).
uint16_t bluewire_crc16(const uint8_t *data, size_t len);

// Prueft die CRC eines vollstaendigen 24-Byte-Frames (Bytes 22/23 = MSB/LSB).
bool bluewire_crc_ok(const uint8_t frame[BLUEWIRE_FRAME_LEN]);

// Setzt Bytes 22/23 eines 24-Byte-Frames auf die berechnete CRC.
void bluewire_set_crc(uint8_t frame[BLUEWIRE_FRAME_LEN]);

// Grober Frame-Anfang-Check (Startbyte + Mark), ohne CRC.
bool bluewire_looks_like_frame(const uint8_t *buf);

// ---- Controller-Frame (Bedienteil -> Heizung) ----------------------
//
// ALLE 22 Nutzbytes muessen belegt werden. Die Heizung uebernimmt bei
// Startbyte 0x76 die Bytes 5..11 in ihr EEPROM — was hier fehlt, wird als
// Null uebernommen und bleibt dort stehen. Ein Frame, den nie ein
// Original-Bedienteil so gesendet haette, gehoert nicht auf den Bus.
typedef struct {
    uint8_t  start;        // 0x76 / 0x78
    uint8_t  cmd;          // Byte 2
    uint8_t  ist_temp;     // Byte 3, °C
    uint8_t  soll_temp;    // Byte 4, °C
    uint8_t  min_pump_dHz; // Byte 5, 0,1 Hz
    uint8_t  max_pump_dHz; // Byte 6, 0,1 Hz
    uint16_t min_fan_rpm;  // Bytes 7/8
    uint16_t max_fan_rpm;  // Bytes 9/10
    uint8_t  voltage_dV;   // Byte 11, 0,1 V — 120 = 12 V, 240 = 24 V
    uint8_t  fan_sensor;   // Byte 12, 1 oder 2 (SN-1 / SN-2)
    uint8_t  mode;         // Byte 13, 0x32 Thermostat / 0xCD Fest-Hz
    uint8_t  temp_min_C;   // Byte 14, konstant 8
    uint8_t  temp_max_C;   // Byte 15, konstant 35
    uint8_t  glow_power;   // Byte 16, PF 1..6
    bool     priming;      // Byte 17 == 0x5A
    uint16_t unbekannt;    // Bytes 18/19, Konstante des Bedienteils
    uint16_t altitude_m;   // Bytes 20/21, Hoehe in Metern
} bluewire_ctrl_t;

// Fuellt ein Controller-Struct mit den Konstanten, die jedes Original-
// Bedienteil sendet (Modus Thermostat, 8/35 °C, PF-5, SN-1, 12 V, Hoehe
// 3500). Danach nur noch die geraetespezifischen Werte ueberschreiben —
// so bleibt kein Byte versehentlich null.
void bluewire_ctrl_defaults(bluewire_ctrl_t *out);

// Dekodiert einen (als gueltig geprueften) Controller-Frame.
void bluewire_decode_ctrl(const uint8_t frame[BLUEWIRE_FRAME_LEN], bluewire_ctrl_t *out);

// Baut aus einem Controller-Struct einen kompletten 24-Byte-Frame inkl. CRC.
// Das ist der Sende-Pfad, wenn der ESP32 spaeter Ersatz-Controller wird.
void bluewire_build_ctrl(const bluewire_ctrl_t *in, uint8_t frame[BLUEWIRE_FRAME_LEN]);

// Plausibilitaetspruefung vor dem Senden. NULL = in Ordnung, sonst der
// Grund im Klartext. Aufrufen, BEVOR ein Frame auf den Bus geht: bei
// Startbyte 0x76 uebernimmt die Heizung Teile davon dauerhaft ins EEPROM.
const char *bluewire_ctrl_pruefen(const bluewire_ctrl_t *in);

// ---- Antwort-Frame (Heizung -> Bedienteil) -------------------------
typedef struct {
    uint8_t  run_state;      // Byte 2
    bool     on;             // Byte 3
    uint16_t voltage_dV;     // Bytes 4/5,   0,1 V
    uint16_t fan_rpm;        // Bytes 6/7
    uint16_t fan_voltage_dV; // Bytes 8/9,   0,1 V
    uint16_t hx_temp_C;      // Bytes 10/11, Waermetauscher °C
    uint16_t glow_voltage_dV;// Bytes 12/13, 0,1 V
    uint16_t glow_current_cA;// Bytes 14/15, 10 mA (0,01 A)
    uint8_t  pump_dHz;       // Byte 16, 0,1 Hz — tatsaechliche Foerderrate
    uint8_t  error;          // Byte 17
    uint8_t  fixed_dHz;      // Byte 19, 0,1 Hz — Sollwert im Fest-Hz-Betrieb
} bluewire_resp_t;

// Rechnet den Sollwert des Fest-Hz-Betriebs um. Gesendet wird er NICHT als
// Frequenz, sondern als Wert auf der Temperaturskala 8..35 °C (Byte 4) —
// die Heizung bildet ihn auf Pmin..Pmax ab und meldet das Ergebnis in
// Rx-Byte 19 zurueck. Diese beiden Funktionen bilden das nach, damit die
// Bedienung in Hertz erfolgen kann.
uint8_t bluewire_hz_zu_sollbyte(uint8_t dHz, uint8_t min_dHz, uint8_t max_dHz);
uint8_t bluewire_sollbyte_zu_hz(uint8_t sollbyte, uint8_t min_dHz, uint8_t max_dHz);

// Dekodiert einen (als gueltig geprueften) Antwort-Frame der Heizung.
void bluewire_decode_resp(const uint8_t frame[BLUEWIRE_FRAME_LEN], bluewire_resp_t *out);

// ---- Fehlercode (Rx-Byte 17) ---------------------------------------
// Das Byte ist gegenueber dem, was ein Original-Bedienteil anzeigt, um 1
// versetzt, und die unteren beiden Werte sind BEIDE kein Fehler:
//   0 = kein Fehler, Heizung steht
//   1 = kein Fehler, Heizung ist gestartet
//   ab 2 = Fehler, angezeigt wird der Wert minus 1 (5 -> E-04)
// Weil der Tischtest-Emulator dort immer 0 sendet, faellt eine falsche
// Auswertung erst an der echten Heizung auf: sie meldet im Betrieb 1, und
// wer schon das fuer einen Fehler haelt, hat ab der ersten Minute Alarm.
// Deshalb rechnet das hier genau einmal und nicht in jeder Oberflaeche.

// Angezeigter Fehlercode: 0 = kein Fehler, sonst die Zahl hinter dem "E-".
uint8_t bluewire_fehler_code(uint8_t byte17);

// Klartext zum Fehlercode, "" wenn keiner anliegt. Immer gueltiger Zeiger.
const char *bluewire_fehler_text(uint8_t byte17);

// Klartext-Name eines RunState (fuer Logs / spaeter HA).
const char *bluewire_runstate_name(uint8_t rs);

#ifdef __cplusplus
}
#endif
