#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "nvs.h"
#include "controller.h"
#include "heater_state.h"
#include "zeit.h"
#include "zeitplan.h"
#include "settings.h"

static const char *TAG = "zeitplan";
static const char *NVS_NAMESPACE = "heizung";
static const char *NVS_KEY = "zeitplan";

// Alle 10 s nachsehen, ob eine neue Minute angebrochen ist. Feiner muss es
// nicht sein — der Plan kennt nur ganze Minuten.
#define TAKT_MS         10000

static zeitplan_t s_plan[ZEITPLAN_SLOTS];
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static bool s_erster = true;
static time_t s_letzter_start;
static time_t s_plan_bis;     // gespeicherte Abschaltfrist einer angeforderten Planphase
static bool s_manuell;

static bool frist_speichern(time_t bis) {
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGE(TAG, "Plan-Abschaltfrist nicht speicherbar");
        return false;
    }
    const bool ok = nvs_set_i64(h, "plan_bis", (int64_t)bis) == ESP_OK && nvs_commit(h) == ESP_OK;
    if (!ok) ESP_LOGE(TAG, "Plan-Abschaltfrist nicht gespeichert");
    nvs_close(h);
    return ok;
}

void zeitplan_manuell_uebersteuern(void) {
    portENTER_CRITICAL(&s_mux);
    s_manuell = true;
    portEXIT_CRITICAL(&s_mux);
}


static const char *TAGE_KURZ[7] = { "So", "Mo", "Di", "Mi", "Do", "Fr", "Sa" };

static bool plausibel(const zeitplan_t *z) {
    return z->ein_std < 24 && z->ein_min < 60 &&
           z->aus_std < 24 && z->aus_min < 60 &&
           z->soll_temp >= CTRL_SOLL_MIN && z->soll_temp <= CTRL_SOLL_MAX &&
           (z->tage & ~ZEITPLAN_ALLE) == 0;
}

static void nvs_speichern(void) {
    zeitplan_t kopie[ZEITPLAN_SLOTS];
    portENTER_CRITICAL(&s_mux);
    memcpy(kopie, s_plan, sizeof(kopie));
    portEXIT_CRITICAL(&s_mux);

    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) return;
    if (nvs_set_blob(h, NVS_KEY, kopie, sizeof(kopie)) == ESP_OK) nvs_commit(h);
    nvs_close(h);
}

// --- Schaltlogik -----------------------------------------------------

static void pruefen(void) {
    portENTER_CRITICAL(&s_mux);
    const bool manuell = s_manuell;
    s_manuell = false;
    portEXIT_CRITICAL(&s_mux);
    if (manuell && s_plan_bis) { s_plan_bis = 0; frist_speichern(0); }
    if (settings_get().automatik_aktiv) {
        // Weder Schaltkanten noch alte Abschaltfristen mit lokaler Automatik mischen.
        if (s_plan_bis) { s_plan_bis = 0; frist_speichern(0); }
        s_erster = true;
        return;
    }
    if (!zeit_gueltig()) { s_erster = true; return; }
    const time_t jetzt = time(NULL);
    zeitplan_t plan[ZEITPLAN_SLOTS];
    for (int i = 0; i < ZEITPLAN_SLOTS; i++) plan[i] = zeitplan_get(i);
    zeitplan_lage_t lage;
    zeitplan_berechnen(plan, jetzt, &lage);

    // Kein nachtraeglicher Start beim Boot. Ein alter Ausschaltauftrag
    // bleibt dagegen erhalten: Die Heizung kann den Controller-Reset ueberleben.
    if (!s_erster && lage.start_slot >= 0 && lage.start_zeit != s_letzter_start) {
        const uint8_t soll = plan[lage.start_slot].soll_temp;
        const bool gesichert = frist_speichern(lage.aktiv_bis);
        if (gesichert && controller_post_start_plan(soll)) {
            s_letzter_start = lage.start_zeit;
            s_plan_bis = lage.aktiv_bis;
            ESP_LOGI(TAG, "Plan %d: %u °C, Abschaltfrist %lld",
                     lage.start_slot + 1, soll, (long long)s_plan_bis);
        } else {
            if (gesichert) frist_speichern(s_plan_bis);
            ESP_LOGW(TAG, "Plan-Start noch nicht angenommen (Wartung/Bus/Zustand)");
        }
    }
    if (s_erster && lage.start_slot >= 0) s_letzter_start = lage.start_zeit;
    s_erster = false;
    if (s_plan_bis && jetzt >= s_plan_bis) {
        const heater_state_t hz = heater_state_snapshot();
        const bool bestaetigt = controller_bus_state() == CTRL_BUS_OK &&
            ((hz.run_state == BLUEWIRE_RS_OFF && !hz.on) ||
             (hz.run_state >= BLUEWIRE_RS_STOPACK && hz.run_state <= BLUEWIRE_RS_COOLDOWN));
        if (bestaetigt) {
            s_plan_bis = 0;
            frist_speichern(0);
        } else if (controller_post_cmd(CTRL_CMD_STOP_PLAN)) {
            ESP_LOGI(TAG, "Plan-Abschaltfrist erreicht: STOP angefordert");
        } else ESP_LOGE(TAG, "Plan-STOP nicht angenommen — wird erneut versucht");
    }
}

static void zeitplan_task(void *arg) {
    (void)arg;
    for (;;) {
        pruefen();
        vTaskDelay(pdMS_TO_TICKS(TAKT_MS));
    }
}

// --- Schnittstelle ---------------------------------------------------

void zeitplan_init(void) {
    zeitplan_t geladen[ZEITPLAN_SLOTS] = { 0 };
    size_t len = sizeof(geladen);

    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_blob(h, NVS_KEY, geladen, &len) != ESP_OK || len != sizeof(geladen))
            memset(geladen, 0, sizeof(geladen));
        int64_t bis = 0;
        if (nvs_get_i64(h, "plan_bis", &bis) == ESP_OK) s_plan_bis = (time_t)bis;
        nvs_close(h);
    }

    // Vorgaben fuer leere Plaetze, damit die Bedienung nicht bei 00:00
    // anfaengt. Aktiv ist zunaechst keiner.
    for (int i = 0; i < ZEITPLAN_SLOTS; i++) {
        if (!plausibel(&geladen[i])) {
            geladen[i] = (zeitplan_t){
                .aktiv = false, .tage = ZEITPLAN_WERKTAGS,
                .ein_std = 6, .ein_min = 0,
                .aus_std = 7, .aus_min = 30,
                .soll_temp = 22,
            };
        }
    }

    portENTER_CRITICAL(&s_mux);
    memcpy(s_plan, geladen, sizeof(s_plan));
    portEXIT_CRITICAL(&s_mux);

    int aktive = 0;
    for (int i = 0; i < ZEITPLAN_SLOTS; i++) if (geladen[i].aktiv) aktive++;
    ESP_LOGI(TAG, "%d von %d Einträgen aktiv", aktive, ZEITPLAN_SLOTS);

    xTaskCreate(zeitplan_task, "zeitplan", 3072, NULL, 4, NULL);
}

zeitplan_t zeitplan_get(int idx) {
    zeitplan_t z = { 0 };
    if (idx < 0 || idx >= ZEITPLAN_SLOTS) return z;
    portENTER_CRITICAL(&s_mux);
    z = s_plan[idx];
    portEXIT_CRITICAL(&s_mux);
    return z;
}

esp_err_t zeitplan_set(int idx, const zeitplan_t *z) {
    if (idx < 0 || idx >= ZEITPLAN_SLOTS || !z) return ESP_ERR_INVALID_ARG;
    if (!plausibel(z)) return ESP_ERR_INVALID_ARG;

    portENTER_CRITICAL(&s_mux);
    s_plan[idx] = *z;
    portEXIT_CRITICAL(&s_mux);

    nvs_speichern();
    ESP_LOGI(TAG, "Plan %d: %s %02u:%02u-%02u:%02u, %u °C, Tage 0x%02X",
             idx + 1, z->aktiv ? "aktiv" : "aus",
             z->ein_std, z->ein_min, z->aus_std, z->aus_min,
             z->soll_temp, z->tage);
    return ESP_OK;
}

const char *zeitplan_tage_text(uint8_t tage, char *buf, size_t n) {
    return zeitplan_tage_text_lang(tage, buf, n, LANG_DE);
}
const char *zeitplan_tage_text_lang(uint8_t tage, char *buf, size_t n, language_t language) {
    if (!buf || !n) return buf;
    tage &= ZEITPLAN_ALLE;
    if (tage == 0)                  { strlcpy(buf, "-", n);        return buf; }
    if (tage == ZEITPLAN_ALLE)      { strlcpy(buf, language_text(language, "täglich"), n);  return buf; }
    if (tage == ZEITPLAN_WERKTAGS)  { strlcpy(buf, language_text(language, "Mo-Fr"), n);    return buf; }
    if (tage == ZEITPLAN_WOCHENENDE){ strlcpy(buf, language_text(language, "Sa+So"), n);    return buf; }

    buf[0] = '\0';
    size_t len = 0;
    for (int t = 1; t <= 7; t++) {              // Woche ab Montag anzeigen
        int wday = t % 7;
        if (!(tage & ZEITPLAN_TAG(wday))) continue;
        int geschrieben = snprintf(buf + len, n - len, "%s%s",
                                   len ? " " : "", language_text(language, TAGE_KURZ[wday]));
        if (geschrieben < 0 || (size_t)geschrieben >= n - len) break;
        len += geschrieben;
    }
    return buf;
}

bool zeitplan_naechster_text(char *buf, size_t n) {
    return zeitplan_naechster_text_lang(buf, n, LANG_DE);
}
bool zeitplan_naechster_text_lang(char *buf, size_t n, language_t language) {
    if (!buf || !n) return false;
    if (!zeit_gueltig()) return false;
    zeitplan_t plan[ZEITPLAN_SLOTS];
    for (int i = 0; i < ZEITPLAN_SLOTS; i++) plan[i] = zeitplan_get(i);
    zeitplan_lage_t lage;
    zeitplan_berechnen(plan, time(NULL), &lage);
    if (!lage.naechster) return false;
    struct tm lokal;
    localtime_r(&lage.naechster, &lokal);
    snprintf(buf, n, "%s %02d:%02d %s", language_text(language, TAGE_KURZ[lokal.tm_wday]),
             lokal.tm_hour, lokal.tm_min, language_text(language, lage.naechster_ein ? "ein" : "aus"));
    return true;
}
