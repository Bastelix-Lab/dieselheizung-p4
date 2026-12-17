// Die paar HCI-Befehle, die der Raumfuehler zum Senden eines Advertisings
// braucht — direkt an den Bluetooth-Controller des C3, ohne Host-Stack.
//
// Ein Host-Stack (NimBLE/Bluedroid) kann viel mehr, als ein reiner Sender
// braucht, und kostet bei jedem Aufwachen Startzeit und Flash. Fuer "Paket
// einstellen, kurz senden, aus" genuegen fuenf Befehle. Die Bausteine hier
// sind reine Byte-Arbeit ohne ESP-IDF und deshalb im Hosttest pruefbar.
//
// Format (Bluetooth Core, Vol 4 Part A, H4): Befehl = 0x01, Opcode (LE),
// Parameterlaenge, Parameter. Antwort "Command Complete" = 0x04, 0x0E,
// Laenge, Anzahl, Opcode (LE), Status, Rueckgabewerte.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HCI_OP_RESET            0x0C03
#define HCI_OP_BDADDR_LESEN     0x1009
#define HCI_OP_ADV_PARAMETER    0x2006
#define HCI_OP_ADV_DATEN        0x2008
#define HCI_OP_ADV_EIN          0x200A

#define HCI_PUFFER_MAX          36      // groesster Befehl: Advertising-Daten
#define HCI_ADV_NICHT_VERBINDBAR 0x03   // ADV_NONCONN_IND

size_t hci_reset(uint8_t *b);
size_t hci_bdaddr_lesen(uint8_t *b);
// Intervall in 0,625-ms-Einheiten, nicht verbindbar, oeffentliche Adresse,
// alle drei Kanaele, kein Filter.
size_t hci_adv_parameter(uint8_t *b, uint16_t intervall);
// len <= 31; der Rest des 31-Byte-Felds wird mit Nullen gefuellt.
size_t hci_adv_daten(uint8_t *b, const uint8_t *daten, uint8_t len);
size_t hci_adv_ein(uint8_t *b, bool ein);

// Wertet ein Ereignis aus. true nur fuer "Command Complete"; dann sind
// Opcode, Status und die Rueckgabewerte (ohne Status) gesetzt.
bool hci_befehl_fertig(const uint8_t *ereignis, size_t len, uint16_t *opcode,
                       uint8_t *status, const uint8_t **rueckgabe, size_t *rueck_len);
