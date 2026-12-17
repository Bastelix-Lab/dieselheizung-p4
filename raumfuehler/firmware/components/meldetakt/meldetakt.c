// Meldetakt des Raumfuehlers — siehe meldetakt.h.
#include "meldetakt.h"

void meldetakt_anfang(meldetakt_t *t) {
    const meldetakt_t anfang = MELDETAKT_ANFANG;
    *t = anfang;
}

bool meldetakt_sparbetrieb(const meldetakt_t *t) {
    // Im BLE-Betrieb nie: Wuerden die Kurzmessungen ausgelassen, kaeme auch
    // nur noch alle 10 min ein BLE-Paket, und die Heizung verloere den Wert.
    return !t->ble_regelt && t->ohne_netz >= MELDETAKT_OHNE_NETZ_BIS_SPAR;
}

uint32_t meldetakt_schlaf_s(const meldetakt_t *t) {
    return meldetakt_sparbetrieb(t) ? MELDETAKT_SPAR_S : MELDETAKT_KURZ_S;
}

static uint16_t takt_begrenzen(uint32_t s) {
    if (s == 0) return MELDETAKT_WLAN_BLE_STANDARD_S;
    if (s < MELDETAKT_WLAN_BLE_MIN_S) return MELDETAKT_WLAN_BLE_MIN_S;
    if (s > MELDETAKT_WLAN_BLE_MAX_S) return MELDETAKT_WLAN_BLE_MAX_S;
    return (uint16_t)s;
}

uint32_t meldetakt_wlan_abstand_s(const meldetakt_t *t) {
    if (!t->ble_regelt) return MELDETAKT_WLAN_SPAETESTENS_S;
    // Heizung laengere Zeit nicht per WLAN erreichbar: BLE laeuft weiter,
    // WLAN versucht es nur noch selten (statt jedes Mal 14 s vergeblich).
    if (t->ohne_netz >= MELDETAKT_OHNE_NETZ_BIS_SPAR) return MELDETAKT_WLAN_BLE_MAX_S;
    // Auch ein beschaedigter RTC-Wert landet so in den Grenzen.
    return takt_begrenzen(t->wlan_takt_s);
}

bool meldetakt_wlan_noetig(const meldetakt_t *t, bool messung_ok, float grad) {
    if (t->seit_wlan_ms >= meldetakt_wlan_abstand_s(t) * 1000u) return true;
    // Im BLE-Betrieb sieht die Heizung jede Aenderung schon mit dem
    // naechsten Paket. Ein stummer Sensor loest nie ein volles Aufwachen
    // aus: Es gaebe ohnehin nichts zu melden.
    if (t->ble_regelt || !messung_ok || isnan(grad)) return false;
    if (isnan(t->zuletzt_gemeldet)) return true;
    return fabsf(grad - t->zuletzt_gemeldet) >= MELDETAKT_AB_AENDERUNG_C;
}

bool meldetakt_bild_noetig(const meldetakt_t *t, bool messung_ok, float grad) {
    if (!t->ble_regelt || !messung_ok || isnan(grad)) return false;
    if (isnan(t->angezeigt)) return true;
    return fabsf(grad - t->angezeigt) >= MELDETAKT_BILD_AB_AENDERUNG_C;
}

bool meldetakt_ble_ergebnis(meldetakt_t *t, bool gesendet) {
    if (gesendet) {
        t->ble_fehler = 0;
        return false;
    }
    if (t->ble_fehler < UINT8_MAX) t->ble_fehler++;
    if (t->ble_regelt && t->ble_fehler >= MELDETAKT_BLE_FEHLER_MAX) {
        t->ble_regelt = false;
        return true;
    }
    return false;
}

bool meldetakt_kontakt(meldetakt_t *t, const meldetakt_kontakt_t *k) {
    const bool vorher = t->ble_regelt;
    t->seit_wlan_ms = 0;
    if (!isnan(k->gemeldet)) t->zuletzt_gemeldet = k->gemeldet;   // auch bei Fehlschlag

    if (k->netz) t->ohne_netz = 0;
    else if (t->ohne_netz < UINT16_MAX) t->ohne_netz++;

    // Nur eine Antwort der Heizung entscheidet ueber die Betriebsart. Ist
    // sie gerade nicht erreichbar (Neustart, Funkloch), bleibt es, wie es
    // war: Laeuft BLE, regelt die Heizung womoeglich weiter danach.
    if (k->erreicht) {
        // Wer selbst gerade nicht per BLE senden kann, bleibt bei WLAN, auch
        // wenn die Heizung noch ein Paket von vorhin kennt.
        t->ble_regelt = k->ble_bekannt && k->ble_empfang &&
                        t->ble_fehler < MELDETAKT_BLE_FEHLER_MAX;
        t->wlan_takt_s = takt_begrenzen(k->wlan_takt_s);
    }
    return t->ble_regelt != vorher;
}

bool meldetakt_alter_kontakt_gilt(const meldetakt_t *t) {
    return t->ble_regelt && t->ohne_netz > 0 && t->ohne_netz < MELDETAKT_KONTAKT_HALTEN;
}

void meldetakt_bild_gezeigt(meldetakt_t *t, float grad) {
    t->angezeigt = grad;
}

void meldetakt_gutschreiben(meldetakt_t *t, uint64_t wach_ms, uint32_t schlaf_s) {
    const uint64_t neu = (uint64_t)t->seit_wlan_ms + wach_ms + (uint64_t)schlaf_s * 1000;
    t->seit_wlan_ms = (neu > UINT32_MAX) ? UINT32_MAX : (uint32_t)neu;
}
