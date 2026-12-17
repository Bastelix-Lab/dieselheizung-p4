// =====================================================================
// Zeichenflaeche fuer das E-Paper — Pixel, Rechtecke, Text.
//
// Bewusst OHNE jede ESP-Abhaengigkeit: nur stdint und string. Dadurch
// laesst sich das ganze Bild am PC bauen und als PNG ansehen
// (tools/anzeige_vorschau.sh), statt jede Layoutfrage durch Flashen zu
// beantworten. Ein Bildaufbau kostet am Geraet rund zwei Sekunden und
// eine Handbewegung; am PC kostet er nichts.
//
// --- Koordinaten ------------------------------------------------------
//
// Gezeichnet wird im QUERFORMAT 250 x 122, mit (0,0) links oben:
//
//     (0,0) ----------------- x=249
//       |
//       |         250 x 122
//       |
//     y=121
//
// Das Panel selbst steht hochkant (122 breit, 250 hoch) — die Drehung
// passiert hier beim Pixelsetzen, nicht in einem zweiten Puffer. Das
// spart 4 kB RAM, und die Rechnerei faellt nicht ins Gewicht: Ein
// vollstaendiges Bild entsteht einmal pro Meldung, nicht pro Sekunde.
//
// --- Farben -----------------------------------------------------------
//
// Im Speicher des Panels ist 1 = weiss und 0 = schwarz. Hier heisst der
// Parameter deshalb ueberall "schwarz" und wird beim Schreiben gedreht:
// Wer "male schwarz" schreibt, soll nicht daran denken muessen, dass
// dabei eine Null im Puffer landet.
// =====================================================================
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Sichtbare Flaeche im Querformat.
#define ZF_BREITE   250
#define ZF_HOEHE    122

// So liegen die Punkte im Panel: 122 Pixel je Zeile, auf volle Bytes
// aufgerundet (16), mal 250 Zeilen. Die letzten sechs Bit jeder Zeile
// sind unbenutzt und bleiben weiss.
#define ZF_ZEILE_BYTES   ((ZF_HOEHE + 7) / 8)
#define ZF_BYTES         (ZF_ZEILE_BYTES * ZF_BREITE)

// Ein Zeichen einer Bitmap-Schrift. Erzeugt von
// tools/schrift_erzeugen.py — die Reihenfolge der Felder steht dort in
// der Ausgabe und muss zu dieser Struktur passen.
typedef struct {
    uint16_t codepoint;   // Unicode, aufsteigend sortiert (binaere Suche)
    uint8_t  breite;      // Bitmap-Breite in Pixeln
    uint8_t  hoehe;       // Bitmap-Hoehe in Pixeln
    int8_t   links;       // Versatz zum Schreibpunkt, waagerecht
    int8_t   oben;        // Versatz zur Zeilenoberkante, senkrecht
    uint8_t  vorschub;    // wie weit der Schreibpunkt danach weiterrueckt
    uint16_t versatz;     // Index in schrift_t.punkte
} schrift_glyph_t;

typedef struct {
    const schrift_glyph_t *glyphen;
    uint16_t               anzahl;
    const uint8_t         *punkte;     // 1 bpp, je Zeile auf Byte aufgefuellt
    uint8_t                zeilenhoehe;
    uint8_t                grundlinie; // von der Zeilenoberkante aus
} schrift_t;

typedef struct {
    uint8_t punkte[ZF_BYTES];
} zeichenflaeche_t;

// Das Geraet kann in zwei Lagen haengen — mit dem Displaykabel nach
// links oder nach rechts. Welche es wird, entscheidet sich erst am
// fertigen Gehaeuse, deshalb ist es eine Einstellung und keine
// Loetbruecke.
typedef enum {
    ZF_LAGE_NORMAL = 0,
    ZF_LAGE_KOPFUEBER,
} zf_lage_t;

void zf_lage_setzen(zf_lage_t lage);

// Alles weiss. Ein E-Paper zeigt nach dem Einschalten, was zuletzt
// darauf stand — ohne Loeschen mischt sich das alte Bild ins neue.
void zf_loeschen(zeichenflaeche_t *zf);

void zf_pixel(zeichenflaeche_t *zf, int x, int y, bool schwarz);

// true = an dieser Stelle ist es schwarz. Fuer die Vorschau im Log und
// fuer den Bildvergleich am PC — gezeichnet wird damit nicht.
bool zf_pixel_lesen(const zeichenflaeche_t *zf, int x, int y);

// Gefuelltes Rechteck. Mit hoehe 1 ist es eine waagerechte Linie, mit
// breite 1 eine senkrechte — eigene Linienfunktionen braucht dieses
// Layout nicht.
void zf_rechteck(zeichenflaeche_t *zf, int x, int y, int breite, int hoehe,
                 bool schwarz);

void zf_rahmen(zeichenflaeche_t *zf, int x, int y, int breite, int hoehe,
               bool schwarz);

// Text ab dem Schreibpunkt (x, y). y ist die OBERKANTE DER ZEILE, nicht
// die der Buchstaben: So stehen zwei Texte nebeneinander auf einer
// Linie, auch wenn der eine nur aus "22" und der andere aus "gpq"
// besteht. Die Grundlinie liegt bei y + schrift->grundlinie.
//
// Rueckgabe ist das x hinter dem letzten Zeichen — praktisch, um direkt
// anzuschliessen ("22,4" gross, dann "°C" klein).
//
// Der Text ist UTF-8. Fehlt ein Zeichen in der Schrift, erscheint ein
// leeres Kaestchen: Ein stillschweigend verschlucktes Zeichen wuerde man
// erst bemerken, wenn ein Name auf dem Geraet falsch dasteht.
int zf_text(zeichenflaeche_t *zf, const schrift_t *schrift, int x, int y,
            const char *text, bool schwarz);

// Wie zf_text, aber der Text endet bei x_rechts. Fuer alles, was am
// rechten Rand steht.
int zf_text_rechts(zeichenflaeche_t *zf, const schrift_t *schrift, int x_rechts,
                   int y, const char *text, bool schwarz);

// Breite in Pixeln, ohne zu zeichnen. Damit entscheidet das Layout, ob
// ein Name noch passt, bevor er ueber den Rand laeuft.
int zf_textbreite(const schrift_t *schrift, const char *text);

// Kuerzt text so, dass er in max_breite passt, und haengt ".." an. Ein
// an der Heizung vergebener Name darf 23 Byte lang sein — das sind mehr
// Pixel, als die Kopfzeile hat.
//
// puffer ist die Groesse des Zielpuffers, nicht die Textlaenge: Die
// beiden Punkte muessen hineinpassen, auch wenn der Name den Puffer
// vorher genau ausfuellte.
void zf_text_kuerzen(const schrift_t *schrift, char *text, size_t puffer,
                     int max_breite);
