// Gemeinsame Funkvereinbarung zwischen P4-Bedienteil und dem reinen
// Bluetooth-Raumfuehler (nRF52840). Beide Firmwares und der Hosttest
// uebersetzen dieselbe Datei, damit Sender und Empfaenger nie auseinanderlaufen.
// Frei von ESP-IDF, Zephyr und NimBLE.
//
// Hinweg (jede Minute): verschluesseltes BTHome-v2-Advertising, siehe bthome.h.
// Das Advertising ist verbindbar. Will das P4 etwas mitteilen, verbindet es
// sich genau in diesem Moment.
//
// Rueckweg: das P4 schreibt den Zustand der Heizung in die Status-Characteristic.
//
// Kopplung: LE Secure Connections mit Zahlenvergleich. Danach liest das P4 den
// 16-Byte-BTHome-Schluessel. Erst das erste Schreiben des Zustands schliesst
// die Kopplung fuer den Fuehler ab; bricht es vorher ab, verwirft er sie wieder.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// c13262NN-167b-4ac7-b605-bdf94798e43a, niederwertiges Byte zuerst. So
// erwarten es BLE_UUID128_INIT (NimBLE), BT_UUID_DECLARE_128 (Zephyr) und das
// Advertising selbst.
#define FF_UUID(n)  0x3a, 0xe4, 0x98, 0x47, 0xf9, 0xbd, 0x05, 0xb6, \
                    0xc7, 0x4a, 0x7b, 0x16, (n),  0x62, 0x32, 0xc1
#define FF_UUID_DIENST       0x00
#define FF_UUID_SCHLUESSEL   0x01      // lesen: 16 Byte BTHome-Schluessel
#define FF_UUID_STATUS       0x02      // schreiben: ff_status_t, Format unten

#define FF_STATUS_VERSION    2
#define FF_TEXT_MAX          24        // mit Nullbyte; 23 Byte wie RAUMTEMP_NAME_MAX
// Kopf 6 + Name 1..24 + Lauftext 0..23. Passt in einen Schreibvorgang bei MTU 65.
#define FF_STATUS_BYTES_MAX  (6 + (FF_TEXT_MAX - 1) + 1 + (FF_TEXT_MAX - 1))

// Darunter ist die Zelle bald leer, bei LiFePO4 (Ruhe um 3,2 V) wie bei Li-Ion.
// Beide Seiten warnen gleich.
#define FF_AKKU_WARN_MV      3000

typedef struct {
    bool    entkoppeln;             // Fuehler soll diese Bindung vergessen
    bool    zustand_gueltig;        // Bus zur Heizung steht, Werte unten gelten
    bool    an;
    bool    fest_hz;
    bool    regelt;                 // die Heizung regelt nach diesem Fuehler
    int16_t soll_cC;                // Hundertstel Grad
    uint8_t fehler;                 // angezeigter Code, 0 = keiner
    char    name[FF_TEXT_MAX];      // wie der Fuehler an der Heizung heisst
    char    lauftext[FF_TEXT_MAX];  // "Betrieb", "Anheizen" ...
} ff_status_t;

// Liefert die Laenge oder 0, wenn der Puffer nicht reicht. Zu lange Texte
// werden an einer Zeichengrenze gekuerzt.
size_t ff_status_schreiben(const ff_status_t *s, uint8_t *out, size_t max);

// false bei falscher Version, Laenge oder ungueltigem Inhalt; *s bleibt dann
// unveraendert.
bool ff_status_lesen(const uint8_t *d, size_t len, ff_status_t *s);

// Steht die Dienst-UUID im Advertising? So erkennt das P4 einen Fuehler, der
// gekoppelt werden will.
bool ff_adv_will_koppeln(const uint8_t *adv, size_t len);

// "Raumfühler a1b0" aus der Kennung (letzte vier Stellen), wie beim C3.
void ff_werksname(const char *id, char *out, size_t max);
