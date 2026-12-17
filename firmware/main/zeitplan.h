// =====================================================================
// Zeitschaltuhr (Wochenplan).
//
// Die Heizung selbst kennt keine Uhrzeit — im Blue-Wire-Protokoll gibt es
// kein einziges Byte dafuer (Ray Jones' Protokoll-Doku, Byte 0..23 sind
// vollstaendig aufgeschluesselt). Hatte das Original-Bedienteil eine
// Zeitschaltuhr, lief sie also dort und schickte zur programmierten Zeit
// nur das normale Start-Kommando. Genau so macht es diese Firmware auch:
// Der Zeitplan liegt hier, geschaltet wird ueber controller_post_cmd().
//
// Geschaltet wird auf die Kante, nicht als Dauer-Sollzustand: Wer von Hand
// ausschaltet, bleibt aus — der Plan greift erst wieder beim naechsten
// Schaltpunkt. Ohne gueltige Uhrzeit schaltet nichts.
// =====================================================================
#pragma once
#include "language.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#include "zeitplan_logik.h"

// Laedt den Plan aus NVS und startet die Ueberwachung. Nach zeit_init()
// und controller_start() aufrufen.
void zeitplan_init(void);

zeitplan_t zeitplan_get(int idx);

// Setzen und sofort in NVS ablegen. Prueft Wertebereiche.
esp_err_t zeitplan_set(int idx, const zeitplan_t *z);

// Wochentage als Text: "Mo Di Mi Do Fr", "täglich", "—".
const char *zeitplan_tage_text(uint8_t tage, char *buf, size_t n);
const char *zeitplan_tage_text_lang(uint8_t tage, char *buf, size_t n, language_t language);

// Naechster anstehender Schaltpunkt, z. B. "Mo 06:00 ein".
// false, wenn kein Eintrag aktiv ist oder die Uhrzeit fehlt.
bool zeitplan_naechster_text(char *buf, size_t n);
bool zeitplan_naechster_text_lang(char *buf, size_t n, language_t language);

// Von manuellen Start/Stop-Befehlen: hebt den gespeicherten Plan-Ausschaltpunkt auf.
void zeitplan_manuell_uebersteuern(void);
