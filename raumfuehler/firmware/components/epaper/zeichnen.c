#include <string.h>
#include "zeichnen.h"

static zf_lage_t s_lage = ZF_LAGE_NORMAL;

void zf_lage_setzen(zf_lage_t lage) { s_lage = lage; }

void zf_loeschen(zeichenflaeche_t *zf) {
    memset(zf->punkte, 0xFF, sizeof(zf->punkte));   // 1 = weiss
}

// Hier sitzt die ganze Drehung: Querformat (x, y) auf die Hochkant-Lage
// des Panels. Sie steht bewusst an genau EINER Stelle — Lesen und
// Schreiben gehen beide hier durch, sonst zeigt die Vorschau im Log
// etwas anderes an als das Display.
//
// Rueckgabe ist der Byte-Index, oder -1 fuer alles ausserhalb der
// Flaeche. Die Randpruefung gehoert mit hierher, damit kein Aufrufer sie
// vergessen kann: Text, der ueber den Rand laeuft, soll abgeschnitten
// werden und nicht in fremden Speicher schreiben.
static int punkt_finden(int x, int y, uint8_t *maske) {
    if (x < 0 || x >= ZF_BREITE || y < 0 || y >= ZF_HOEHE) return -1;

    int px, py;
    if (s_lage == ZF_LAGE_NORMAL) {
        px = ZF_HOEHE - 1 - y;
        py = x;
    } else {
        px = y;
        py = ZF_BREITE - 1 - x;
    }

    *maske = (uint8_t)(0x80 >> (px & 7));
    return py * ZF_ZEILE_BYTES + (px >> 3);
}

void zf_pixel(zeichenflaeche_t *zf, int x, int y, bool schwarz) {
    uint8_t maske;
    const int index = punkt_finden(x, y, &maske);
    if (index < 0) return;

    if (schwarz) zf->punkte[index] &= (uint8_t)~maske;
    else         zf->punkte[index] |= maske;
}

bool zf_pixel_lesen(const zeichenflaeche_t *zf, int x, int y) {
    uint8_t maske;
    const int index = punkt_finden(x, y, &maske);
    if (index < 0) return false;
    return (zf->punkte[index] & maske) == 0;    // 0 im Speicher = schwarz
}

void zf_rechteck(zeichenflaeche_t *zf, int x, int y, int breite, int hoehe,
                 bool schwarz) {
    for (int j = y; j < y + hoehe; j++)
        for (int i = x; i < x + breite; i++)
            zf_pixel(zf, i, j, schwarz);
}

void zf_rahmen(zeichenflaeche_t *zf, int x, int y, int breite, int hoehe,
               bool schwarz) {
    zf_rechteck(zf, x, y,              breite, 1,      schwarz);
    zf_rechteck(zf, x, y + hoehe - 1,  breite, 1,      schwarz);
    zf_rechteck(zf, x, y,              1,      hoehe,  schwarz);
    zf_rechteck(zf, x + breite - 1, y,  1,     hoehe,  schwarz);
}

// ---------------------------------------------------------------------
// Text
// ---------------------------------------------------------------------
// Ein Zeichen aus UTF-8 lesen und den Zeiger weiterruecken. Deutsch ohne
// Umlaute ginge zwar auch, sieht auf einem Geraet, das im Wohnzimmer
// haengt, aber nach Notloesung aus. Mehr als drei Byte kommen nicht vor:
// Die Schriften fuehren nichts jenseits von U+FFFF.
static uint16_t utf8_lesen(const char **p) {
    const unsigned char *b = (const unsigned char *)*p;
    uint16_t cp;

    if (b[0] < 0x80) {
        cp = b[0];
        *p += 1;
    } else if ((b[0] & 0xE0) == 0xC0 && (b[1] & 0xC0) == 0x80) {
        cp = (uint16_t)(((b[0] & 0x1F) << 6) | (b[1] & 0x3F));
        *p += 2;
    } else if ((b[0] & 0xF0) == 0xE0 && (b[1] & 0xC0) == 0x80 &&
               (b[2] & 0xC0) == 0x80) {
        cp = (uint16_t)(((b[0] & 0x0F) << 12) | ((b[1] & 0x3F) << 6) | (b[2] & 0x3F));
        *p += 3;
    } else {
        // Kaputte Folge: ein Byte weiter und als unbekanntes Zeichen
        // behandeln. Sonst haengt die Schleife an einem falschen Byte
        // fest und das Geraet zeichnet bis zum Watchdog.
        cp = 0xFFFD;
        *p += 1;
    }
    return cp;
}

static const schrift_glyph_t *glyphe_suchen(const schrift_t *s, uint16_t cp) {
    int links = 0, rechts = (int)s->anzahl - 1;
    while (links <= rechts) {
        const int mitte = (links + rechts) / 2;
        const uint16_t hier = s->glyphen[mitte].codepoint;
        if (hier == cp)     return &s->glyphen[mitte];
        else if (hier < cp) links  = mitte + 1;
        else                rechts = mitte - 1;
    }
    return NULL;
}

static void glyphe_malen(zeichenflaeche_t *zf, const schrift_t *s,
                         const schrift_glyph_t *g, int x, int y, bool schwarz) {
    const int pro_zeile = (g->breite + 7) / 8;
    const uint8_t *daten = &s->punkte[g->versatz];

    for (int j = 0; j < g->hoehe; j++) {
        for (int i = 0; i < g->breite; i++) {
            if (daten[j * pro_zeile + (i >> 3)] & (0x80 >> (i & 7)))
                zf_pixel(zf, x + g->links + i, y + g->oben + j, schwarz);
        }
    }
}

int zf_text(zeichenflaeche_t *zf, const schrift_t *schrift, int x, int y,
            const char *text, bool schwarz) {
    for (const char *p = text; *p; ) {
        const uint16_t cp = utf8_lesen(&p);
        const schrift_glyph_t *g = glyphe_suchen(schrift, cp);

        if (g) {
            glyphe_malen(zf, schrift, g, x, y, schwarz);
            x += g->vorschub;
        } else {
            // Leeres Kaestchen in halber Zeilenhoehe. Sichtbar zu machen,
            // was fehlt, ist billiger als die Fehlersuche an einem Geraet,
            // das einen Namen unauffaellig verstuemmelt anzeigt.
            const int h = schrift->grundlinie / 2;
            zf_rahmen(zf, x + 1, y + schrift->grundlinie - h, h / 2 + 2, h, schwarz);
            x += h / 2 + 4;
        }
    }
    return x;
}

int zf_textbreite(const schrift_t *schrift, const char *text) {
    int breite = 0;
    for (const char *p = text; *p; ) {
        const uint16_t cp = utf8_lesen(&p);
        const schrift_glyph_t *g = glyphe_suchen(schrift, cp);
        breite += g ? g->vorschub : (schrift->grundlinie / 4 + 4);
    }
    return breite;
}

int zf_text_rechts(zeichenflaeche_t *zf, const schrift_t *schrift, int x_rechts,
                   int y, const char *text, bool schwarz) {
    return zf_text(zf, schrift, x_rechts - zf_textbreite(schrift, text), y,
                   text, schwarz);
}

void zf_text_kuerzen(const schrift_t *schrift, char *text, size_t puffer,
                     int max_breite) {
    if (puffer < 3 || zf_textbreite(schrift, text) <= max_breite) return;

    const int punkte = zf_textbreite(schrift, "..");

    // Rueckwaerts kuerzen und dabei auf der Zeichengrenze bleiben: Ein
    // halbierter Umlaut waere ein Kaestchen im Namen — genau der Fehler,
    // den die Heizung beim Kuerzen macht und den wir hier nicht
    // wiederholen.
    //
    // Abgeschnitten wird ausserdem frueh genug, dass die beiden Punkte
    // noch in den Puffer passen: Ein Name, der ihn genau ausfuellt,
    // liesse sonst beim Anhaengen ein Byte dahinter liegen.
    size_t n = strlen(text);
    if (n > puffer - 3) n = puffer - 3;

    while (n > 0) {
        do { n--; } while (n > 0 && ((unsigned char)text[n] & 0xC0) == 0x80);
        text[n] = '\0';
        if (zf_textbreite(schrift, text) + punkte <= max_breite) break;
    }

    // n zeigt jetzt auf das Nullbyte, und dahinter liegen dank der
    // Deckelung oben mindestens zwei freie Bytes.
    text[n]     = '.';
    text[n + 1] = '.';
    text[n + 2] = '\0';
}
