// BTHome v2, verschluesselt — das Funkformat zwischen Raumfuehler und Heizung.
//
// Der Raumfuehler sendet seine Messwerte als BLE-Advertising statt ueber eine
// WLAN-Verbindung. Ein solches Paket ist in Millisekunden draussen; der
// WLAN-Weg brauchte je Meldung mehrere Sekunden Funkzeit, und genau die
// leerte den Akku.
//
// Format: BTHome v2 (https://bthome.io), ein offener Standard. Home Assistant
// kann die Pakete mit dem Schluessel ebenfalls lesen. Verschluesselt wird
// mit AES-CCM (16-Byte-Schluessel, 4-Byte-MIC); die 13-Byte-Nonce besteht
// aus BLE-Adresse, UUID 0xFCD2, Geraeteinfo-Byte und einem 4-Byte-Zaehler.
//
// Warum ueberhaupt verschluesseln? Advertising kann jeder in Funkreichweite
// senden. Ohne Schluessel liesse sich der Heizung eine beliebige
// Raumtemperatur unterschieben. MIC und streng steigender Zaehler schliessen
// gefaelschte und wiederholte Pakete aus.
//
// Die Datei ist bewusst frei von ESP-IDF-Abhaengigkeiten (nur mbedtls), damit
// beide Firmwares sie benutzen und der Hosttest sie direkt uebersetzt.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BTHOME_UUID16            0xFCD2
#define BTHOME_SCHLUESSEL_LEN    16
#define BTHOME_MAC_LEN           6
// Geraeteinfo: Version 2 (Bits 5..7) und "verschluesselt" (Bit 0).
#define BTHOME_INFO_VERSCHLUESSELT  0x41
// Groesster Inhalt eines Legacy-Advertisings.
#define BTHOME_ADV_MAX           31

// Messwerte. Nur gesetzte Felder (..._ok) werden gesendet bzw. wurden empfangen.
typedef struct {
    bool     temp_ok;
    int16_t  temp_cC;        // Hundertstel Grad Celsius (Objekt 0x02)
    bool     feuchte_ok;
    uint16_t feuchte_cP;     // Hundertstel Prozent (Objekt 0x03)
    bool     spannung_ok;
    uint16_t spannung_mV;    // Millivolt (Objekt 0x0C)
} bthome_werte_t;

// Baut das komplette Advertising (Flags + Service Data) fuer den Sender.
// mac in Anzeige-Reihenfolge (erstes Byte = erstes Byte von "aa:bb:...").
// Liefert die Laenge oder 0, wenn etwas nicht passt (Puffer, Krypto).
size_t bthome_adv_bauen(uint8_t *out, size_t max,
                        const uint8_t mac[BTHOME_MAC_LEN],
                        const uint8_t schluessel[BTHOME_SCHLUESSEL_LEN],
                        uint32_t zaehler, const bthome_werte_t *werte);

typedef enum {
    BTHOME_OK = 0,
    BTHOME_KEIN_BTHOME,       // kein Service-Data-Feld mit 0xFCD2
    BTHOME_FORMAT,            // kaputte AD-Struktur, zu kurz, falsche Version
    BTHOME_UNVERSCHLUESSELT,  // unverschluesselt: wird nie angenommen
    BTHOME_MIC,               // Schluessel falsch oder Paket veraendert
    BTHOME_OBJEKT,            // unbekanntes oder abgeschnittenes Messobjekt
} bthome_ergebnis_t;

// Liest ein empfangenes Advertising. mac wie oben in Anzeige-Reihenfolge.
// Bei BTHOME_OK sind *zaehler und *werte gesetzt, sonst unveraendert.
bthome_ergebnis_t bthome_adv_lesen(const uint8_t *adv, size_t len,
                                   const uint8_t mac[BTHOME_MAC_LEN],
                                   const uint8_t schluessel[BTHOME_SCHLUESSEL_LEN],
                                   uint32_t *zaehler, bthome_werte_t *werte);

const char *bthome_ergebnis_text(bthome_ergebnis_t e);

// --- Zaehlerfolge je Sender ---------------------------------------------
// Ein Sender schickt jede Meldung mehrfach (mehrere Advertising-Ereignisse
// mit demselben Zaehler), damit der Empfaenger sie sicher erwischt. Neue
// Meldungen haben einen hoeheren Zaehler. Nach einem Kaltstart springt der
// Sender um seine NVS-Reserve nach vorn; das ist kein Paketverlust.
#define BTHOME_SPRUNG_AB   100

typedef struct {
    bool     hat;
    uint32_t letzter;
    uint32_t meldungen;     // neue Zaehlerstaende
    uint32_t kopien;        // Wiederholungen desselben Zaehlers
    uint32_t verpasst;      // Luecken kleiner BTHOME_SPRUNG_AB
    uint32_t spruenge;      // groessere Spruenge (Kaltstart des Senders)
    uint32_t veraltet;      // kleinere Zaehler: Wiederholung/Angriff, verworfen
} bthome_folge_t;

typedef enum { BTHOME_FOLGE_NEU, BTHOME_FOLGE_KOPIE, BTHOME_FOLGE_VERALTET } bthome_folge_ergebnis_t;

bthome_folge_ergebnis_t bthome_folge_pruefen(bthome_folge_t *f, uint32_t zaehler);

// --- Hex-Hilfen fuer die Anmeldung ueber HTTP ------------------------------
// Liest genau 2*n Hexziffern (Gross/klein, ohne Trenner). false bei allem anderen.
bool bthome_hex_lesen(const char *text, uint8_t *out, size_t n);
// Schreibt 2*n Kleinbuchstaben-Hexziffern plus Nullbyte; max >= 2*n+1.
bool bthome_hex_schreiben(const uint8_t *daten, size_t n, char *out, size_t max);
