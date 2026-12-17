// =====================================================================
// E-Paper 2,13" schwarz/weiss mit SSD1680 — Waveshare "2.13inch e-Paper
// HAT" in der Platinenversion V4.
//
// V4 ist wichtig: V2 und V3 brauchen eine andere Startsequenz und
// bringen ihre Wellenformtabelle als 159-Byte-Array mit. Der V4 holt
// sie aus dem eigenen ROM, auch fuer den Teilaufbau. Mit der falschen
// Sequenz bleibt das Bild leer — und dann sucht man den Fehler in der
// Verdrahtung, wo keiner ist. Aufgedruckt steht die Version auf der
// Platine.
//
// Anschluss (siehe pins.h): der 8-polige Stecker neben der
// Raspberry-Pi-Leiste, nicht die Leiste selbst.
//
// --- Voll oder teilweise ----------------------------------------------
//
// Das Panel kann sein Bild auf zwei Arten wechseln:
//
//   VOLL       — blinkt zwei-, dreimal schwarz/weiss, dauert rund zwei
//                Sekunden und hinterlaesst ein sauberes Bild.
//   TEILWEISE  — wechselt still und in etwa einer halben Sekunde, laesst
//                aber mit jedem Mal etwas mehr Schatten des alten Bildes
//                stehen.
//
// Ein Melder, der jede Minute eine neue Zahl zeigt, darf nicht jede
// Minute blinken. Deshalb entscheidet epaper_zeigen() selbst: in der
// Regel teilweise, in festen Abstaenden einmal voll, damit die Schatten
// wieder verschwinden. Wer die Wahl selbst treffen will, nimmt
// epaper_zeigen_voll().
// =====================================================================
#pragma once

#include "esp_err.h"
#include "zeichnen.h"

// Nach so vielen Teilaufbauten wird wieder voll aufgebaut. 30 Meldungen
// im Minutentakt sind eine halbe Stunde — lange genug, dass das Blinken
// nicht stoert, kurz genug, dass die Schatten nicht auffallen.
#define EPAPER_VOLLBILD_ALLE   30

// SPI und Anschlussbeine einrichten und das Panel starten.
//
// grundbild ist das Bild, das gerade auf dem Papier steht — oder NULL,
// wenn man es nicht weiss. Es wird nicht angezeigt, sondern in den
// ALTEN Bildspeicher des Panels geschrieben: Aus dem Unterschied zu ihm
// rechnet der Teilaufbau. Ohne dieses Wissen muss der erste Aufbau nach
// dem Start voll sein und blinkt.
//
// Das ist der Kniff fuer den Akkubetrieb: Im Tiefschlaf verliert der
// SSD1680 seinen Speicher, das E-Paper zeigt sein Bild aber weiter. Wer
// das Bild ueber den Schlaf hinweg im RTC-Speicher des ESP behaelt und
// es hier wieder hereinreicht, darf still weiterarbeiten — statt bei
// jedem Aufwachen einmal durchzublinken.
esp_err_t epaper_start(const zeichenflaeche_t *grundbild);

// Bild anzeigen und selbst entscheiden, ob voll oder teilweise.
esp_err_t epaper_zeigen(const zeichenflaeche_t *zf);

// Bild voll aufbauen. Fuer das erste Bild nach dem Start und immer dann,
// wenn sich alles aendert.
esp_err_t epaper_zeigen_voll(const zeichenflaeche_t *zf);

// Einmal schwarz, einmal weiss voll aufbauen, gegen eingebrannt wirkende
// Reste alter Bilder. Rund 4 s; gedacht fuer den Kaltstart. Der naechste
// epaper_zeigen() baut danach voll auf.
esp_err_t epaper_reinigen(void);

// Panel in seinen Tiefschlaf (rund 1 uA). MUSS vor dem Schlafen des
// Rechners aufgerufen werden: Wach gezogen haelt der SSD1680 mehr Strom
// als der schlafende ESP und der Sensor zusammen, und dann nuetzt das
// ganze Sparen nichts.
//
// Danach ist das Panel bis zum naechsten epaper_start() taub — das Bild
// bleibt trotzdem stehen, dafuer ist es ein E-Paper.
void epaper_schlafen(void);

// Gibt das zuletzt gezeigte Bild als Textgrafik ins Log aus (250 Zeichen
// breit, ein Zeichen je zwei Pixel). Nur fuer die Fehlersuche: Damit
// laesst sich am Terminal sehen, ob ein leeres Display an der Zeichnerei
// oder am Panel liegt.
void epaper_bild_ins_log(const zeichenflaeche_t *zf);
