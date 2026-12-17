// Mitschnitt im Geraet — damit man beim Einbau an der Heizung kein
// USB-Kabel mehr ziehen muss.
//
// Zwei getrennte Ringe:
//   Text    — alles, was ueber ESP_LOGx laeuft (Hook auf esp_log_set_vprintf).
//             Die serielle Ausgabe bleibt davon unberuehrt.
//   Frames  — die Rohframes auf dem Blue-Wire-Bus, gesendet wie empfangen.
//             Beim ersten Zuenden ist das die eigentliche Diagnose: Sieht die
//             Heizung uns, und was antwortet sie?
//
// Beide Ringe liegen im PSRAM (davon sind 32 MB verbaut) und ueberschreiben
// still das Aelteste. Der Mitschnitt darf nie den Betrieb aufhalten: Kann der
// Ring gerade nicht gesperrt werden, faellt der Eintrag weg, statt zu warten.
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

// Wie weit die Ringe zurueckreichen — der Abrufer braucht das, um zu wissen,
// wo er fruehestens einsteigen kann.
//
// Grosszuegig bemessen, seit der Mitschnitt ueber die Webseite die einzige
// Quelle ist: mit 100 Zeilen war der Geraetekopf schon verdraengt, bevor die
// Oberflaeche stand (allein der Selbsttest schreibt rund 30 Zeilen), und 240
// Frames deckten nur 72 s ab — ein Zuendvorgang mit Vorgluehen dauert
// laenger. Kostet zusammen rund 100 kB im PSRAM, von dem 32 MB verbaut sind.
#define LOGBUCH_TEXT_ZEILEN   400
#define LOGBUCH_FRAME_ANZAHL 1200   // bei 300 ms Takt gut sechs Minuten
#define LOGBUCH_ZEILE_MAX     160
#define LOGBUCH_FRAME_MAX      24

// Ringe anlegen und den Log-Hook einhaengen. Vor dem ersten Logaufruf, der
// mitgeschnitten werden soll — also frueh in app_main().
void logbuch_init(void);

// Einen Bus-Frame ablegen. tx = true fuer selbst gesendete Frames.
void logbuch_frame(bool tx, const uint8_t *daten, size_t len);

// --- Abholen -----------------------------------------------------------
// Beide Ringe zaehlen fortlaufend hoch (nicht der Ringindex). Wer "seit"
// mitschickt, bekommt nur Neues und kann in Ruhe pollen; was zwischenzeitlich
// ueberschrieben wurde, meldet die Antwort als Luecke.

uint32_t logbuch_text_stand(void);
uint32_t logbuch_frame_stand(void);

// Liefert die Zeile mit der laufenden Nummer nr in puf. false, wenn sie
// nicht (mehr) da ist.
bool logbuch_text_holen(uint32_t nr, char *puf, size_t len);

// Wie oben fuer Frames: zeit_ms seit dem Start, richtung, Rohbytes.
bool logbuch_frame_holen(uint32_t nr, uint32_t *zeit_ms, bool *tx,
                         uint8_t *daten, size_t *len);
