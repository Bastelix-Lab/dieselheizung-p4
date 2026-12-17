// Hosttest: Meldetakt des Raumfuehlers (raumfuehler/firmware/components/meldetakt).
// Der Fuehler laesst sich im Gartenhaus nicht per OTA nachbessern — deshalb
// wird hier jeder Wechsel zwischen BLE- und WLAN-Betrieb durchgespielt.
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "meldetakt.h"

static int fehler;
#define PRUEFE(b, text) do { if (!(b)) { printf("  FAIL %s (Zeile %d)\n", text, __LINE__); fehler++; } \
                             else printf("  OK   %s\n", text); } while (0)

static meldetakt_kontakt_t antwort(bool empfang, uint32_t takt) {
    return (meldetakt_kontakt_t){ .netz = true, .erreicht = true, .ble_bekannt = true,
                                  .ble_empfang = empfang, .wlan_takt_s = takt, .gemeldet = 20.0f };
}

// Ein Aufwachen wie im Geraet: kurz messen, BLE senden, ggf. voll (WLAN).
// Liefert true, wenn voll aufgewacht wurde.
static bool aufwachen(meldetakt_t *t, float grad, bool ble_ok, const meldetakt_kontakt_t *k) {
    meldetakt_ble_ergebnis(t, ble_ok);
    bool voll = meldetakt_wlan_noetig(t, true, grad);
    if (voll) meldetakt_kontakt(t, k);
    else if (meldetakt_bild_noetig(t, true, grad)) meldetakt_bild_gezeigt(t, grad);
    meldetakt_gutschreiben(t, voll ? 4000 : 500, meldetakt_schlaf_s(t));
    return voll;
}

int main(void) {
    printf("=== Meldetakt Raumfuehler ===\n");
    meldetakt_t t;
    meldetakt_anfang(&t);

    // --- Kaltstart -----------------------------------------------------------
    PRUEFE(!t.ble_regelt, "nach dem Kaltstart regelt WLAN");
    PRUEFE(meldetakt_wlan_abstand_s(&t) == 240, "WLAN-Abstand ohne BLE 240 s");
    PRUEFE(meldetakt_schlaf_s(&t) == 60, "Kurzmessung jede Minute");
    PRUEFE(meldetakt_wlan_noetig(&t, true, 20.0f), "ohne gemeldeten Wert sofort melden");
    PRUEFE(!meldetakt_bild_noetig(&t, true, 20.0f), "ohne BLE kein Bild beim kurzen Aufwachen");

    // --- WLAN-Betrieb ----------------------------------------------------------
    meldetakt_kontakt_t alt = { .netz = true, .erreicht = true, .gemeldet = 20.0f };   // Heizung ohne BLE-Empfang
    PRUEFE(!meldetakt_kontakt(&t, &alt), "aeltere Heizung: kein Wechsel");
    PRUEFE(!t.ble_regelt, "aeltere Heizung: weiter WLAN");
    PRUEFE(!meldetakt_wlan_noetig(&t, true, 20.1f), "0,1 K Aenderung: noch nicht melden");
    PRUEFE(meldetakt_wlan_noetig(&t, true, 20.2f), "0,2 K Aenderung: melden");
    PRUEFE(!meldetakt_wlan_noetig(&t, false, NAN), "stummer Sensor loest nichts aus");
    meldetakt_gutschreiben(&t, 0, 239);
    PRUEFE(!meldetakt_wlan_noetig(&t, false, NAN), "nach 239 s noch nicht");
    meldetakt_gutschreiben(&t, 1000, 0);
    PRUEFE(meldetakt_wlan_noetig(&t, false, NAN), "nach 240 s auch ohne Messung voll aufwachen");

    // Heizung kennt BLE, hat aber noch nichts empfangen (Anmeldung eben erst)
    PRUEFE(!meldetakt_kontakt(&t, &(meldetakt_kontakt_t){ .netz = true, .erreicht = true,
             .ble_bekannt = true, .ble_empfang = false, .gemeldet = 20.0f }),
           "Anmeldung ohne Empfang: kein Wechsel");
    PRUEFE(!t.ble_regelt, "ohne bestaetigten Empfang weiter WLAN");

    // --- Wechsel auf BLE -------------------------------------------------------
    meldetakt_kontakt_t k = antwort(true, 0);
    PRUEFE(meldetakt_kontakt(&t, &k), "Empfang bestaetigt: Wechsel gemeldet");
    PRUEFE(t.ble_regelt, "BLE regelt");
    PRUEFE(meldetakt_wlan_abstand_s(&t) == 900, "ohne Vorgabe WLAN alle 900 s");
    PRUEFE(t.seit_wlan_ms == 0, "Kontakt setzt den Zaehler zurueck");
    PRUEFE(!meldetakt_wlan_noetig(&t, true, 25.0f), "im BLE-Betrieb loest Aenderung kein WLAN aus");
    PRUEFE(meldetakt_bild_noetig(&t, true, 20.0f), "BLE: erstes Bild, wenn noch keins vermerkt");
    meldetakt_bild_gezeigt(&t, 20.0f);
    PRUEFE(!meldetakt_bild_noetig(&t, true, 20.15f), "BLE: 0,15 K kein neues Bild");
    PRUEFE(meldetakt_bild_noetig(&t, true, 19.8f), "BLE: 0,2 K neues Bild");
    PRUEFE(!meldetakt_bild_noetig(&t, false, NAN), "BLE: ohne Messung kein Bild");
    meldetakt_gutschreiben(&t, 0, 899);
    PRUEFE(!meldetakt_wlan_noetig(&t, true, 20.0f), "BLE: nach 899 s noch kein WLAN");
    meldetakt_gutschreiben(&t, 1000, 0);
    PRUEFE(meldetakt_wlan_noetig(&t, true, 20.0f), "BLE: nach 900 s WLAN");

    // Vorgaben der Heizung werden begrenzt
    k = antwort(true, 100);   meldetakt_kontakt(&t, &k);
    PRUEFE(meldetakt_wlan_abstand_s(&t) == 240, "Vorgabe 100 s wird auf 240 s angehoben");
    k = antwort(true, 99999); meldetakt_kontakt(&t, &k);
    PRUEFE(meldetakt_wlan_abstand_s(&t) == 3600, "Vorgabe 99999 s wird auf 3600 s begrenzt");
    k = antwort(true, 1200);  meldetakt_kontakt(&t, &k);
    PRUEFE(meldetakt_wlan_abstand_s(&t) == 1200, "Vorgabe 1200 s gilt");
    t.wlan_takt_s = 7;        // beschaedigter RTC-Wert
    PRUEFE(meldetakt_wlan_abstand_s(&t) == 240, "unsinniger RTC-Wert landet in den Grenzen");
    k = antwort(true, 0);     meldetakt_kontakt(&t, &k);

    // --- Hotspot zeitweise weg im BLE-Betrieb: BLE laeuft weiter ------------
    PRUEFE(!meldetakt_alter_kontakt_gilt(&t), "nach geglueckter Verbindung gilt der frische Kontakt");
    meldetakt_kontakt_t weg = { .netz = false, .erreicht = false, .gemeldet = 20.0f };
    PRUEFE(!meldetakt_kontakt(&t, &weg), "kein Netz: Betriebsart bleibt");
    PRUEFE(meldetakt_alter_kontakt_gilt(&t), "einzelner WLAN-Aussetzer: Bild behaelt den letzten Stand");
    PRUEFE(!meldetakt_kontakt(&t, &weg), "kein Netz: Betriebsart bleibt");
    PRUEFE(!meldetakt_alter_kontakt_gilt(&t), "zweiter Aussetzer in Folge: Bild sagt keine Verbindung");
    for (int i = 3; i <= 4; i++) PRUEFE(!meldetakt_kontakt(&t, &weg), "kein Netz: Betriebsart bleibt");
    PRUEFE(t.ble_regelt && meldetakt_wlan_abstand_s(&t) == 900, "nach 4 Fehlanlaeufen WLAN weiter alle 900 s");
    meldetakt_kontakt(&t, &weg);
    PRUEFE(t.ble_regelt && !meldetakt_sparbetrieb(&t) && meldetakt_schlaf_s(&t) == 60,
           "BLE-Betrieb: nie Sparbetrieb, BLE weiter jede Minute (Heizung verwirft nach 600 s)");
    PRUEFE(meldetakt_wlan_abstand_s(&t) == 3600, "BLE-Betrieb nach 5 Fehlanlaeufen: WLAN nur noch stuendlich");
    PRUEFE(!meldetakt_wlan_noetig(&t, true, 30.0f), "auch dann loest Aenderung kein WLAN aus");
    k = antwort(true, 0);
    meldetakt_kontakt(&t, &k);
    PRUEFE(meldetakt_wlan_abstand_s(&t) == 900 && !meldetakt_alter_kontakt_gilt(&t),
           "erster Kontakt: wieder alle 900 s");

    // --- Heizung weg im WLAN-Betrieb: Sparbetrieb nach 5 wie bisher ----------
    {
        meldetakt_t w; meldetakt_anfang(&w);
        for (int i = 1; i <= 4; i++) meldetakt_kontakt(&w, &weg);
        PRUEFE(!meldetakt_sparbetrieb(&w) && !meldetakt_alter_kontakt_gilt(&w),
               "WLAN-Betrieb: nach 4 Fehlanlaeufen noch kein Sparbetrieb, kein altes Bild");
        meldetakt_kontakt(&w, &weg);
        PRUEFE(meldetakt_sparbetrieb(&w) && meldetakt_schlaf_s(&w) == 600,
               "WLAN-Betrieb: nach 5 Fehlanlaeufen Sparbetrieb 600 s");
        meldetakt_kontakt_t da = { .netz = true, .erreicht = true, .ble_bekannt = true,
                                   .ble_empfang = false, .gemeldet = 20.0f };
        meldetakt_kontakt(&w, &da);
        PRUEFE(!meldetakt_sparbetrieb(&w) && meldetakt_schlaf_s(&w) == 60, "erster Kontakt beendet den Sparbetrieb");
    }

    // Netz da, aber Heizung antwortet nicht (HTTP-Fehler): Betriebsart bleibt
    meldetakt_kontakt_t stumm = { .netz = true, .erreicht = false, .gemeldet = 20.0f };
    PRUEFE(!meldetakt_kontakt(&t, &stumm) && t.ble_regelt, "Heizung stumm: BLE bleibt");

    // --- Heizung empfaengt nicht mehr: zurueck auf WLAN ----------------------
    k = antwort(false, 900);
    PRUEFE(meldetakt_kontakt(&t, &k), "Empfang weg: Wechsel gemeldet");
    PRUEFE(!t.ble_regelt && meldetakt_wlan_abstand_s(&t) == 240, "zurueck auf WLAN alle 240 s");

    // --- eigenes BLE-Senden scheitert ---------------------------------------
    k = antwort(true, 0); meldetakt_kontakt(&t, &k);
    PRUEFE(!meldetakt_ble_ergebnis(&t, false), "1. Fehlschlag: noch BLE");
    PRUEFE(!meldetakt_ble_ergebnis(&t, true), "Erfolg setzt zurueck");
    PRUEFE(!meldetakt_ble_ergebnis(&t, false) && !meldetakt_ble_ergebnis(&t, false), "2 Fehlschlaege: noch BLE");
    PRUEFE(meldetakt_ble_ergebnis(&t, false), "3. Fehlschlag in Folge: zurueck auf WLAN");
    PRUEFE(!t.ble_regelt, "nach 3 Fehlschlaegen WLAN");
    k = antwort(true, 0); meldetakt_kontakt(&t, &k);
    PRUEFE(!t.ble_regelt, "solange das Senden scheitert, hilft auch eine Bestaetigung nicht");
    meldetakt_ble_ergebnis(&t, true);
    meldetakt_kontakt(&t, &k);
    PRUEFE(t.ble_regelt, "nach erfolgreichem Senden wieder BLE");

    // --- Saettigung ----------------------------------------------------------
    t.seit_wlan_ms = UINT32_MAX - 10;
    meldetakt_gutschreiben(&t, 1000, 600);
    PRUEFE(t.seit_wlan_ms == UINT32_MAX, "Zaehler laeuft nicht ueber");

    // --- Ablauf ueber Stunden ------------------------------------------------
    // Kaltstart im Gartenhaus, P4 empfaengt per BLE: Nach dem ersten vollen
    // Aufwachen (Anmeldung, noch kein Paket) regelt WLAN, ab dem zweiten
    // (240 s spaeter, Pakete kamen an) BLE. Danach WLAN alle 15 min.
    meldetakt_anfang(&t);
    meldetakt_kontakt_t anmeldung = { .netz = true, .erreicht = true, .ble_bekannt = true,
                                      .ble_empfang = false, .gemeldet = 20.0f };
    meldetakt_kontakt(&t, &anmeldung);                   // Kaltstart: volles Aufwachen
    meldetakt_gutschreiben(&t, 8000, meldetakt_schlaf_s(&t));
    k = antwort(true, 900);
    int volle = 0, wach_s = 68;                          // erste Minute schon vorbei
    int erstes_ble = -1;
    uint32_t groesster_abstand = 0, seit = 0;
    for (int min = 1; min <= 6 * 60; min++) {
        const bool voll = aufwachen(&t, 20.0f + (min % 7) * 0.05f, true, &k);
        seit += 60;
        if (voll) {
            volle++;
            if (seit > groesster_abstand && erstes_ble >= 0) groesster_abstand = seit;
            seit = 0;
        }
        if (t.ble_regelt && erstes_ble < 0) erstes_ble = min;
        wach_s += 60;
    }
    (void)wach_s;
    PRUEFE(erstes_ble > 0 && erstes_ble <= 4, "BLE regelt spaetestens ab dem zweiten vollen Aufwachen");
    printf("       volle Aufwachen in 6 h: %d, groesster Abstand %u s\n", volle, (unsigned)groesster_abstand);
    PRUEFE(volle >= 23 && volle <= 26, "BLE-Betrieb: rund 24 WLAN-Kontakte in 6 h (alle 15 min)");
    PRUEFE(groesster_abstand <= 960, "BLE-Betrieb: nie laenger als 16 min ohne WLAN");

    // Dasselbe mit einer Heizung ohne BLE-Empfang: alle 240 s WLAN.
    meldetakt_anfang(&t);
    volle = 0;
    for (int min = 1; min <= 60; min++) if (aufwachen(&t, 20.0f, true, &alt)) volle++;
    PRUEFE(volle >= 14 && volle <= 16, "ohne BLE-Empfang: WLAN alle 4 min");

    printf("=== Meldetakt: %s (%d Fehler) ===\n", fehler ? "FEHLER" : "alles OK", fehler);
    return fehler ? 1 : 0;
}
