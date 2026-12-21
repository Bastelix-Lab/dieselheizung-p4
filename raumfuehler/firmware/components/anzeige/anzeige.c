#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "anzeige.h"
#include "schrift_klein.h"
#include "schrift_mittel.h"
#include "schrift_gross.h"

// --- Das Raster -------------------------------------------------------
//
// 122 Pixel Hoehe sind schnell voll, deshalb steht hier jede Zeile
// einzeln statt in Rechnungen verstreut. Die Werte sind aneinander
// abgemessen, nicht geschaetzt:
//
//   Kopf       0..16   klein, Zeilenhoehe 17
//   Linie        17
//   Messwert  24..70   grosse Ziffern (Oberkante 24, Komma bis 70)
//   Heizung   76..99   mittel, Zeilenhoehe 24
//   Linie       101
//   Fusszeile 104..120 klein
//
// Die grosse Schrift wird an ihrer ZEILENoberkante gesetzt, nicht an
// der Oberkante der Ziffern: Die Ziffer "2" faengt erst 10 Pixel
// darunter an. Deshalb GROSS_ZEILE = gewuenschte Oberkante minus 10.
#define RAND_LINKS      4
#define RAND_RECHTS     (ZF_BREITE - 4)

#define KOPF_Y          0
#define KOPFLINIE_Y     17

#define GROSS_OBEN      24
#define GROSS_ZEILE     (GROSS_OBEN - 10)
#define GROSS_GRUND     (GROSS_ZEILE + 49)   // Grundlinie der grossen Ziffern

#define HEIZUNG_Y       76
#define FUSSLINIE_Y     101
#define FUSS_Y          104

// Damit eine kleine Schrift auf derselben Grundlinie sitzt wie eine
// groessere daneben, muss ihre Zeile tiefer anfangen — um genau den
// Unterschied der Grundlinien.
#define AUF_GRUNDLINIE(zeile, gross, klein) \
    ((zeile) + (gross)->grundlinie - (klein)->grundlinie)

// ---------------------------------------------------------------------
// Zahlen
// ---------------------------------------------------------------------
// Ohne %f, aus demselben Grund wie in main.c: Ob die kleine
// printf-Variante Fliesskomma kann, haengt an einer sdkconfig-Option.
// Steht sie falsch, stuende auf dem Display ein nacktes "f" — und das
// faende man erst am fertigen Geraet.
static void zahl_text(float wert, char *puffer, size_t len, bool nachkomma) {
    if (isnan(wert)) {
        snprintf(puffer, len, "--");
        return;
    }

    if (!nachkomma) {
        snprintf(puffer, len, "%ld", lroundf(wert));
        return;
    }

    const long zehntel = lroundf(wert * 10.0f);
    const char *vz = (zehntel < 0) ? "-" : "";
    const long betrag = labs(zehntel);
    snprintf(puffer, len, "%s%ld,%ld", vz, betrag / 10, betrag % 10);
}

// Ein Sollwert von 21,0 soll als "21" dastehen und nicht als "21,0" —
// die Null hinter dem Komma ist eine Genauigkeit, die niemand eingestellt
// hat. Halbe Grad kommen dagegen vor und muessen bleiben.
static void zahl_kurz(float wert, char *puffer, size_t len) {
    if (isnan(wert)) { snprintf(puffer, len, "--"); return; }
    zahl_text(wert, puffer, len, lroundf(wert * 10.0f) % 10 != 0);
}

// ---------------------------------------------------------------------
// Die Zeilen
// ---------------------------------------------------------------------
// Links der Name, rechts die letzten vier Stellen der MAC. Die Kennung
// steht auch dann noch da, wenn der Name an der Heizung auf "Wohnzimmer"
// geaendert wurde — und genau danach sucht man, wenn zwei Fuehler in
// ihrer Auswahlliste stehen.
static void kopf_zeichnen(zeichenflaeche_t *zf, const anzeige_daten_t *d) {
    const char *id = d->id ? d->id : "";
    const size_t l = strlen(id);
    const char *kurz = (l >= 4) ? id + l - 4 : id;

    (void)zf_text_rechts(zf, &schrift_klein, RAND_RECHTS, KOPF_Y, kurz, true);
    int rechts = RAND_RECHTS - zf_textbreite(&schrift_klein, kurz);   // linke Kante der Kennung

    // Akku: Rahmen mit Pol und bis zu drei Balken, links neben der Kennung.
    if (d->akku_zeigen) {
        const int b = 19, h = 10, x = rechts - 6 - b - 2, y = KOPF_Y + 4;
        zf_rahmen(zf, x, y, b, h, true);
        zf_rechteck(zf, x + b, y + 3, 2, h - 6, true);
        const unsigned n = d->akku_balken > 3 ? 3 : d->akku_balken;
        for (unsigned i = 0; i < n; i++)
            zf_rechteck(zf, x + 2 + (int)i * 5, y + 2, 4, h - 4, true);
        rechts = x;
    }

    // Der Name darf 23 Byte haben — mehr Pixel, als hier Platz ist. Was
    // nicht passt, wird gekuerzt statt in die Kennung hineinzulaufen.
    char name[32];
    snprintf(name, sizeof(name), "%s", d->name ? d->name : "Raumfühler");
    const int platz = (rechts - 8) - RAND_LINKS;
    zf_text_kuerzen(&schrift_klein, name, sizeof(name), platz);
    zf_text(zf, &schrift_klein, RAND_LINKS, KOPF_Y, name, true);

    zf_rechteck(zf, 0, KOPFLINIE_Y, ZF_BREITE, 1, true);
}

// Die eigene Messung, gross. Sie ist die Aufgabe des Geraets und damit
// das Einzige, was man aus drei Metern Entfernung lesen koennen muss.
static void messwert_zeichnen(zeichenflaeche_t *zf, const anzeige_daten_t *d) {
    // Ohne Messwert gar nicht erst Ziffern andeuten. Ein grosses "--,-"
    // haengt auf halber Hoehe in der Luft und sieht aus wie ein
    // Darstellungsfehler; im Zweifel sucht man dann am Display statt am
    // Sensor. Der Klartext sagt in derselben Zeile, was los ist.
    if (isnan(d->grad)) {
        zf_text(zf, &schrift_mittel, RAND_LINKS,
                AUF_GRUNDLINIE(GROSS_ZEILE, &schrift_gross, &schrift_mittel),
                "kein Messwert", true);
        return;
    }

    char text[16];
    zahl_text(d->grad, text, sizeof(text), true);

    const int nach = zf_text(zf, &schrift_gross, RAND_LINKS, GROSS_ZEILE, text, true);
    zf_text(zf, &schrift_mittel, nach + 6,
            AUF_GRUNDLINIE(GROSS_ZEILE, &schrift_gross, &schrift_mittel),
            "°C", true);

    // Die Feuchte ist Beiwerk — sie steht klein und rechts, auf der
    // Hoehe der Kopfzeile des Messwerts.
    if (!isnan(d->feuchte)) {
        char feucht[16];
        snprintf(feucht, sizeof(feucht), "%ld %%rF", lroundf(d->feuchte));
        zf_text_rechts(zf, &schrift_klein, RAND_RECHTS, GROSS_OBEN, feucht, true);
    }
}

// Was die Heizung sagt. Ohne Verbindung steht hier nichts Erfundenes,
// sondern der Grund — das ist die Zeile, an der man ablesen soll, ob
// das Geraet noch tut, wofuer es da ist.
static void heizung_zeichnen(zeichenflaeche_t *zf, const anzeige_daten_t *d) {
    // Die mittlere Schrift fasst nur rund 16 Zeichen. Die Fusszeile erklaert.
    const char *hinweis = d->ungekoppelt ? "nicht gekoppelt"
                        : !d->verbunden ? "keine Verbindung"
                        : !d->zustand_gueltig ? "keine Antwort" : NULL;
    if (hinweis) {
        char zeile[24];
        snprintf(zeile, sizeof(zeile), "%s", hinweis);
        zf_text_kuerzen(&schrift_mittel, zeile, sizeof(zeile), RAND_RECHTS - RAND_LINKS);
        zf_text(zf, &schrift_mittel, RAND_LINKS, HEIZUNG_Y, zeile, true);
        return;
    }

    char soll[16], zeile[32];
    zahl_kurz(d->soll, soll, sizeof(soll));
    snprintf(zeile, sizeof(zeile), "Soll %s °C", soll);
    const int soll_ende = zf_text(zf, &schrift_mittel, RAND_LINKS, HEIZUNG_Y,
                                  zeile, true);

    // Rechts der Klartext der Heizung ("Betrieb", "Anheizen"). Er kommt
    // von drueben und wird nicht uebersetzt: Was auf ihrem Display
    // steht, soll auch hier stehen, sonst vergleicht man zwei Geraete
    // und weiss nicht, ob sie dasselbe meinen.
    const char *zustand = (d->lauftext && d->lauftext[0])
                          ? d->lauftext
                          : (d->heizung_an ? "an" : "aus");

    // Der Platz ist das, was die Soll-Angabe uebriglaesst — nicht ein
    // fester Wert. Bei "Soll 5,5 °C" bleibt deutlich mehr als bei
    // "Soll 21 °C", und ein starrer Deckel schnitte den Klartext auch
    // dann ab, wenn daneben Platz frei ist.
    char kurz[24];
    snprintf(kurz, sizeof(kurz), "%s", zustand);
    zf_text_kuerzen(&schrift_klein, kurz, sizeof(kurz), RAND_RECHTS - soll_ende - 8);
    zf_text_rechts(zf, &schrift_klein, RAND_RECHTS,
                   AUF_GRUNDLINIE(HEIZUNG_Y, &schrift_mittel, &schrift_klein),
                   kurz, true);
}

// Die Fusszeile hat Platz fuer genau eine Aussage, also muss sie die
// wichtigste treffen. Die Reihenfolge ist nicht beliebig: Zuerst kommt,
// was die eigene Aufgabe verhindert, dann was die Heizung stoert, dann
// was nur erklaert.
static const char *fusstext(const anzeige_daten_t *d, char *puffer, size_t len) {
    if (isnan(d->grad))  return "Sensor antwortet nicht";
    // Vor allem anderen: Ist der Akku leer, sagt dieses Bild gar nichts mehr.
    if (d->akku_schwach) return "Akku schwach, bitte laden";
    // Ungekoppelt misst der Fuehler trotzdem; die Zeile sagt, was zu tun ist.
    if (d->ungekoppelt)  return "Heizung: Fühler koppeln";
    if (!d->verbunden)   return d->nur_ble ? "Heizung meldet sich nicht"
                                           : "Hotspot der Heizung nicht gefunden";
    // Die Steuerung ist erreichbar, aber die Heizung am Bus schweigt.
    if (!d->zustand_gueltig) return "Heizung antwortet nicht";

    if (d->zustand_gueltig && d->fehler != 0) {
        snprintf(puffer, len, "Störung E-%02d", d->fehler);
        return puffer;
    }

    // Im Fest-Hz-Betrieb regelt die Heizung nach Pumpenfrequenz. Der
    // gemeldete Wert geht dann gar nicht in die Regelung ein — ohne
    // diesen Hinweis staende man vor einem Geraet, das brav misst und
    // meldet, waehrend die Heizung gar nicht hinhoert.
    if (d->zustand_gueltig && d->fest_hz) return "Fest-Hz — Temperatur zählt nicht";

    if (!d->regelt_uns) return "meldet, regelt aber nicht";

    // Im Normalfall die ruhige Auskunft. Dass die Heizung nach diesem
    // Fuehler regelt, steht hier bewusst NICHT — wenn sie es nicht taete,
    // haette die Zeile darueber schon gegriffen. Was diese Zeile also
    // noch beantwortet, ist die letzte offene Frage: steht die Verbindung.
    // Und auch, auf welchem Weg: Per Bluetooth haelt der Akku ein
    // Vielfaches — ob dieser Weg steht, soll man ablesen koennen.
    return d->per_ble ? "Heizung verbunden per Bluetooth" : "Heizung verbunden";
}

void anzeige_bauen(zeichenflaeche_t *zf, const anzeige_daten_t *d) {
    zf_loeschen(zf);

    kopf_zeichnen(zf, d);
    messwert_zeichnen(zf, d);
    heizung_zeichnen(zf, d);

    zf_rechteck(zf, 0, FUSSLINIE_Y, ZF_BREITE, 1, true);

    char puffer[40];
    char zeile[48];
    snprintf(zeile, sizeof(zeile), "%s", fusstext(d, puffer, sizeof(puffer)));
    zf_text_kuerzen(&schrift_klein, zeile, sizeof(zeile),
                    RAND_RECHTS - RAND_LINKS);
    zf_text(zf, &schrift_klein, RAND_LINKS, FUSS_Y, zeile, true);
}

void anzeige_hinweis(zeichenflaeche_t *zf, const char *kopf, const char *gross,
                     const char *zeile, const char *fuss) {
    zf_loeschen(zf);
    zf_text(zf, &schrift_klein, RAND_LINKS, KOPF_Y, kopf, true);
    zf_rechteck(zf, 0, KOPFLINIE_Y, ZF_BREITE, 1, true);

    if (gross) {
        const int x = (ZF_BREITE - zf_textbreite(&schrift_gross, gross)) / 2;
        zf_text(zf, &schrift_gross, x, GROSS_ZEILE, gross, true);
    }
    zf_text(zf, &schrift_mittel, RAND_LINKS, gross ? HEIZUNG_Y : GROSS_OBEN + 16, zeile, true);

    zf_rechteck(zf, 0, FUSSLINIE_Y, ZF_BREITE, 1, true);
    zf_text(zf, &schrift_klein, RAND_LINKS, FUSS_Y, fuss, true);
}
