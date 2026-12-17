#include "tankstand.h"
#include "settings.h"
#include "verbrauch.h"
#include "bluewire.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "nvs.h"
#include <math.h>
#include <string.h>

// Kleine statische Struktur; keine weiteren Tasks, Puffer oder NVS-Timer.
static StaticSemaphore_t s_lock_storage;
static SemaphoreHandle_t s_lock;
static bool s_bekannt, s_waage_gesehen, s_gewicht_ok;
static double s_liter, s_huebe, s_gewicht, s_gesichert;
static int64_t s_gewicht_us, s_save_us;
static int64_t s_retry_ab_us;
static int64_t s_angewandt_us = -1;
static uint64_t s_cfg_signatur;
static uint32_t s_revision;
static tank_quelle_t s_gewicht_quelle;
static char s_gewicht_id[TANK_WAAGE_ID_LEN];
// Maximal vier Identitaeten, keine fremden Messwerte; kein Heap/Task pro Waage.
static struct { char id[TANK_WAAGE_ID_LEN], name[TANK_WAAGE_NAME_LEN]; int64_t gesehen_us; } s_waagen[TANK_WAAGEN_MAX];
static verbrauch_t s_zyklus;
static bool s_zyklus_bekannt, s_zyklus_aktiv, s_zyklus_teilweise, s_erste_antwort, s_ereignis;
static double s_zyklus_basis, s_zyklus_offset, s_zyklus_gesichert;
static int64_t s_luecken_basis, s_luecken_offset;
// Anzeige bleibt auch waehrend eines NVS-Commits stabil. Die kurze Kopie
// braucht auf dem P4 32 Byte + portMUX, keinen weiteren Task oder Heap.
static verbrauch_t s_verbrauch_anzeige;
static portMUX_TYPE s_anzeige_mux = portMUX_INITIALIZER_UNLOCKED;

static void verbrauch_anzeige_setzen(void) {
    portENTER_CRITICAL(&s_anzeige_mux);
    s_verbrauch_anzeige = s_zyklus;
    portEXIT_CRITICAL(&s_anzeige_mux);
}

typedef struct {
    uint32_t version, bekannt, ml, revision;
    double zyklus_huebe;
    int64_t luecken_us;
    uint32_t flags;
} tank_record_t;

static bool sperren(void) { return s_lock && xSemaphoreTake(s_lock, pdMS_TO_TICKS(25)) == pdTRUE; }
static void frei(void) { xSemaphoreGive(s_lock); }

static void kapazitaet_anwenden(const settings_t *cfg) {
    if (!tank_kapazitaet_gueltig(cfg->tank_kapazitaet_ml) || !isfinite(s_liter) ||
        s_liter > cfg->tank_kapazitaet_ml / 1000.0) {
        // Absoluten Stand behalten, aber keine fiktiven 100 % eines kleineren
        // Tanks daraus machen. Manuell bestaetigen oder neu wiegen.
        s_bekannt = false;
        s_waage_gesehen = false;
    }
}

static uint32_t liter_sichern_ml(double liter) {
    const double begrenzt = fmax(0, fmin(TANK_KAPAZITAET_MAX_ML / 1000.0, liter));
    uint32_t ml = (uint32_t)floor(begrenzt * 1000.0);
    // Multiplikationsrundung kann genau vor einer ml-Grenze nach oben runden.
    // Rueckvergleich verhindert, dass ein gesperrter Stand nach Boot frei ist.
    if (ml && ml / 1000.0 > begrenzt) ml--;
    else if (ml < TANK_KAPAZITAET_MAX_ML && (ml + 1) / 1000.0 <= begrenzt) ml++;
    return ml;
}

static esp_err_t schreiben(double liter, bool bekannt) {
    // Milliliter abrunden: Rundung darf keine Reserve vortaeuschen.
    tank_record_t record;
    memset(&record, 0, sizeof(record)); // Auch Struktur-Padding bleibt definiert.
    record.version = 2;
    record.bekannt = bekannt;
    record.ml = liter_sichern_ml(liter);
    record.revision = s_revision;
    record.zyklus_huebe = s_zyklus.huebe;
    record.luecken_us = s_zyklus.luecken_us;
    record.flags = (s_zyklus_aktiv ? 1 : 0) | (s_zyklus_bekannt ? 2 : 0) | (s_zyklus_teilweise ? 4 : 0);
    nvs_handle_t h;
    esp_err_t err = nvs_open("tank", NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_blob(h, "stand", &record, sizeof(record));
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err == ESP_OK) {
        s_gesichert = liter;
        s_zyklus_gesichert = s_zyklus.huebe;
        s_ereignis = false;
        s_save_us = esp_timer_get_time();
        s_retry_ab_us = 0;
    }
    return err;
}

static tank_sperre_t waage_anwenden(const settings_t *cfg) {
    kapazitaet_anwenden(cfg);
    const int64_t now = esp_timer_get_time();
    const tank_quelle_t quelle = settings_tankquelle(cfg);
    const bool identisch = quelle != TANK_QUELLE_MANUELL && s_gewicht_quelle == quelle &&
        (quelle != TANK_QUELLE_DIREKT || !strcmp(s_gewicht_id, cfg->tank_waage_id));
    const bool frisch = identisch && tank_ist_frisch(s_gewicht_ok, s_gewicht_us, now);
    if (cfg->tank_waage && !identisch) s_waage_gesehen = false;
    const double liter = tank_waage_liter(s_gewicht, cfg->tank_tara_g, cfg->tank_dichte_g_l, cfg->tank_kapazitaet_ml);
    const uint64_t signatur = ((uint64_t)cfg->tank_kapazitaet_ml << 32) |
                             ((uint64_t)cfg->tank_tara_g << 16) |
                             ((uint64_t)cfg->tank_dichte_g_l << 3) |
                             (uint64_t)quelle | (cfg->tank_tara_gueltig ? UINT64_C(4) : 0);
    // Nur Quelle/Tara/Dichte aendern die Umrechnung. Eine reine Tankgroessen-
    // Aenderung darf denselben alten Rohwert nicht erneut anwenden und damit
    // den seitdem verbrauchten Diesel wieder auf den Vorrat aufschlagen.
    const uint64_t umrechnung_mask = UINT64_C(0xffffffff);
    const bool umrechnung_neu = ((s_cfg_signatur ^ signatur) & umrechnung_mask) != 0;
    if (cfg->tank_waage && umrechnung_neu) {
        // Ein Stand unter alter Tara/Dichte ist unter der neuen Kalibrierung
        // nicht bestaetigt. Ein veralteter Rohwert darf ihn nicht freigeben.
        s_waage_gesehen = false;
        if ((s_cfg_signatur & UINT64_C(3)) && ((s_cfg_signatur ^ signatur) & (umrechnung_mask & ~UINT64_C(3))) &&
            !(cfg->tank_tara_gueltig && frisch && liter >= 0)) {
            s_bekannt = false;
        }
    }
    if (cfg->tank_waage && cfg->tank_tara_gueltig && frisch && liter >= 0 &&
        (s_angewandt_us != s_gewicht_us || umrechnung_neu)) {
        s_liter = liter;
        s_bekannt = s_waage_gesehen = true;
        s_angewandt_us = s_gewicht_us;
    }
    s_cfg_signatur = signatur;
    if (!cfg->tank_tara_gueltig) return TANK_TARA_FEHLT;
    if (!frisch) return TANK_WAAGE_FEHLT;
    return liter < 0 ? TANK_WAAGE_UEBER_KAPAZITAET : TANK_FREI;
}

void tankstand_init(void) {
    s_lock = xSemaphoreCreateMutexStatic(&s_lock_storage);
    s_liter = s_huebe = s_gesichert = s_gewicht = 0;
    s_bekannt = s_waage_gesehen = s_gewicht_ok = false;
    s_angewandt_us = -1;
    s_revision = 0;
    s_gewicht_quelle = TANK_QUELLE_MANUELL;
    memset(s_gewicht_id, 0, sizeof(s_gewicht_id));
    memset(s_waagen, 0, sizeof(s_waagen));
    s_cfg_signatur = 0;
    s_zyklus = (verbrauch_t){0};
    s_zyklus_bekannt = s_zyklus_aktiv = s_zyklus_teilweise = s_ereignis = false;
    s_erste_antwort = true;
    s_zyklus_basis = s_zyklus_offset = s_zyklus_gesichert = 0;
    s_luecken_basis = s_luecken_offset = 0;
    s_gewicht_us = s_save_us = s_retry_ab_us = 0;
    nvs_handle_t h;
    if (nvs_open("tank", NVS_READONLY, &h) == ESP_OK) {
        tank_record_t record = {0};
        size_t len = sizeof(record);
        if (nvs_get_blob(h, "stand", &record, &len) == ESP_OK && len == sizeof(record) &&
            record.version == 2 && record.bekannt <= 1 && record.ml <= TANK_KAPAZITAET_MAX_ML && record.flags <= 7 &&
            isfinite(record.zyklus_huebe) && record.zyklus_huebe >= 0 && record.zyklus_huebe <= 1e12 &&
            record.luecken_us >= 0 && record.luecken_us <= 366000000000000LL) {
            s_liter = s_gesichert = record.ml / 1000.0;
            s_bekannt = record.bekannt;
            s_revision = record.revision;
            s_zyklus.huebe = s_zyklus_offset = s_zyklus_gesichert = record.zyklus_huebe;
            s_zyklus.luecken_us = s_luecken_offset = record.luecken_us;
            s_zyklus_aktiv = (record.flags & 1) != 0;
            s_zyklus_bekannt = (record.flags & 2) != 0;
            s_zyklus_teilweise = (record.flags & 4) != 0 || s_zyklus_aktiv;
        }
        nvs_close(h);
    }
    const settings_t cfg = settings_get();
    kapazitaet_anwenden(&cfg);
    verbrauch_anzeige_setzen();
}

tankstand_t tankstand_get(void) {
    settings_t cfg = settings_get();
    tankstand_t t = { .waage = cfg.tank_waage, .tara_gueltig = cfg.tank_tara_gueltig,
                     .kapazitaet_ml = cfg.tank_kapazitaet_ml, .quelle = settings_tankquelle(&cfg),
                     .sperre = TANK_UNBEKANNT };
    if (!sperren()) return t; // Speicherzugriff/Commit gerade belegt: kein neuer Start.
    cfg = settings_get();
    t.waage = cfg.tank_waage;
    t.quelle = settings_tankquelle(&cfg);
    memcpy(t.waage_id, cfg.tank_waage_id, sizeof(t.waage_id));
    const bool identisch = t.quelle != TANK_QUELLE_MANUELL && t.quelle == s_gewicht_quelle &&
        (t.quelle != TANK_QUELLE_DIREKT || !strcmp(t.waage_id, s_gewicht_id));
    t.gewicht_us = identisch ? s_gewicht_us : 0;
    t.tara_gueltig = cfg.tank_tara_gueltig;
    t.kapazitaet_ml = cfg.tank_kapazitaet_ml;
    const tank_sperre_t waagenstatus = waage_anwenden(&cfg);
    t.waage_frisch = waagenstatus == TANK_FREI;
    t.brutto_kg = identisch ? s_gewicht : 0;
    t.netto_kg = identisch ? fmax(0, s_gewicht - cfg.tank_tara_g / 1000.0) : 0;
    t.bekannt = s_bekannt;
    if (cfg.tank_waage && !cfg.tank_tara_gueltig) { t.bekannt = false; t.sperre = TANK_TARA_FEHLT; }
    else if (cfg.tank_waage && !s_waage_gesehen) { t.bekannt = false; t.sperre = waagenstatus; }
    else if (t.bekannt) t.sperre = tank_reserve_frei(true, s_liter, cfg.tank_kapazitaet_ml) ? TANK_FREI : TANK_RESERVE;
    t.liter = s_liter;
    t.start_ok = t.bekannt && t.sperre == TANK_FREI;
    t.revision = s_revision;
    t.zyklus_bekannt = s_zyklus_bekannt;
    t.zyklus_teilweise = s_zyklus_teilweise;
    int64_t luecken = s_zyklus.luecken_us;
    const int64_t ausfall = esp_timer_get_time() - s_zyklus.letzter_us;
    if (s_zyklus_aktiv && s_zyklus.bekannt && ausfall > 2000000) t.zyklus_teilweise = true;
    if (s_zyklus_aktiv && s_zyklus.bekannt && ausfall > 2000000) luecken += ausfall;
    t.zyklus_luecken_s = (uint32_t)(luecken / 1000000);
    frei();
    return t;
}

void tankstand_erfassen(const verbrauch_t *gesamt, uint8_t run_state) {
    if (!gesamt) return;
    const double huebe = gesamt->huebe;
    if (!isfinite(huebe) || huebe < 0) return;
    if (!sperren()) return;
    const settings_t cfg = settings_get();
    kapazitaet_anwenden(&cfg);
    if (huebe >= s_huebe && s_bekannt) {
        const double delta_l = (huebe - s_huebe) * cfg.pumpe_ml1000_dml / 10000000.0;
        s_liter = fmax(0, s_liter - delta_l);
    }
    const bool aktiv = run_state >= BLUEWIRE_RS_START && run_state <= BLUEWIRE_RS_COOLDOWN;
    const double vorher = s_huebe;
    s_huebe = huebe;
    if (aktiv && !s_zyklus_aktiv) {
        s_zyklus_offset = 0;
        s_zyklus_basis = vorher;
        s_luecken_offset = 0;
        s_luecken_basis = gesamt->luecken_us;
        s_zyklus_bekannt = true;
        s_zyklus_teilweise = s_erste_antwort || run_state != BLUEWIRE_RS_START ||
            gesamt->letzter_us - s_zyklus.letzter_us > 2000000;
        s_ereignis = true;
    }
    double session_huebe = s_zyklus.huebe;
    int64_t session_luecken = s_zyklus.luecken_us;
    if (aktiv || (!s_erste_antwort && s_zyklus_aktiv)) {
        session_huebe = s_zyklus_offset + fmax(0, huebe - s_zyklus_basis);
        session_luecken = s_luecken_offset + (gesamt->luecken_us - s_luecken_basis);
        if (s_zyklus_aktiv && session_luecken > s_zyklus.luecken_us) s_zyklus_teilweise = true;
    }
    if (s_zyklus_aktiv != aktiv) s_ereignis = true;
    s_zyklus_aktiv = aktiv;
    s_erste_antwort = false;
    s_zyklus = *gesamt; // Rate auch beim Vorfuellen sichtbar; Menge nur Heizzyklus.
    s_zyklus.huebe = session_huebe;
    s_zyklus.luecken_us = session_luecken;
    verbrauch_anzeige_setzen();
    frei();
}

verbrauch_t tankstand_verbrauch(void) {
    portENTER_CRITICAL(&s_anzeige_mux);
    const verbrauch_t v = s_verbrauch_anzeige;
    portEXIT_CRITICAL(&s_anzeige_mux);
    return v;
}

static bool quelle_passt(const settings_t *cfg, tank_quelle_t quelle, const char *id) {
    return settings_tankquelle(cfg) == quelle &&
        (quelle != TANK_QUELLE_DIREKT || (id && !strcmp(cfg->tank_waage_id, id)));
}

static void gewicht_uebernehmen(const settings_t *cfg, tank_quelle_t quelle, const char *id, double kg, bool gueltig) {
    // Aufrufer hat unter demselben Tankmutex Transport und MAC geprueft.
    s_gewicht_quelle = quelle;
    if (id) memcpy(s_gewicht_id, id, sizeof(s_gewicht_id));
    else s_gewicht_id[0] = 0;
    s_gewicht_ok = gueltig;
    if (gueltig) {
        s_gewicht = kg;
        s_gewicht_us = esp_timer_get_time();
    } // Ausfall ist kein leerer Tank und kein frischer 0-kg-Wert.
    waage_anwenden(cfg);
}

void tankstand_gewicht(double kg, bool gueltig) {
    if (!sperren()) return;
    const settings_t cfg = settings_get();
    if (quelle_passt(&cfg, TANK_QUELLE_MQTT, NULL))
        gewicht_uebernehmen(&cfg, TANK_QUELLE_MQTT, NULL, kg,
            gueltig && isfinite(kg) && kg >= 0 && kg <= TANK_GEWICHT_MAX_KG);
    frei();
}

esp_err_t tankstand_waage_melden(const char *id, const char *name, bool messung,
    double kg, bool gueltig, bool *ausgewaehlt) {
    char normal[TANK_WAAGE_ID_LEN];
    if (ausgewaehlt) *ausgewaehlt = false;
    if (!tank_waage_id_lesen(id, normal) || (name && strlen(name) >= TANK_WAAGE_NAME_LEN) ||
        (messung && gueltig && (!isfinite(kg) || kg < 0 || kg > TANK_GEWICHT_MAX_KG))) return ESP_ERR_INVALID_ARG;
    if (!sperren()) return ESP_ERR_TIMEOUT;
    const settings_t cfg = settings_get();
    const bool gewaehlt = quelle_passt(&cfg, TANK_QUELLE_DIREKT, normal);
    int platz = -1;
    int64_t aeltester = INT64_MAX;
    for (unsigned i = 0; i < TANK_WAAGEN_MAX; ++i) {
        if (!strcmp(s_waagen[i].id, normal)) { platz = (int)i; break; }
        // Den ausgewaehlten Kandidaten nie durch eine fremde Anmeldung verdraengen.
        if (!(settings_tankquelle(&cfg) == TANK_QUELLE_DIREKT && !strcmp(s_waagen[i].id, cfg.tank_waage_id)) && s_waagen[i].gesehen_us < aeltester) {
            aeltester = s_waagen[i].gesehen_us; platz = (int)i;
        }
    }
    if (platz >= 0) {
        if (strcmp(s_waagen[platz].id, normal)) s_waagen[platz].name[0] = 0;
        memcpy(s_waagen[platz].id, normal, sizeof(normal));
        if (name && *name) {
            strncpy(s_waagen[platz].name, name, TANK_WAAGE_NAME_LEN - 1);
            s_waagen[platz].name[TANK_WAAGE_NAME_LEN - 1] = 0;
        } else if (strcmp(s_waagen[platz].name, "") == 0) strcpy(s_waagen[platz].name, "Tankwaage");
        s_waagen[platz].gesehen_us = esp_timer_get_time();
    }
    if (messung && gewaehlt) gewicht_uebernehmen(&cfg, TANK_QUELLE_DIREKT, normal, kg, gueltig);
    if (ausgewaehlt) *ausgewaehlt = gewaehlt;
    frei();
    return ESP_OK;
}

esp_err_t tankstand_waagen_liste(tank_waage_info_t *liste, size_t max, size_t *anzahl) {
    if (!anzahl || (!liste && max)) return ESP_ERR_INVALID_ARG;
    *anzahl = 0;
    if (!sperren()) return ESP_ERR_TIMEOUT;
    const settings_t cfg = settings_get();
    const int64_t jetzt = esp_timer_get_time();
    for (unsigned i = 0; i < TANK_WAAGEN_MAX && *anzahl < max; ++i) {
        if (!*s_waagen[i].id) continue;
        tank_waage_info_t *w = &liste[(*anzahl)++];
        memcpy(w->id, s_waagen[i].id, sizeof(w->id));
        memcpy(w->name, s_waagen[i].name, sizeof(w->name));
        w->alter_s = (uint32_t)((jetzt - s_waagen[i].gesehen_us) / 1000000);
        w->ausgewaehlt = quelle_passt(&cfg, TANK_QUELLE_DIREKT, w->id);
    }
    frei();
    return ESP_OK;
}

esp_err_t tankstand_manuell(double liter, bool nachfuellen, uint32_t revision) {
    if (!isfinite(liter) || liter < 0 || liter > TANK_KAPAZITAET_MAX_ML / 1000.0) return ESP_ERR_INVALID_ARG;
    if (!sperren()) return ESP_ERR_TIMEOUT;
    const settings_t cfg = settings_get();
    kapazitaet_anwenden(&cfg);
    if (cfg.tank_waage || !tank_kapazitaet_gueltig(cfg.tank_kapazitaet_ml) ||
        liter > cfg.tank_kapazitaet_ml / 1000.0) { frei(); return ESP_ERR_INVALID_ARG; }
    if (revision != s_revision) { frei(); return ESP_ERR_INVALID_STATE; }
    double neu = liter;
    if (nachfuellen && !tank_nachfuellen(s_bekannt, s_liter, liter, cfg.tank_kapazitaet_ml, &neu)) { frei(); return ESP_ERR_INVALID_ARG; }
    // Erst dauerhaft sichern, dann freigeben. Ein Flashfehler fuellt keinen Tank.
    s_revision++;
    esp_err_t err = schreiben(neu, true);
    if (err != ESP_OK) s_revision--;
    if (err == ESP_OK) { s_liter = neu; s_bekannt = true; }
    frei();
    return err;
}

void tankstand_sichern(void) {
    if (!sperren()) return;
    const settings_t cfg = settings_get();
    kapazitaet_anwenden(&cfg);
    const int64_t now = esp_timer_get_time();
    const double reserve_l = cfg.tank_kapazitaet_ml / 20000.0;
    const bool grenze = (s_gesichert >= reserve_l) != (s_liter >= reserve_l);
    if (now >= s_retry_ab_us && (s_bekannt || s_zyklus_bekannt) && (s_ereignis || grenze ||
        ((fabs(s_liter - s_gesichert) >= 0.05 || fabs(s_zyklus.huebe - s_zyklus_gesichert) * cfg.pumpe_ml1000_dml / 10000000.0 >= 0.05)
          && now - s_save_us >= 60000000))) {
        if (schreiben(s_liter, s_bekannt) != ESP_OK) {
            // Kein neuer Flashversuch in jeder Bus-Runde, wenn NVS gestoert ist.
            s_retry_ab_us = now + 5000000;
            ESP_LOGW("tank", "Tankstand konnte nicht gesichert werden");
        }
    }
    frei();
}

const char *tankstand_sperrtext(tank_sperre_t sperre) {
    switch (sperre) {
    case TANK_RESERVE: return "Start gesperrt: Tank unter 5 %";
    case TANK_TARA_FEHLT: return "Start gesperrt: Tankleergewicht fehlt";
    case TANK_WAAGE_FEHLT: return "Start gesperrt: Warte auf Tankwaage";
    case TANK_WAAGE_UEBER_KAPAZITAET: return "Start gesperrt: Waagenwert über Tankgröße";
    case TANK_UNBEKANNT: return "Start gesperrt: Tankinhalt eintragen";
    default: return "";
    }
}

void tankstand_vor_neustart_sichern(void) {
    if (!sperren()) return;
    if ((s_bekannt || s_zyklus_bekannt) && schreiben(s_liter, s_bekannt) != ESP_OK)
        ESP_LOGW("tank", "Letzter Tank-/Verbrauchsstand nicht gesichert");
    frei();
}

static esp_err_t quelle_setzen(tank_quelle_t quelle, const char *id, uint16_t tara_g, bool tara_gueltig, uint32_t kapazitaet_ml, bool kompatibel) {
    if (tara_g > 30000 || !tank_kapazitaet_gueltig(kapazitaet_ml)) return ESP_ERR_INVALID_ARG;
    if (!sperren()) return ESP_ERR_TIMEOUT;
    const settings_t vorher = settings_get();
    char normal[TANK_WAAGE_ID_LEN] = {0};
    if (kompatibel) {
        quelle = quelle == TANK_QUELLE_MANUELL ? TANK_QUELLE_MANUELL :
            (vorher.tank_waage ? settings_tankquelle(&vorher) : TANK_QUELLE_MQTT);
        id = vorher.tank_waage_id;
    }
    if (quelle < TANK_QUELLE_MANUELL || quelle > TANK_QUELLE_DIREKT ||
        (quelle == TANK_QUELLE_DIREKT && !tank_waage_id_lesen(id, normal)) ||
        (quelle != TANK_QUELLE_DIREKT && id && *id && !tank_waage_id_lesen(id, normal))) { frei(); return ESP_ERR_INVALID_ARG; }
    const bool waage = quelle != TANK_QUELLE_MANUELL;
    const bool neue_quelle = settings_tankquelle(&vorher) != quelle ||
        (quelle == TANK_QUELLE_DIREKT && strcmp(vorher.tank_waage_id, normal));
    waage_anwenden(&vorher);
    if (!waage && vorher.tank_waage && !s_waage_gesehen) {
        // Insbesondere nach einem Boot oder einer unbestaetigten Kalibrierung
        // keinen alten Waagenstand als manuell bestaetigten Inhalt uebernehmen.
        s_bekannt = false;
    }
    const bool anders = neue_quelle || strcmp(vorher.tank_waage_id, normal) || vorher.tank_tara_g != tara_g ||
                        vorher.tank_tara_gueltig != tara_gueltig || vorher.tank_kapazitaet_ml != kapazitaet_ml;
    if (!anders) { frei(); return ESP_OK; }
    const bool neu_bekannt = s_bekannt && s_liter <= kapazitaet_ml / 1000.0;
    // Konfigurationswechsel invalidieren alte Nachfuell-Formulare ebenfalls.
    // Den absoluten Vorrat und konservative Invalidierung VOR den Settings
    // sichern, damit ein Stromausfall keinen hoeheren Altstand reaktiviert.
    s_revision++;
    esp_err_t err = schreiben(s_liter, neu_bekannt);
    if (err != ESP_OK) { s_revision--; frei(); return err; }
    s_bekannt = neu_bekannt;
    if (err == ESP_OK) err = settings_set_tankquelle_id(quelle, normal, tara_g, tara_gueltig, kapazitaet_ml);
    if (err == ESP_OK) {
        if (neue_quelle) {
            s_gewicht_ok = s_waage_gesehen = false;
            s_gewicht_us = 0;
            s_angewandt_us = -1;
            s_gewicht_quelle = TANK_QUELLE_MANUELL;
            s_gewicht_id[0] = 0;
        }
        const settings_t cfg = settings_get();
        waage_anwenden(&cfg);
    }
    frei();
    return err;
}

esp_err_t tankstand_quelle_waehlen(tank_quelle_t quelle, const char *id, uint16_t tara_g, bool tara_gueltig, uint32_t kapazitaet_ml) {
    return quelle_setzen(quelle, id, tara_g, tara_gueltig, kapazitaet_ml, false);
}
esp_err_t tankstand_quelle_setzen(bool waage, uint16_t tara_g, bool tara_gueltig, uint32_t kapazitaet_ml) {
    return quelle_setzen(waage ? TANK_QUELLE_MQTT : TANK_QUELLE_MANUELL, NULL, tara_g, tara_gueltig, kapazitaet_ml, true);
}
