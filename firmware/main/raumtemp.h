// Raumtemperatur — die Regelgroesse des Thermostatbetriebs.
//
// Der Wert geht als Byte 3 des Controller-Frames an die Heizung und bestimmt
// damit unmittelbar die Verbrennung. Er darf deshalb nie geraten und nie
// veraltet sein. Dieses Modul nimmt Werte aus beliebigen Quellen entgegen
// und entscheidet, welcher gerade gilt:
//
//   1. Externer Wert   — Raumfuehler irgendwo in der Wohnung. Wie er
//                        hereinkommt, ist egal: HTTP-Aufruf, spaeter MQTT
//                        oder BLE vom eigenen Raumthermostat. Wer ihn
//                        schickt, gibt seinen Namen mit an, damit die
//                        Oberflaeche zeigen kann, woher der Wert stammt.
//   2. Lokaler Sensor  — SHT40 im Gehaeuse. Rueckfallebene: er sitzt neben
//                        Rechner und Display und misst deren Abwaerme mit,
//                        deshalb der einstellbare Korrekturwert.
//   3. Nichts Gueltiges — dann wird NICHT geraten. Der Thermostatbetrieb
//                        faellt aus, bis wieder ein Wert da ist.
//
// Ein Wert gilt nur, solange er frisch ist. Bleibt die Quelle weg (WLAN
// gestoert, Fuehler ohne Strom), rutscht die Auswahl automatisch eine Stufe
// tiefer, statt mit einer eingefrorenen Zahl weiterzuregeln.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

// Solange gilt ein gemeldeter Wert als brauchbar. Bewusst grosszuegig:
// viele Fuehler melden nur bei Aenderung oder alle paar Minuten.
#define RAUMTEMP_EXTERN_MAX_ALTER_S   600      // 10 Minuten
#define RAUMTEMP_LOKAL_MAX_ALTER_S     60

// Plausibler Bereich. Alles ausserhalb ist ein Messfehler, kein Raum.
#define RAUMTEMP_MIN_C   (-40)
#define RAUMTEMP_MAX_C    60

typedef enum {
    RAUMTEMP_QUELLE_KEINE = 0,
    RAUMTEMP_QUELLE_EXTERN,
    RAUMTEMP_QUELLE_LOKAL,
} raumtemp_quelle_t;

typedef struct {
    raumtemp_quelle_t quelle;
    int16_t  grad_dC;         // korrigierte Zehntelgrade fuer sanfte Regelung
    int8_t   grad_c;          // gueltig nur bei quelle != KEINE
    uint32_t alter_s;         // wie lange der Wert schon steht
    char     name[24];        // wer ihn geliefert hat ("Wohnzimmer", "SHT40")
} raumtemp_stand_t;

void raumtemp_init(void);

// Sucht den Fuehler im Geraet am I2C-Bus und startet den Mess-Task. Getrennt
// von raumtemp_init(), weil der Bus zu dem Zeitpunkt schon stehen muss.
// Ohne Fuehler passiert nichts weiter — es wird nur alle halbe Minute
// nachgeschaut, ob doch einer gesteckt wurde.
void raumtemp_lokal_start(void);

// --- Externe Fuehler ---------------------------------------------------------
// Es koennen mehrere melden (zwei Raumfuehler, oder ein Fuehler und ein
// MQTT-Topic). Geregelt wird aber immer nur nach EINEM — sonst ueberschrieben
// sie sich gegenseitig und die Heizung regelte im Meldetakt abwechselnd auf
// verschiedene Raeume. Welcher das ist, steht als Name in den Einstellungen;
// die uebrigen werden weiter angenommen und angezeigt, gehen aber nicht in die
// Regelung ein. Ein Mittelwert waere keine Loesung: der Durchschnitt aus
// Wohn- und Schlafzimmer beschreibt keinen Raum, in dem jemand sitzt.

#define RAUMTEMP_NAME_MAX     24
#define RAUMTEMP_ID_MAX       20
#define RAUMTEMP_FUEHLER_MAX   4      // so viele merkt sich die Anzeige

// Auseinandergehalten werden die Melder ueber ihre ID, nicht ueber den Namen.
// Der Name ist Anzeige und darf sich jederzeit aendern; als Schluessel waere
// er untauglich: Zwei fabrikneue Fuehler heissen gleich (und gaelten dann als
// derselbe), und ein Umbenennen liesse den eingestellten Regelfuehler
// verschwinden. Als ID eignet sich alles Bestaendige — empfohlen ist die
// MAC-Adresse des Fuehlers, die hat er ohne Einrichtung.
typedef struct {
    char     id[RAUMTEMP_ID_MAX];
    char     name[RAUMTEMP_NAME_MAX];
    int8_t   grad_c;                  // bereits korrigiert (siehe unten)
    uint32_t alter_s;
    bool     regelt;                  // dieser ist der Regelfuehler
    int16_t  korrektur_dK;            // eingestellte Korrektur, 0 = keine
} raumtemp_fuehler_t;

// Externen Wert melden. name und id duerfen NULL sein; ohne id dient der Name
// als Ersatzschluessel, damit einfache Melder (Skript, MQTT-Topic) weiter
// funktionieren. Liefert false, wenn der Wert ausserhalb des plausiblen
// Bereichs liegt — dann bleibt der alte stehen. Ob der Wert regelt,
// entscheidet der eingestellte Regelfuehler; gemerkt (und angezeigt) wird er
// in jedem Fall.
bool raumtemp_extern_melden(float grad_c, const char *name, const char *id);

// ID des Regelfuehlers. Leer = noch keiner festgelegt; dann lernt sich der
// naechste Melder selbst an, damit ein einzelner Fuehler ohne Einrichtung
// funktioniert.
void raumtemp_regelfuehler(char *id, size_t len);

// Regelfuehler festlegen (ID). Leer oder NULL setzt zurueck auf
// "der naechste, der sich meldet".
void raumtemp_regelfuehler_setzen(const char *id);

// Zuletzt gesehene Fuehler fuer Anzeige und Auswahl. Rueckgabe: Anzahl.
size_t raumtemp_fuehler_liste(raumtemp_fuehler_t *liste, size_t max);

// Entfernten Fuehler aus dieser Liste streichen. Meldet er sich wieder, steht
// er wieder darin.
void raumtemp_fuehler_vergessen(const char *id);

// --- Korrektur -------------------------------------------------------------
// Jeder Fuehler misst ein wenig daneben, und wo er haengt, entscheidet mit:
// ueber der Heizung ist es waermer als in Kopfhoehe. Die Korrektur wird vom
// gemeldeten Wert ABGEZOGEN, in 0,1 K, begrenzt auf +/-10 K.
//
// Sie sitzt bewusst hier in der Heizung und nicht im Fuehler. Der Fuehler
// haengt an einem versteckten AP; wer ihn kalibrieren wollte, muesste sich
// erst mit ihm verbinden — und zwar genau dann, wenn mehrere gleich aussehende
// Fuehler herumliegen. An der Heizung steht der Wert dagegen neben der Liste,
// in der man ihn ohnehin vergleicht, und wirkt sofort statt erst bei der
// naechsten Meldung.
//
// Grenze: RAUMTEMP_KORREKTUR_MAX Fuehler koennen gleichzeitig eine Korrektur
// haben. Eine Korrektur von 0 gibt den Platz wieder frei.
#define RAUMTEMP_KORREKTUR_MAX  RAUMTEMP_FUEHLER_MAX
#define RAUMTEMP_KORREKTUR_DK   100     // +/-10,0 K

// Wert des lokalen Sensors melden (SHT40-Task, sobald es ihn gibt).
bool raumtemp_lokal_melden(float grad_c);

// Hat der Sensor im Geraet je einen Wert geliefert? Die Oberflaeche bietet
// seine Korrektur sonst gar nicht erst an — auf Geraeten ohne SHT40 waere
// eine Einstellung fuer einen Sensor, den es nicht gibt, nur verwirrend.
bool raumtemp_lokal_vorhanden(void);

// Korrekturwert fuer den lokalen Sensor in 0,1 K, wird abgezogen. Gleicht
// die Eigenwaerme des Gehaeuses aus.
void  raumtemp_offset_setzen(int16_t offset_dK);
int16_t raumtemp_offset(void);

// Dasselbe je externem Fuehler, ueber seine ID. Setzen liefert false, wenn
// alle Plaetze belegt sind und dieser Fuehler noch keinen hat.
bool    raumtemp_korrektur_setzen(const char *id, int16_t offset_dK);
int16_t raumtemp_korrektur(const char *id);

// --- Eigener Name ------------------------------------------------------------
// Ein Fuehler meldet seinen Werksnamen ("Raumfühler a1b0"). Wer zwei davon in
// der Wohnung hat, will "Wohnzimmer" und "Schlafzimmer" lesen. Der hier
// vergebene Name GEWINNT deshalb gegen den gemeldeten — sonst uebertoente der
// Fuehler ihn bei seiner naechsten Meldung wieder, und ein Umbenennen haette
// keine Minute gehalten.
//
// Leerer Name = zurueck auf den gemeldeten. Die Grenze ist dieselbe wie beim
// gemeldeten Namen (RAUMTEMP_NAME_MAX, Byte nicht Zeichen — ein Umlaut zaehlt
// doppelt).
bool raumtemp_name_setzen(const char *id, const char *name);

// Hier vergebener Name. false = keiner vergeben, dann gilt der gemeldete.
bool raumtemp_name(const char *id, char *out, size_t len);

// Was gilt gerade? Nie raten — bei quelle == KEINE gibt es keinen Messwert.
raumtemp_stand_t raumtemp_stand(void);

// --- Luftfeuchte (optional) --------------------------------------------------
// Reine Zusatzinformation vom Raumfuehler fuer die HA-Bruecke — geht NICHT
// in die Regelung ein. Gleiche Altersgrenze wie die externe Temperatur.

// Meldung (0..100 %), false bei unplausiblem Wert.
bool raumtemp_feuchte_melden(float prozent);

// Dasselbe vom Fuehler im Geraet. Wird nur benutzt, solange kein externer
// Wert vorliegt — genau wie bei der Temperatur.
bool raumtemp_feuchte_lokal_melden(float prozent);

// Aktueller Wert, false wenn keiner da oder zu alt.
bool raumtemp_feuchte(uint8_t *prozent);

// Unabhaengiger Blick auf den internen SHT: externer Regelfuehler hat keinen Einfluss.
typedef struct {
    bool temperatur_ok, feuchte_ok;
    int16_t temperatur_dC; // inklusive eingestellter lokaler Korrektur
    uint8_t feuchte;
    uint32_t alter_s;
} raumtemp_lokalwerte_t;
raumtemp_lokalwerte_t raumtemp_lokalwerte(void);
