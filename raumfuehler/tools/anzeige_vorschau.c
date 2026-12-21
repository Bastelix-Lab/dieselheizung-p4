// =====================================================================
// Baut das Display-Bild am PC und schreibt es als Bilddatei.
//
// Moeglich ist das, weil zeichnen.c und anzeige.c nichts aus dem IDF
// benutzen — sie kennen weder SPI noch WLAN, sondern nur Zahlen und
// Pixel. Damit laesst sich jede Layoutfrage in zwei Sekunden am
// Bildschirm beantworten statt in zwei Minuten am Geraet.
//
// Gebaut und aufgerufen wird ueber tools/anzeige_vorschau.sh.
//
// Durchgespielt werden absichtlich die unangenehmen Faelle: Es ist
// leicht, ein Layout fuer "22,4 Grad, alles gut" zu bauen. Ob es traegt,
// entscheidet sich bei -12,3 Grad, einem langen Namen und einer
// Stoerungsmeldung.
// =====================================================================
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "anzeige.h"

static void als_pbm(const zeichenflaeche_t *zf, const char *pfad) {
    FILE *f = fopen(pfad, "w");
    if (!f) { perror(pfad); return; }

    fprintf(f, "P1\n%d %d\n", ZF_BREITE, ZF_HOEHE);
    for (int y = 0; y < ZF_HOEHE; y++) {
        for (int x = 0; x < ZF_BREITE; x++)
            fputc(zf_pixel_lesen(zf, x, y) ? '1' : '0', f);
        fputc('\n', f);
    }
    fclose(f);
}

int main(int argc, char **argv) {
    const char *ordner = (argc > 1) ? argv[1] : ".";

    // Der Normalfall, an dem alles gemessen wird.
    const anzeige_daten_t normal = {
        .grad = 22.4f, .feuchte = 48.0f,
        .name = "Wohnzimmer", .id = "aabbcc00a1b0",
        .verbunden = true, .regelt_uns = true,
        .zustand_gueltig = true, .soll = 21.0f,
        .heizung_an = true, .lauftext = "Betrieb",
    };

    struct { const char *datei; anzeige_daten_t d; } faelle[] = {
        { "01-normal", normal },

        // Ab Werk: noch kein Name vergeben, noch kein Regelfuehler
        // eingetragen. So sieht das Geraet aus, wenn es das erste Mal
        // angeht — daran muss man die vier Stellen der Kennung ablesen
        // koennen.
        { "02-fabrikneu", { .grad = 19.8f, .feuchte = 55.0f,
                            .name = "Raumfühler a1b0", .id = "aabbcc00a1b0",
                            .verbunden = true, .regelt_uns = false,
                            .zustand_gueltig = true, .soll = 20.0f,
                            .lauftext = "Aus" } },

        // Der Hotspot ist weg. Gemessen wird weiter — das gehoert
        // sichtbar zu bleiben, sonst haelt man das Geraet fuer tot.
        { "03-ohne-netz", { .grad = 21.7f, .feuchte = 47.0f,
                            .name = "Wohnzimmer", .id = "aabbcc00a1b0",
                            .verbunden = false } },

        // Der Sensor schweigt. Damit faellt die eigentliche Aufgabe aus,
        // und das muss die staerkste Meldung auf dem Bild sein.
        { "04-ohne-sensor", { .grad = NAN, .feuchte = NAN,
                              .name = "Wohnzimmer", .id = "aabbcc00a1b0",
                              .verbunden = true, .regelt_uns = true,
                              .zustand_gueltig = true, .soll = 21.0f,
                              .lauftext = "Betrieb" } },

        // Fest-Hz: die Heizung regelt nach Pumpenfrequenz. Der gemeldete
        // Wert geht gar nicht in die Regelung ein.
        { "05-fest-hz", { .grad = 23.1f, .feuchte = 44.0f,
                          .name = "Wohnzimmer", .id = "aabbcc00a1b0",
                          .verbunden = true, .regelt_uns = true,
                          .zustand_gueltig = true, .soll = 21.0f,
                          .heizung_an = true, .fest_hz = true,
                          .lauftext = "Fest-Hz" } },

        // Stoerung an der Heizung.
        { "06-stoerung", { .grad = 18.2f, .feuchte = 52.0f,
                           .name = "Wohnzimmer", .id = "aabbcc00a1b0",
                           .verbunden = true, .regelt_uns = true,
                           .zustand_gueltig = true, .soll = 21.0f,
                           .fehler = 12, .lauftext = "Störung" } },

        // Die breitesten Werte, die vorkommen koennen: Minusgrade mit
        // Nachkommastelle, ein Name am Laengenlimit der Heizung und ein
        // langer Klartext. Wenn hier nichts ueberlappt, ueberlappt nie
        // etwas.
        { "07-eng", { .grad = -12.3f, .feuchte = 100.0f,
                      .name = "Wintergarten hinten", .id = "aabbcc00a1b0",
                      .verbunden = true, .regelt_uns = false,
                      .zustand_gueltig = true, .soll = 5.5f,
                      .heizung_an = true, .lauftext = "Anheizen läuft" } },

        // Die Heizung empfaengt die BLE-Pakete und regelt danach.
        // Das ist der Normalbetrieb am Akku — die Fusszeile nennt den Weg.
        { "08-bluetooth", { .grad = 21.6f, .feuchte = 46.0f,
                            .name = "Gartenhaus", .id = "aabbcc00a1b0",
                            .verbunden = true, .regelt_uns = true, .per_ble = true,
                            .zustand_gueltig = true, .soll = 22.0f,
                            .heizung_an = true, .lauftext = "Betrieb" } },

        // Der nRF-Fuehler ohne WLAN: Akkuwarnung, und die Heizung schweigt.
        { "09-akku-schwach", { .grad = 21.6f, .feuchte = 46.0f,
                               .name = "Gartenhaus", .id = "f2b64d6ec170",
                               .verbunden = true, .regelt_uns = true, .per_ble = true,
                               .nur_ble = true, .akku_schwach = true, .akku_zeigen = true,
                               .zustand_gueltig = true, .soll = 22.0f,
                               .heizung_an = true, .lauftext = "Betrieb" } },
        { "10-nur-ble-ohne-heizung", { .grad = 21.6f, .feuchte = 46.0f,
                                       .name = "Gartenhaus", .id = "f2b64d6ec170",
                                       .nur_ble = true, .akku_zeigen = true, .akku_balken = 1 } },
        // Steuerung erreicht, die Heizung am Bus schweigt.
        { "10b-heizung-schweigt", { .grad = 23.1f, .feuchte = 44.0f,
                                   .name = "Gartenhaus", .id = "f2b64d6ec170",
                                   .verbunden = true, .regelt_uns = true, .per_ble = true,
                                   .nur_ble = true, .akku_zeigen = true, .akku_balken = 3 } },
        // Ungekoppelt: Messwerte wie immer, unten der Hinweis zum Koppeln.
        { "11-ungekoppelt", { .grad = 24.3f, .feuchte = 42.0f,
                              .name = "Raumfühler c170", .id = "f2b64d6ec170",
                              .nur_ble = true, .ungekoppelt = true, .akku_zeigen = true, .akku_balken = 3 } },
    };

    static zeichenflaeche_t zf;
    char pfad[512];

    for (size_t i = 0; i < sizeof(faelle) / sizeof(faelle[0]); i++) {
        anzeige_bauen(&zf, &faelle[i].d);
        snprintf(pfad, sizeof(pfad), "%s/%s.pbm", ordner, faelle[i].datei);
        als_pbm(&zf, pfad);
        printf("%s\n", pfad);
    }

    // Kopplung des nRF-Fuehlers; 888 888 ist der breiteste Code.
    anzeige_hinweis(&zf, "Raumfühler c170", "888 888", "Code vergleichen", "An der Heizung bestätigen");
    snprintf(pfad, sizeof(pfad), "%s/12-kopplungscode.pbm", ordner);
    als_pbm(&zf, pfad);
    return 0;
}
