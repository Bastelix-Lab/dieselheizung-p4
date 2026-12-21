#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_http_server.h"
#include "esp_timer.h"
#include "esp_system.h"
#include "esp_mac.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "cJSON.h"
#include "display.h"
#include "settings.h"
#include "tankstand.h"
#include "bluewire.h"
#include "heater_state.h"
#include "controller.h"
#include "webserver.h"
#include "c6_update.h"
#include "wifi.h"
#include "raumtemp.h"
#include "ble_empfang.h"
#include "ble_link.h"
#include "zeit.h"
#include "zeitplan.h"
#include "mqtt.h"
#include "logbuch.h"

static const char *TAG = "web";

// Puffer fuer das Zustands-JSON — von /api/state und vom WebSocket-Push
// gemeinsam benutzt.
// Der laengste Zustand (Fehler-Klartext, langer Quellenname, alle Werte
// mehrstellig) misst rund 700 Byte. Der Rest ist Reserve: ein abgeschnittenes
// JSON liesse die Seite "nicht erreichbar" melden, obwohl das Geraet antwortet.
#define STATE_JSON_MAX 2048

// Eingebettete SPA (EMBED_TXTFILES -> NUL-terminiert)
extern const char index_html_start[] asm("_binary_index_html_start");

// Server-Handle auf Dateiebene, damit der Push-Task an die Clients kommt.
// Doppelt als Sperre gegen ein zweites httpd_start nach einem Reconnect.
static httpd_handle_t s_server;

static esp_err_t root_get(httpd_req_t *req) {
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, index_html_start, HTTPD_RESP_USE_STRLEN);
}

// JSON exakt nach dem Kontrakt der Glass-UI. cJSON formatiert Zahlen auch
// ueber die C-Laufzeitbibliothek; deren Stackbedarf kommt zum Aufrufer hinzu.
//
// Vom Handler getrennt, weil der WebSocket-Push (siehe unten) genau dieselbe
// Fassung verschickt: /api/state und /ws duerfen nie auseinanderlaufen.
// Rueckgabe wie snprintf: <0 oder >=len heisst "passt nicht".
static esp_err_t json_senden(httpd_req_t *req, cJSON *o);

static int state_json_bauen(char *json, size_t len) {
    const heater_state_t s = heater_state_snapshot();
    const settings_t cfg = settings_get();
    const automatik_status_t automatik = controller_automatik_status();
    const bool bus_ok = controller_bus_state() == CTRL_BUS_OK;
    const tankstand_t fuellstand = tankstand_get();
    const raumtemp_lokalwerte_t intern = raumtemp_lokalwerte();
    struct tm lokal;
    char zeit_str[32] = "--:--";
    const bool zeit_ok = zeit_jetzt(&lokal);
    if (zeit_ok) snprintf(zeit_str, sizeof(zeit_str), "%s %02d.%02d. %02d:%02d",
        zeit_wochentag_kurz(lokal.tm_wday), lokal.tm_mday, lokal.tm_mon + 1,
        lokal.tm_hour, lokal.tm_min);
    cJSON *o = cJSON_CreateObject();
    if (!o) return -1;
    cJSON_AddStringToObject(o, "language", cfg.language == LANG_EN ? "en" : "de");
    cJSON_AddNumberToObject(o, "language_rev", cfg.language_revision);
    cJSON_AddBoolToObject(o, "automatik_aktiv", cfg.automatik_aktiv);
    cJSON_AddNumberToObject(o, "automatik_status", automatik.phase);
    cJSON_AddNumberToObject(o, "automatik_rest_s", automatik.rest_s);
    if (intern.temperatur_ok) cJSON_AddNumberToObject(o, "intern_temp", intern.temperatur_dC / 10.0);
    else cJSON_AddNullToObject(o, "intern_temp");
    if (intern.feuchte_ok) cJSON_AddNumberToObject(o, "intern_feuchte", intern.feuchte);
    else cJSON_AddNullToObject(o, "intern_feuchte");
    cJSON_AddNumberToObject(o, "intern_alter_s", intern.alter_s);
    cJSON_AddNumberToObject(o, "temp_source", raumtemp_stand().quelle);
    cJSON_AddNumberToObject(o, "run_state", s.run_state);
    cJSON_AddStringToObject(o, "run_text", bluewire_runstate_name(s.run_state));
    cJSON_AddBoolToObject(o, "on", s.on);
    cJSON_AddNumberToObject(o, "ist", s.ist_temp);
    cJSON_AddNumberToObject(o, "soll", s.soll_temp);
    cJSON_AddNumberToObject(o, "voltage", s.voltage_dV / 10.0);
    cJSON_AddNumberToObject(o, "fan_rpm", s.fan_rpm);
    cJSON_AddNumberToObject(o, "fan_v", s.fan_voltage_dV / 10.0);
    cJSON_AddNumberToObject(o, "hx_temp", s.hx_temp_C);
    cJSON_AddNumberToObject(o, "glow_v", s.glow_voltage_dV / 10.0);
    cJSON_AddNumberToObject(o, "glow_i", s.glow_current_cA / 100.0);
    cJSON_AddNumberToObject(o, "pump_hz", s.pump_dHz / 10.0);
    cJSON_AddNumberToObject(o, "error", bluewire_fehler_code(s.error));
    cJSON_AddStringToObject(o, "error_text", bluewire_fehler_text(s.error));
    cJSON_AddNumberToObject(o, "error_raw", s.error);
    cJSON_AddBoolToObject(o, "fest_hz", s.fest_hz);
    cJSON_AddBoolToObject(o, "sanft", s.sanft_aktiv);
    cJSON_AddNumberToObject(o, "regel_hz", s.soll_dHz / 10.0);
    if (s.temp_gueltig) cJSON_AddNumberToObject(o, "ist_genau", s.ist_dC / 10.0);
    else cJSON_AddNullToObject(o, "ist_genau");
    const int64_t jetzt_us = esp_timer_get_time();
    const verbrauch_t v = heater_state_verbrauch();
    cJSON *diesel = cJSON_AddObjectToObject(o, "verbrauch");
    if (diesel) {
        const double rate = verbrauch_rate_l_h(&v, jetzt_us, cfg.pumpe_ml1000_dml);
        if (bus_ok && isfinite(rate)) cJSON_AddNumberToObject(diesel, "l_h", rate);
        else cJSON_AddNullToObject(diesel, "l_h");
        cJSON_AddNumberToObject(diesel, "liter", verbrauch_liter(&v, cfg.pumpe_ml1000_dml));
        cJSON_AddNumberToObject(diesel, "huebe", v.huebe);
        cJSON_AddNumberToObject(diesel, "ml_1000", cfg.pumpe_ml1000_dml / 10.0);
        cJSON_AddNumberToObject(diesel, "luecken_s", fuellstand.zyklus_luecken_s);
        cJSON_AddBoolToObject(diesel, "geschaetzt", true);
        cJSON_AddBoolToObject(diesel, "heizstart_erfasst", fuellstand.zyklus_bekannt);
        cJSON_AddBoolToObject(diesel, "teilweise", fuellstand.zyklus_teilweise);
    }
    cJSON *waage = cJSON_AddObjectToObject(o, "tank");
    if (waage) {
        cJSON_AddBoolToObject(waage, "gueltig", fuellstand.bekannt);
        cJSON_AddBoolToObject(waage, "waage", fuellstand.waage);
        cJSON_AddNumberToObject(waage, "quelle", fuellstand.quelle);
        cJSON_AddBoolToObject(waage, "waage_frisch", fuellstand.waage_frisch);
        cJSON_AddBoolToObject(waage, "start_ok", fuellstand.start_ok);
        cJSON_AddNumberToObject(waage, "sperre", fuellstand.sperre);
        cJSON_AddNumberToObject(waage, "revision", fuellstand.revision);
        cJSON_AddNumberToObject(waage, "brutto_kg", fuellstand.brutto_kg);
        cJSON_AddNumberToObject(waage, "kapazitaet_l", fuellstand.kapazitaet_ml / 1000.0);
        cJSON_AddNumberToObject(waage, "dichte_kg_l", cfg.tank_dichte_g_l / 1000.0);
        cJSON_AddNumberToObject(waage, "alter_s", fuellstand.gewicht_us ? (jetzt_us - fuellstand.gewicht_us) / 1000000 : 0);
        cJSON_AddStringToObject(waage, "topic", mqtt_tank_topic());
        if (fuellstand.bekannt) {
            double liter = fuellstand.liter;
            cJSON_AddNumberToObject(waage, "netto_kg", fuellstand.netto_kg);
            cJSON_AddNumberToObject(waage, "liter", liter);
            if (fuellstand.kapazitaet_ml >= 1000)
                cJSON_AddNumberToObject(waage, "prozent", liter * 100000.0 / fuellstand.kapazitaet_ml);
            else cJSON_AddNullToObject(waage, "prozent");
        }
    }
    cJSON_AddBoolToObject(o, "notbetrieb", cfg.heiz_modus == HEIZ_MODUS_THERMOSTAT && !s.temp_gueltig);
    cJSON_AddNumberToObject(o, "soll_hz", s.soll_dHz / 10.0);
    cJSON_AddNumberToObject(o, "ist_hz", s.fixed_dHz / 10.0);
    cJSON_AddBoolToObject(o, "temp_ok", s.temp_gueltig);
    cJSON_AddStringToObject(o, "temp_quelle", s.temp_quelle);
    cJSON_AddNumberToObject(o, "temp_alter", s.temp_alter_s);
    cJSON_AddStringToObject(o, "zeit", zeit_str);
    cJSON_AddBoolToObject(o, "zeit_ok", zeit_ok);
    cJSON_AddStringToObject(o, "zeit_quelle", zeit_quelle_name(zeit_quelle()));
    cJSON_AddBoolToObject(o, "rtc", zeit_rtc_vorhanden());
    float grad;
    if (zeit_rtc_temperatur(&grad)) cJSON_AddNumberToObject(o, "rtc_temp", grad);
    else cJSON_AddNullToObject(o, "rtc_temp");
    cJSON_AddBoolToObject(o, "link", s.wifi_link);
    cJSON_AddNumberToObject(o, "rssi", s.wifi_rssi);
    cJSON_AddNumberToObject(o, "uptime", esp_timer_get_time() / 1000000);
    // Legacy-App-Felder bleiben numerisch. bus_ok ist ihr Gueltigkeitsmerkmal.
    cJSON_AddBoolToObject(o, "bus_ok", bus_ok);
    cJSON_AddBoolToObject(o, "start_ok", controller_start_moeglich());
    cJSON_AddBoolToObject(o, "priming", controller_priming_aktiv());
    cJSON_AddBoolToObject(o, "wartung", controller_wartung_aktiv());
    const bool ok = cJSON_PrintPreallocated(o, json, (int)len, false);
    cJSON_Delete(o);
    return ok ? (int)strlen(json) : -1;
}

static esp_err_t api_state_get(httpd_req_t *req) {
    // Der 2-kB-Puffer darf nicht den Task-Stack belegen: Bei echten,
    // gebrochenen Messwerten braucht cJSONs Zahlenformatierung selbst viel
    // Stack. Das betraf besonders den parallel laufenden WebSocket-Task.
    char *json = malloc(STATE_JSON_MAX);
    if (!json) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Kein Speicher");
        return ESP_FAIL;
    }
    int n = state_json_bauen(json, STATE_JSON_MAX);

    if (n < 0 || n >= STATE_JSON_MAX) {
        ESP_LOGE(TAG, "Zustands-JSON passt nicht in den Puffer (%d Bytes)", n);
        free(json);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Puffer zu klein");
        return ESP_FAIL;
    }

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    const esp_err_t err = httpd_resp_send(req, json, n);
    free(json);
    return err;
}

// Neustart erst nach der Antwort — sonst sieht die Seite nur einen Abbruch.
static void neustart_cb(void *arg) {
    (void)arg;
    if (c6_update_busy()) return;
    ESP_LOGW(TAG, "Neustart ueber die Webseite");
    tankstand_vor_neustart_sichern();
    esp_restart();
}

// Fester Sollwert aus der Adresse (c=soll&v=21): nur eine ganze Zahl,
// hoechstens mit ",0"/".0" dahinter, wie manche Haussteuerungen Analogwerte
// ausgeben. Halbe Grade, Vorzeichen und Text werden abgelehnt statt still
// gerundet — sonst steht im Haus ein anderer Wert als in der Heizung.
static bool soll_wert_lesen(const char *text, uint8_t *grad_c) {
    unsigned wert = 0;
    size_t i = 0;
    for (; text[i] >= '0' && text[i] <= '9'; i++) {
        if (i >= 3) return false;
        wert = wert * 10 + (unsigned)(text[i] - '0');
    }
    if (i == 0) return false;
    if (text[i] == '.' || text[i] == ',') {
        size_t nullen = 0;
        for (i++; text[i] == '0'; i++) nullen++;
        if (nullen == 0 || nullen > 3) return false;
    }
    if (text[i] != 0 || wert > 255) return false;
    *grad_c = (uint8_t)wert;
    return true;
}

static esp_err_t api_cmd_get(httpd_req_t *req) {
    char query[96], c[20] = {0}, pin[8] = {0}, v[12] = {0};
    bool ok = false, neustart = false;
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
        httpd_query_key_value(query, "c", c, sizeof(c)) == ESP_OK) {
        httpd_query_key_value(query, "pin", pin, sizeof(pin));
        if      (!strcmp(c, "start"))     ok = controller_post_cmd(CTRL_CMD_START);
        else if (!strcmp(c, "stop"))      ok = controller_post_cmd(CTRL_CMD_STOP);
        else if (!strcmp(c, "soll_up"))   ok = controller_post_cmd(CTRL_CMD_SOLL_UP);
        else if (!strcmp(c, "soll_down")) ok = controller_post_cmd(CTRL_CMD_SOLL_DOWN);
        // Fester Sollwert, derselbe Weg wie MQTT <Basis>/cmd/soll: Grenzen
        // und die Sperre bei lokaler Automatik prueft der Controller.
        else if (!strcmp(c, "soll")) {
            uint8_t grad_c = 0;
            ok = httpd_query_key_value(query, "v", v, sizeof(v)) == ESP_OK &&
                 soll_wert_lesen(v, &grad_c) && controller_post_soll(grad_c);
        }
        // Priming laeuft nur, solange die Taste gehalten wird. Bricht die
        // Verbindung ab, beendet der Timeout im Controller es von selbst.
        else if (!strcmp(c, "prime_on"))  ok = controller_set_priming(true);
        else if (!strcmp(c, "prime_off")) { controller_set_priming(false); ok = true; }
        // Betriebsparameter bewusst in die Heizung schreiben (Startbyte 0x76) —
        // schreibt ins EEPROM der Heizung, deshalb hinter der PIN.
        else if (!strcmp(c, "uebernehmen")) {
            if (settings_pin_pruefen(pin[0] ? pin : NULL) == PIN_OK) {
                ok = controller_uebernahme_anstossen();
            }
        }
        else if (!strcmp(c, "reboot") && !c6_update_busy()) { ok = true; neustart = true; }
    }

    if (neustart) {
        const esp_timer_create_args_t ta = { .callback = neustart_cb, .name = "reboot" };
        esp_timer_handle_t t;
        if (esp_timer_create(&ta, &t) == ESP_OK) esp_timer_start_once(t, 300 * 1000);
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, ok ? "{\"ok\":true}" : "{\"ok\":false}",
                           HTTPD_RESP_USE_STRLEN);
}

// %XX und + aus einem Abfrageparameter aufloesen. Fuehlernamen duerfen
// Leerzeichen und Umlaute enthalten — beides kommt kodiert an.
// Aendernde Tankaktionen ausschliesslich POST; Revision verhindert doppelte
// Nachfuellungen bei Retries, zwei Browser-Tabs und einem Neustart.
static esp_err_t api_tank_post(httpd_req_t *req) {
    char query[128], aktion[16], menge[24], revision[24];
    bool valid = req->content_len == 0 &&
        httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
        httpd_query_key_value(query, "aktion", aktion, sizeof(aktion)) == ESP_OK &&
        httpd_query_key_value(query, "liter", menge, sizeof(menge)) == ESP_OK &&
        httpd_query_key_value(query, "revision", revision, sizeof(revision)) == ESP_OK;
    esp_err_t err = ESP_ERR_INVALID_ARG;
    if (valid) {
        char *end_m, *end_r;
        double liter = strtod(menge, &end_m);
        unsigned long long rev = strtoull(revision, &end_r, 10);
        valid = *menge && !*end_m && isfinite(liter) && *revision && !*end_r &&
                revision[0] != '-' && rev <= UINT32_MAX &&
                (!strcmp(aktion, "nachfuellen") || !strcmp(aktion, "setzen"));
        if (valid) err = tankstand_manuell(liter, !strcmp(aktion, "nachfuellen"), (uint32_t)rev);
    }
    if (err != ESP_OK) httpd_resp_set_status(req, err == ESP_ERR_INVALID_STATE ? "409 Conflict" :
        err == ESP_ERR_INVALID_ARG ? "400 Bad Request" : "500 Internal Server Error");
    cJSON *o = cJSON_CreateObject();
    if (o) {
        cJSON_AddBoolToObject(o, "ok", err == ESP_OK);
        cJSON_AddNumberToObject(o, "revision", tankstand_get().revision);
    }
    return json_senden(req, o);
}

static bool query_hat_schluessel(const char *query, const char *key) {
    const size_t n = strlen(key);
    for (const char *p = query; *p;) {
        const char *ende = strchr(p, '&');
        if (!ende) ende = p + strlen(p);
        if ((size_t)(ende - p) > n && p[n] == '=' && !strncmp(p, key, n)) return true;
        p = *ende ? ende + 1 : ende;
    }
    return false;
}

// Automatik wird exklusiv in einem Request gespeichert. Keine Mischrequests
// mit alten teilweise sofort wirksamen Settings; keine doppelten Schluessel,
// Vorzeichen, leeren Werte oder stillen uint8_t-Ueberlaeufe.
static bool automatik_query_lesen(const char *query, bool *aktiv, uint8_t *ein_c, uint8_t *aus_c) {
    unsigned gesehen = 0;
    for (const char *p = query; *p;) {
        const char *ende = strchr(p, '&');
        if (!ende) ende = p + strlen(p);
        const char *gleich = memchr(p, '=', (size_t)(ende - p));
        if (!gleich || gleich + 1 == ende) return false;
        const size_t key_len = (size_t)(gleich - p);
        unsigned feld;
        if (key_len == strlen("automatik_aktiv") && !strncmp(p, "automatik_aktiv", key_len)) feld = 1;
        else if (key_len == strlen("automatik_ein_c") && !strncmp(p, "automatik_ein_c", key_len)) feld = 2;
        else if (key_len == strlen("automatik_aus_c") && !strncmp(p, "automatik_aus_c", key_len)) feld = 4;
        else return false;
        if (gesehen & feld) return false;
        gesehen |= feld;
        unsigned wert = 0;
        for (const char *z = gleich + 1; z != ende; ++z) {
            if (*z < '0' || *z > '9') return false;
            wert = wert * 10 + (unsigned)(*z - '0');
            if (wert > (feld == 1 ? 1U : CTRL_SOLL_MAX)) return false;
        }
        if (feld == 1) *aktiv = wert == 1;
        else if (feld == 2) *ein_c = (uint8_t)wert;
        else *aus_c = (uint8_t)wert;
        p = *ende ? ende + 1 : ende;
        if (*ende && !*p) return false;
    }
    return gesehen != 0;
}

static void url_entpacken(const char *roh, char *ziel, size_t len) {
    size_t j = 0;
    for (size_t i = 0; roh[i] && j + 1 < len; i++) {
        if (roh[i] == '%' && isxdigit((unsigned char)roh[i + 1]) &&
                             isxdigit((unsigned char)roh[i + 2])) {
            char hex[3] = { roh[i + 1], roh[i + 2], 0 };
            ziel[j++] = (char)strtol(hex, NULL, 16);
            i += 2;
        } else {
            ziel[j++] = (roh[i] == '+') ? ' ' : roh[i];
        }
    }
    ziel[j] = '\0';
}

// Direkte Waagen sprechen nur diesen kleinen Endpunkt, unabhaengig von MQTT.
// Die ID stammt vom P4-eFuse-MAC, identisch zum MQTT-Geraetesuffix; kein WLAN-
// oder MQTT-Verbindungsaufbau ist fuer die Identifikation erforderlich.
static cJSON *tankwaage_antwort(bool ok, bool ausgewaehlt, bool uebernommen) {
    uint8_t mac[6];
    if (esp_efuse_mac_get_default(mac) != ESP_OK) return NULL;
    char id[7];
    snprintf(id, sizeof(id), "%02x%02x%02x", mac[3], mac[4], mac[5]);
    cJSON *o = cJSON_CreateObject();
    if (o) {
        cJSON_AddBoolToObject(o, "ok", ok);
        cJSON_AddStringToObject(o, "p4_id", id);
        cJSON_AddBoolToObject(o, "ausgewaehlt", ausgewaehlt);
        cJSON_AddBoolToObject(o, "uebernommen", uebernommen);
        cJSON_AddNumberToObject(o, "intervall_s", ausgewaehlt ? 10 : 30);
    }
    return o;
}

// Vor cJSON sicherstellen, dass keinerlei rekursive Objekte/Arrays vorkommen.
// So kann selbst feindlich tiefes JSON keinen HTTP-Taskstack aufbrauchen.
static bool tankwaage_json_flach(const char *s) {
    bool string = false, escape = false, wurzel = false, fertig = false;
    for (; *s; ++s) {
        const unsigned char c = (unsigned char)*s;
        if (string) {
            if (c < 32) return false;
            if (escape) { escape = false; continue; }
            if (c == '\\') escape = true;
            else if (c == '"') string = false;
        } else if (isspace(c)) continue;
        else if (!wurzel) { if (c != '{') return false; wurzel = true; }
        else if (fertig) return false;
        else if (c == '"') string = true;
        else if (c == '}') fertig = true;
        else if (c == '{' || c == '[' || c == ']') return false;
    }
    return wurzel && fertig && !string && !escape;
}

static esp_err_t api_tankwaage_post(httpd_req_t *req) {
    char body[257];
    bool valid = req->content_len > 0 && req->content_len <= 256;
    size_t got = 0;
    while (valid && got < req->content_len) {
        int n = httpd_req_recv(req, body + got, req->content_len - got);
        if (n <= 0) valid = false;
        else got += (size_t)n;
    }
    body[got] = 0;
    valid = valid && strlen(body) == got && tankwaage_json_flach(body);
    cJSON *o = valid ? cJSON_ParseWithOpts(body, NULL, true) : NULL;
    valid = valid && cJSON_IsObject(o);
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(o, "id");
    const cJSON *name = cJSON_GetObjectItemCaseSensitive(o, "name");
    const cJSON *kg = cJSON_GetObjectItemCaseSensitive(o, "gewicht_kg");
    const cJSON *gueltig = cJSON_GetObjectItemCaseSensitive(o, "gueltig");
    unsigned felder = 0;
    for (const cJSON *f = o ? o->child : NULL; f; f = f->next) {
        const unsigned bit = !strcmp(f->string, "id") ? 1 : !strcmp(f->string, "name") ? 2 :
            !strcmp(f->string, "gewicht_kg") ? 4 : !strcmp(f->string, "gueltig") ? 8 : 0;
        if (!bit || (felder & bit)) valid = false;
        felder |= bit;
    }
    const bool gewicht_ok = cJSON_IsTrue(gueltig);
    valid = valid && cJSON_IsString(id) && tank_waage_id_lesen(id->valuestring, NULL) &&
        (!name || (cJSON_IsString(name) && strlen(name->valuestring) < TANK_WAAGE_NAME_LEN)) &&
        cJSON_IsBool(gueltig) &&
        (gewicht_ok ? (cJSON_IsNumber(kg) && isfinite(kg->valuedouble) && kg->valuedouble >= 0 && kg->valuedouble <= TANK_GEWICHT_MAX_KG) :
            (!kg || cJSON_IsNull(kg)));
    bool ausgewaehlt = false;
    const esp_err_t err = valid ? tankstand_waage_melden(id->valuestring,
        name ? name->valuestring : NULL, true, gewicht_ok ? kg->valuedouble : 0,
        gewicht_ok, &ausgewaehlt) : ESP_ERR_INVALID_ARG;
    cJSON_Delete(o);
    if (err != ESP_OK) httpd_resp_set_status(req, err == ESP_ERR_INVALID_ARG ? "400 Bad Request" : "503 Service Unavailable");
    // uebernommen bedeutet Meldung verarbeitet: auch ein Sensorfehler ist
    // eine erfolgreich verarbeitete Meldung, aber niemals ein 0-kg-Messwert.
    return json_senden(req, tankwaage_antwort(err == ESP_OK, ausgewaehlt, err == ESP_OK && ausgewaehlt));
}

static esp_err_t api_tankwaage_get(httpd_req_t *req) {
    char query[192] = {0}, id[TANK_WAAGE_ID_LEN], roh[72], name[TANK_WAAGE_NAME_LEN];
    const bool hat_query = httpd_req_get_url_query_len(req) > 0;
    bool ausgewaehlt = false;
    esp_err_t err = ESP_OK;
    const bool query_ok = !hat_query || httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK;
    const bool hat_id = query_ok && query_hat_schluessel(query, "id");
    if (!query_ok) err = ESP_ERR_INVALID_ARG;
    else if (hat_id) {
        name[0] = 0;
        if (httpd_query_key_value(query, "id", id, sizeof(id)) != ESP_OK) err = ESP_ERR_INVALID_ARG;
        if (query_hat_schluessel(query, "name")) {
            if (httpd_query_key_value(query, "name", roh, sizeof(roh)) != ESP_OK) err = ESP_ERR_INVALID_ARG;
            else url_entpacken(roh, name, sizeof(name));
        }
        if (err == ESP_OK) err = tankstand_waage_melden(id, name, false, 0, false, &ausgewaehlt);
    } else if (hat_query) err = ESP_ERR_INVALID_ARG;
    cJSON *o = tankwaage_antwort(err == ESP_OK, ausgewaehlt, false);
    if (err == ESP_OK && !hat_id && o) {
        tank_waage_info_t waagen[TANK_WAAGEN_MAX];
        size_t n = 0;
        err = tankstand_waagen_liste(waagen, TANK_WAAGEN_MAX, &n);
        if (err == ESP_OK) {
            cJSON *liste = cJSON_AddArrayToObject(o, "waagen");
            for (size_t i = 0; liste && i < n; ++i) {
                cJSON *w = cJSON_CreateObject();
                if (!w) continue;
                cJSON_AddStringToObject(w, "id", waagen[i].id);
                cJSON_AddStringToObject(w, "name", waagen[i].name);
                cJSON_AddNumberToObject(w, "alter_s", waagen[i].alter_s);
                cJSON_AddBoolToObject(w, "ausgewaehlt", waagen[i].ausgewaehlt);
                cJSON_AddItemToArray(liste, w);
            }
        } else cJSON_ReplaceItemInObject(o, "ok", cJSON_CreateFalse());
    }
    if (err != ESP_OK) httpd_resp_set_status(req, err == ESP_ERR_INVALID_ARG ? "400 Bad Request" : "503 Service Unavailable");
    return json_senden(req, o);
}

// Sprache ist ein eigener Schreibweg: kein Heizungsbefehl und keine
// Rueckwirkung auf einen gerade offenen Einstellungs-/Zeitplaneditor.
static esp_err_t api_language_post(httpd_req_t *req) {
    char code[3] = {0};
    bool valid = req->content_len == 2;
    size_t got = 0;
    while (valid && got < 2) {
        int n = httpd_req_recv(req, code + got, 2 - got);
        if (n <= 0) valid = false;
        else got += (size_t)n;
    }
    language_t language;
    valid = valid && language_parse(code, &language);
    const esp_err_t err = valid ? settings_set_language(language) : ESP_ERR_INVALID_ARG;
    if (err != ESP_OK)
        httpd_resp_set_status(req, valid ? "500 Internal Server Error" : "400 Bad Request");
    const settings_t cfg = settings_get();
    cJSON *o = cJSON_CreateObject();
    if (o) {
        cJSON_AddBoolToObject(o, "ok", err == ESP_OK);
        cJSON_AddStringToObject(o, "language", language_code(cfg.language));
        cJSON_AddNumberToObject(o, "language_rev", cfg.language_revision);
    }
    return json_senden(req, o);
}

// Einstellungen lesen und setzen; Antwort ist der Stand nach der Aenderung.
// /api/settings?net_mode=1 bzw. ?pump_min=11&pump_max=54 (geschuetzt).
static esp_err_t api_settings_get(httpd_req_t *req) {
    // 256 statt 160: Die Korrektur schickt eine %XX-kodierte Fuehler-ID mit,
    // und wird die Abfrage zu lang, liefert httpd sie gar nicht erst aus —
    // dann waere stillschweigend die ganze Einstellung verloren.
    char query[256], v[8], v2[8];
    bool ok = true;
    pin_ergebnis_t pin_lage = PIN_OK;     // nur relevant bei geschuetzten Werten

    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK) {
        if (query_hat_schluessel(query, "automatik_aktiv") ||
            query_hat_schluessel(query, "automatik_ein_c") ||
            query_hat_schluessel(query, "automatik_aus_c")) {
            const settings_t vorher = settings_get();
            bool aktiv = vorher.automatik_aktiv;
            uint8_t ein_c = vorher.automatik_ein_c, aus_c = vorher.automatik_aus_c;
            const esp_err_t err = automatik_query_lesen(query, &aktiv, &ein_c, &aus_c) ?
                settings_set_automatik(aktiv, ein_c, aus_c) : ESP_ERR_INVALID_ARG;
            ok = err == ESP_OK;
            if (!ok) httpd_resp_set_status(req, err == ESP_ERR_INVALID_STATE ? "409 Conflict" :
                err == ESP_ERR_INVALID_ARG ? "400 Bad Request" : "500 Internal Server Error");
        } else {
        if (httpd_query_key_value(query, "net_mode", v, sizeof(v)) == ESP_OK)
            ok = settings_set_net_mode((net_mode_t)atoi(v)) == ESP_OK && ok;

        // Die Gemisch- und Heizungswerte stehen hinter der Geraete-PIN.
        // Die Pruefung sitzt HIER und nicht in der Seite — sonst koennte
        // jeder im Netz die Werte direkt per URL verstellen.
        const bool will_geschuetzt =
            httpd_query_key_value(query, "pump_min", v, sizeof(v)) == ESP_OK ||
            httpd_query_key_value(query, "fan_min",  v, sizeof(v)) == ESP_OK ||
            httpd_query_key_value(query, "voltage",  v, sizeof(v)) == ESP_OK;
        if (will_geschuetzt) {
            char pin[8] = {0};
            httpd_query_key_value(query, "pin", pin, sizeof(pin));
            pin_lage = settings_pin_pruefen(pin[0] ? pin : NULL);
            ok = (pin_lage == PIN_OK) && ok;
        }

        // Nur zusammen: die beiden Grenzen muessen zueinander passen.
        if (pin_lage == PIN_OK &&
            httpd_query_key_value(query, "pump_min", v, sizeof(v)) == ESP_OK &&
            httpd_query_key_value(query, "pump_max", v2, sizeof(v2)) == ESP_OK) {
            ok = settings_set_pump((uint8_t)atoi(v), (uint8_t)atoi(v2)) == ESP_OK && ok;
            if (ok) mqtt_discovery_neu();   // Grenzen stehen im number-Config
        }

        if (pin_lage == PIN_OK &&
            httpd_query_key_value(query, "fan_min", v, sizeof(v)) == ESP_OK &&
            httpd_query_key_value(query, "fan_max", v2, sizeof(v2)) == ESP_OK)
            ok = settings_set_fan((uint16_t)atoi(v), (uint16_t)atoi(v2)) == ESP_OK && ok;

        if (httpd_query_key_value(query, "heiz_modus", v, sizeof(v)) == ESP_OK)
            ok = settings_set_heiz_modus((heiz_modus_t)atoi(v)) == ESP_OK && ok;

        if (httpd_query_key_value(query, "not_hz", v, sizeof(v)) == ESP_OK) {
            char *ende;
            const long n = strtol(v, &ende, 10);
            ok = (*v && !*ende && n >= 0 && n <= UINT8_MAX &&
                  settings_set_notbetrieb((uint8_t)n) == ESP_OK) && ok;
        }

        if (httpd_query_key_value(query, "regel_sanft", v, sizeof(v)) == ESP_OK) {
            ok = (!strcmp(v, "0") || !strcmp(v, "1")) &&
                 settings_set_regel_sanft(v[0] == '1') == ESP_OK && ok;
        }
        // API-Einheit 0,1 ml / 1000 Huebe, strikte Ganzzahlgrenzen.
        if (httpd_query_key_value(query, "pumpe_ml1000_dml", v, sizeof(v)) == ESP_OK) {
            char *ende;
            long menge = strtol(v, &ende, 10);
            ok = (*v && !*ende && menge >= 50 && menge <= 1000 &&
                 settings_set_pumpenmenge((uint16_t)menge) == ESP_OK) && ok;
        }

        if (httpd_query_key_value(query, "tank_dichte_g_l", v, sizeof(v)) == ESP_OK) {
            char *ende;
            long n = strtol(v, &ende, 10);
            ok = (*v && !*ende && n >= 800 && n <= 900 &&
                  settings_set_tankdichte((uint16_t)n) == ESP_OK) && ok;
        }

        if (query_hat_schluessel(query, "tank_waage") || query_hat_schluessel(query, "tank_tara_g") ||
            query_hat_schluessel(query, "tank_kapazitaet_ml") || query_hat_schluessel(query, "tank_quelle") ||
            query_hat_schluessel(query, "tank_waage_id")) {
            const settings_t vorher = settings_get();
            bool waage = vorher.tank_waage;
            tank_quelle_t quelle = settings_tankquelle(&vorher);
            char waage_id[TANK_WAAGE_ID_LEN];
            memcpy(waage_id, vorher.tank_waage_id, sizeof(waage_id));
            const bool explizit = query_hat_schluessel(query, "tank_quelle");
            uint16_t tara = vorher.tank_tara_g;
            bool tara_ok = vorher.tank_tara_gueltig;
            uint32_t kapazitaet = vorher.tank_kapazitaet_ml;
            bool parameter_ok = true;
            char tank_wert[16];
            if (query_hat_schluessel(query, "tank_waage")) {
                if (httpd_query_key_value(query, "tank_waage", tank_wert, sizeof(tank_wert)) != ESP_OK ||
                    (strcmp(tank_wert, "0") && strcmp(tank_wert, "1"))) parameter_ok = false;
                else waage = tank_wert[0] == '1';
            }
            if (explizit) {
                if (httpd_query_key_value(query, "tank_quelle", tank_wert, sizeof(tank_wert)) != ESP_OK ||
                    strlen(tank_wert) != 1 || tank_wert[0] < '0' || tank_wert[0] > '2') parameter_ok = false;
                else quelle = (tank_quelle_t)(tank_wert[0] - '0');
                if (query_hat_schluessel(query, "tank_waage") && waage != (quelle != TANK_QUELLE_MANUELL)) parameter_ok = false;
            }
            if (query_hat_schluessel(query, "tank_waage_id")) {
                if (httpd_query_key_value(query, "tank_waage_id", waage_id, sizeof(waage_id)) != ESP_OK ||
                    (*waage_id && !tank_waage_id_lesen(waage_id, NULL))) parameter_ok = false;
            }
            if (query_hat_schluessel(query, "tank_tara_g")) {
                if (httpd_query_key_value(query, "tank_tara_g", tank_wert, sizeof(tank_wert)) != ESP_OK) parameter_ok = false;
                else {
                    char *ende;
                    long n = strtol(tank_wert, &ende, 10);
                    if (!*tank_wert || *ende || n < 0 || n > 30000) parameter_ok = false;
                    else { tara = (uint16_t)n; tara_ok = true; }
                }
            }
            if (query_hat_schluessel(query, "tank_kapazitaet_ml")) {
                if (httpd_query_key_value(query, "tank_kapazitaet_ml", tank_wert, sizeof(tank_wert)) != ESP_OK) parameter_ok = false;
                else {
                    char *ende;
                    long n = strtol(tank_wert, &ende, 10);
                    if (!*tank_wert || *ende || n < 1000 || n > 100000) parameter_ok = false;
                    else kapazitaet = (uint32_t)n;
                }
            }
            if (!explizit && query_hat_schluessel(query, "tank_waage_id")) {
                // Reine MAC-Aenderung behaelt den aktuellen Transport bei.
                quelle = waage ? (vorher.tank_waage ? settings_tankquelle(&vorher) : TANK_QUELLE_MQTT) : TANK_QUELLE_MANUELL;
            }
            const esp_err_t tank_err = !parameter_ok ? ESP_ERR_INVALID_ARG :
                (explizit || query_hat_schluessel(query, "tank_waage_id")) ?
                    tankstand_quelle_waehlen(quelle, waage_id, tara, tara_ok, kapazitaet) :
                    tankstand_quelle_setzen(waage, tara, tara_ok, kapazitaet);
            ok = (tank_err == ESP_OK) && ok;
        }

        // Welcher externe Melder regeln darf. Leerer Wert = zuruecksetzen,
        // dann lernt sich der naechste Melder wieder selbst an.
        // Erwartet die ID aus der Fuehlerliste, nicht den Anzeigenamen.
        char rf[RAUMTEMP_ID_MAX * 3];        // %XX-kodiert bis zu dreimal so lang
        if (httpd_query_key_value(query, "regelfuehler", rf, sizeof(rf)) == ESP_OK) {
            char klar[RAUMTEMP_ID_MAX];
            url_entpacken(rf, klar, sizeof(klar));
            raumtemp_regelfuehler_setzen(klar);
        }

        // Korrektur des Sensors im Geraet, in 0,1 K. Bewusst NICHT hinter der
        // PIN: ein falsch eingemessener Raumwert verstellt keine Heizung, er
        // verschiebt nur, ab wann sie taktet.
        if (httpd_query_key_value(query, "offset", v, sizeof(v)) == ESP_OK)
            raumtemp_offset_setzen((int16_t)atoi(v));

        // Dasselbe fuer einen externen Fuehler. Nur zusammen: ohne ID wuesste
        // die Heizung nicht, wen sie einmessen soll, und ein Wert ohne Ziel
        // waere schlimmer als keiner.
        char kid[RAUMTEMP_ID_MAX * 3];
        if (httpd_query_key_value(query, "korr_id", kid, sizeof(kid)) == ESP_OK &&
            httpd_query_key_value(query, "korr", v, sizeof(v)) == ESP_OK) {
            char klar[RAUMTEMP_ID_MAX];
            url_entpacken(kid, klar, sizeof(klar));
            ok = raumtemp_korrektur_setzen(klar, (int16_t)atoi(v)) && ok;
        }

        // Eigener Name fuer einen Fuehler. Leerer Wert = zurueck auf den
        // gemeldeten. Auch hier beides zusammen, aus demselben Grund.
        char nroh[RAUMTEMP_NAME_MAX * 3];
        if (httpd_query_key_value(query, "name_id", kid, sizeof(kid)) == ESP_OK &&
            httpd_query_key_value(query, "name", nroh, sizeof(nroh)) == ESP_OK) {
            char kklar[RAUMTEMP_ID_MAX], nklar[RAUMTEMP_NAME_MAX];
            url_entpacken(kid,  kklar, sizeof(kklar));
            url_entpacken(nroh, nklar, sizeof(nklar));
            ok = raumtemp_name_setzen(kklar, nklar) && ok;
        }

        // Werte aus dem geschuetzten Menue des Original-Bedienteils.
        if (pin_lage == PIN_OK) {
            char v3[8];
            if (httpd_query_key_value(query, "voltage", v, sizeof(v)) == ESP_OK &&
                httpd_query_key_value(query, "fan_sensor", v2, sizeof(v2)) == ESP_OK &&
                httpd_query_key_value(query, "glow_power", v3, sizeof(v3)) == ESP_OK)
                ok = settings_set_heizung((uint8_t)atoi(v), (uint8_t)atoi(v2),
                                          (uint8_t)atoi(v3)) == ESP_OK && ok;
        }
        }
    }

    const settings_t c = settings_get();
    cJSON *o = cJSON_CreateObject();
    if (!o) return json_senden(req, NULL);
    cJSON_AddBoolToObject(o, "ok", ok);
    cJSON_AddStringToObject(o, "language", language_code(c.language));
    cJSON_AddNumberToObject(o, "language_rev", c.language_revision);
    cJSON_AddNumberToObject(o, "net_mode", c.net_mode);
    cJSON_AddStringToObject(o, "net_mode_name", settings_net_mode_name(c.net_mode));
    cJSON_AddNumberToObject(o, "pump_min", c.pump_min_dHz / 10.0);
    cJSON_AddNumberToObject(o, "pump_max", c.pump_max_dHz / 10.0);
    cJSON_AddNumberToObject(o, "not_hz", c.notbetrieb_dHz / 10.0);
    cJSON_AddNumberToObject(o, "pump_grenze_min", PUMP_DHZ_MIN_ERLAUBT / 10.0);
    cJSON_AddNumberToObject(o, "pump_grenze_max", PUMP_DHZ_MAX_ERLAUBT / 10.0);
    cJSON_AddNumberToObject(o, "fan_min", c.fan_min_rpm);
    cJSON_AddNumberToObject(o, "fan_max", c.fan_max_rpm);
    cJSON_AddNumberToObject(o, "fan_grenze_min", FAN_RPM_MIN_ERLAUBT);
    cJSON_AddNumberToObject(o, "fan_grenze_max", FAN_RPM_MAX_ERLAUBT);
    cJSON_AddNumberToObject(o, "heiz_modus", c.heiz_modus);
    cJSON_AddBoolToObject(o, "regel_sanft", c.regel_sanft);
    cJSON_AddBoolToObject(o, "automatik_aktiv", c.automatik_aktiv);
    cJSON_AddNumberToObject(o, "automatik_ein_c", c.automatik_ein_c);
    cJSON_AddNumberToObject(o, "automatik_aus_c", c.automatik_aus_c);
    cJSON_AddNumberToObject(o, "pumpe_ml1000", c.pumpe_ml1000_dml / 10.0);
    cJSON_AddNumberToObject(o, "tank_dichte_kg_l", c.tank_dichte_g_l / 1000.0);
    cJSON_AddBoolToObject(o, "tank_waage", c.tank_waage);
    cJSON_AddNumberToObject(o, "tank_quelle", settings_tankquelle(&c));
    cJSON_AddStringToObject(o, "tank_waage_id", c.tank_waage_id);
    cJSON_AddNumberToObject(o, "tank_tara_g", c.tank_tara_g);
    cJSON_AddBoolToObject(o, "tank_tara_gueltig", c.tank_tara_gueltig);
    cJSON_AddNumberToObject(o, "tank_kapazitaet_ml", c.tank_kapazitaet_ml);
    cJSON_AddStringToObject(o, "heiz_modus_name", settings_heiz_modus_name(c.heiz_modus));
    cJSON_AddNumberToObject(o, "voltage", c.voltage_dV);
    cJSON_AddNumberToObject(o, "fan_sensor", c.fan_sensor);
    cJSON_AddNumberToObject(o, "glow_power", c.glow_power);
    cJSON_AddBoolToObject(o, "priming", controller_priming_aktiv());
    cJSON_AddNumberToObject(o, "priming_max_s", CONTROLLER_PRIMING_MAX_S);
    cJSON_AddBoolToObject(o, "uebernahme", controller_uebernahme_laeuft());
    cJSON_AddStringToObject(o, "zeit_quelle", zeit_quelle_name(zeit_quelle()));
    cJSON_AddBoolToObject(o, "rtc", zeit_rtc_vorhanden());
    char rf_id[RAUMTEMP_ID_MAX];
    raumtemp_regelfuehler(rf_id, sizeof(rf_id));
    cJSON_AddStringToObject(o, "regelfuehler", rf_id);
    raumtemp_fuehler_t f[RAUMTEMP_FUEHLER_MAX];
    const size_t n = raumtemp_fuehler_liste(f, RAUMTEMP_FUEHLER_MAX);
    cJSON *liste = cJSON_AddArrayToObject(o, "fuehler");
    if (!liste) { cJSON_Delete(o); return json_senden(req, NULL); }
    for (size_t i = 0; i < n; i++) {
        cJSON *eintrag = cJSON_CreateObject();
        if (!eintrag) { cJSON_Delete(o); return json_senden(req, NULL); }
        cJSON_AddStringToObject(eintrag, "id", f[i].id);
        cJSON_AddStringToObject(eintrag, "name", f[i].name);
        cJSON_AddNumberToObject(eintrag, "t", f[i].grad_c);
        cJSON_AddNumberToObject(eintrag, "alter", f[i].alter_s);
        cJSON_AddBoolToObject(eintrag, "regelt", f[i].regelt);
        cJSON_AddNumberToObject(eintrag, "korr", f[i].korrektur_dK);
        cJSON_AddItemToArray(liste, eintrag);
    }
    cJSON_AddNumberToObject(o, "offset", raumtemp_offset());
    cJSON_AddBoolToObject(o, "lokal", raumtemp_lokal_vorhanden());
    cJSON_AddNumberToObject(o, "korr_grenze", RAUMTEMP_KORREKTUR_DK);
    const esp_app_desc_t *app = esp_app_get_description();
    const esp_partition_t *laufend = esp_ota_get_running_partition();
    cJSON_AddStringToObject(o, "version", app->version);
    char gebaut[40];
    snprintf(gebaut, sizeof(gebaut), "%s %s", app->date, app->time);
    cJSON_AddStringToObject(o, "gebaut", gebaut);
    cJSON_AddStringToObject(o, "partition", laufend ? laufend->label : "?");
    cJSON_AddBoolToObject(o, "pin_ok", pin_lage == PIN_OK);
    cJSON_AddNumberToObject(o, "pin_sperre", settings_pin_sperre_s());
    return json_senden(req, o);
}

// Zeitschaltuhr lesen und setzen:
//   /api/zeitplan                                  alle Eintraege lesen
//   /api/zeitplan?i=0&aktiv=1&tage=62&ein=360&aus=450&soll=22
// Zeiten als Minuten seit Mitternacht, Tage als Bitmaske (Bit 0 = Sonntag).
static esp_err_t api_zeitplan_get(httpd_req_t *req) {
    char query[160], v[8];
    bool ok = true;

    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
        httpd_query_key_value(query, "i", v, sizeof(v)) == ESP_OK) {
        int idx = atoi(v);
        zeitplan_t z = zeitplan_get(idx);

        if (httpd_query_key_value(query, "aktiv", v, sizeof(v)) == ESP_OK)
            z.aktiv = atoi(v) != 0;
        if (httpd_query_key_value(query, "tage", v, sizeof(v)) == ESP_OK)
            z.tage = (uint8_t)atoi(v);
        if (httpd_query_key_value(query, "ein", v, sizeof(v)) == ESP_OK) {
            int m = atoi(v);
            z.ein_std = (uint8_t)(m / 60); z.ein_min = (uint8_t)(m % 60);
        }
        if (httpd_query_key_value(query, "aus", v, sizeof(v)) == ESP_OK) {
            int m = atoi(v);
            z.aus_std = (uint8_t)(m / 60); z.aus_min = (uint8_t)(m % 60);
        }
        if (httpd_query_key_value(query, "soll", v, sizeof(v)) == ESP_OK)
            z.soll_temp = (uint8_t)atoi(v);

        ok = zeitplan_set(idx, &z) == ESP_OK;
    }

    char naechster[48] = "";
    zeitplan_naechster_text(naechster, sizeof(naechster));

    // 4 Eintraege a ~110 Zeichen plus Rahmen
    char json[700];
    int n = snprintf(json, sizeof(json), "{\"ok\":%s,\"naechster\":\"%s\",\"slots\":[",
                     ok ? "true" : "false", naechster);

    for (int i = 0; i < ZEITPLAN_SLOTS && n > 0 && n < (int)sizeof(json); i++) {
        zeitplan_t z = zeitplan_get(i);
        char tage[32];
        zeitplan_tage_text(z.tage, tage, sizeof(tage));
        n += snprintf(json + n, sizeof(json) - n,
            "%s{\"aktiv\":%s,\"tage\":%u,\"tage_text\":\"%s\","
            "\"ein\":%u,\"aus\":%u,\"soll\":%u}",
            i ? "," : "", z.aktiv ? "true" : "false", z.tage, tage,
            z.ein_std * 60 + z.ein_min, z.aus_std * 60 + z.aus_min, z.soll_temp);
    }
    if (n > 0 && n < (int)sizeof(json))
        n += snprintf(json + n, sizeof(json) - n, "]}");

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
}

// Uhr vom Browser stellen: /api/zeit?t=<Unix-Sekunden UTC>.
// Notnagel fuer den Hotspot-Betrieb, wo kein Zeitserver erreichbar ist —
// im Heimnetz erledigt das NTP von selbst.
static esp_err_t api_zeit_get(httpd_req_t *req) {
    char query[64], t[24] = {0};
    bool ok = false;
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
        httpd_query_key_value(query, "t", t, sizeof(t)) == ESP_OK)
        ok = zeit_setzen((time_t)strtoll(t, NULL, 10)) == ESP_OK;

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    return httpd_resp_send(req, ok ? "{\"ok\":true}" : "{\"ok\":false}",
                           HTTPD_RESP_USE_STRLEN);
}

// cJSON-Objekt ausliefern und aufraeumen. Uebernimmt das Objekt in jedem Fall.
static esp_err_t json_senden(httpd_req_t *req, cJSON *o) {
    char *txt = o ? cJSON_PrintUnformatted(o) : NULL;
    cJSON_Delete(o);
    if (!txt) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Kein Speicher");
        return ESP_FAIL;
    }
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t err = httpd_resp_send(req, txt, HTTPD_RESP_USE_STRLEN);
    cJSON_free(txt);
    return err;
}

// Raumtemperatur von aussen melden:
//   /api/raumtemp?t=21.4&name=Wohnzimmer&feuchte=55
// Ein eigener Raumfuehler kann zusaetzlich &ble=<12 hex>&key=<32 hex>
// mitschicken: Damit meldet er seine BLE-Adresse und den Schluessel seiner
// verschluesselten BTHome-Pakete an (siehe ble_empfang.h). Nur zusammen mit
// einer gueltigen Messung und einer id; die Antwort sagt mit "ble", ob die
// Anmeldung steht. Der Schluessel wird nie zurueckgegeben. Ausserdem sagt
// "ble_empfang", ob seine Pakete ankommen (dann regeln sie), und
// "wlan_takt_s", wie oft er im BLE-Betrieb noch per WLAN vorbeischauen soll.
// Bewusst schlicht gehalten und an keinen Anbieter gebunden — das koennen
// Home Assistant, Node-RED, ioBroker, ein Shell-Einzeiler oder ein eigener
// Fuehler gleichermassen bedienen. "name" ist frei und erscheint in der
// Oberflaeche, damit man sieht, woher der Wert kommt. "feuchte" ist
// optional und rein informativ (HA-Bruecke), regelt nichts.
static esp_err_t api_raumtemp_get(httpd_req_t *req) {
    char query[256], t[16] = {0}, roh[RAUMTEMP_NAME_MAX * 3] = {0};
    char name[RAUMTEMP_NAME_MAX] = {0}, id[RAUMTEMP_ID_MAX] = {0};
    bool ok = false;
    int ble = -1;                      // -1 = nicht angefragt, 0/1 = Ergebnis

    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
        httpd_query_key_value(query, "t", t, sizeof(t)) == ESP_OK) {
        if (httpd_query_key_value(query, "name", roh, sizeof(roh)) == ESP_OK)
            url_entpacken(roh, name, sizeof(name));
        // Bestaendiger Schluessel des Melders (empfohlen: seine MAC). Fehlt er,
        // dient der Name als Ersatz — ein Skript oder MQTT-Topic soll weiter
        // melden koennen, ohne sich eine ID auszudenken.
        httpd_query_key_value(query, "id", id, sizeof(id));
        char *ende = NULL;
        const float grad = strtof(t, &ende);
        if (ende != t) ok = raumtemp_extern_melden(grad, name, id);

        char f[8] = {0};
        if (httpd_query_key_value(query, "feuchte", f, sizeof(f)) == ESP_OK) {
            const float feuchte = strtof(f, &ende);
            if (ende != f && raumtemp_feuchte_melden(feuchte))
                mqtt_raumsensor_gesehen();   // Feuchte-Entitaet ankuendigen
        }

        char ble_adr[16] = {0}, ble_key[40] = {0};
        if (httpd_query_key_value(query, "ble", ble_adr, sizeof(ble_adr)) == ESP_OK &&
            httpd_query_key_value(query, "key", ble_key, sizeof(ble_key)) == ESP_OK) {
            const ble_anmeldung_t a = (ok && id[0]) ? ble_empfang_anmelden(id, name, ble_adr, ble_key)
                                                    : BLE_ANM_UNGUELTIG;
            ble = (a == BLE_ANM_NEU || a == BLE_ANM_UNVERAENDERT);
        }
        memset(ble_key, 0, sizeof(ble_key));
        memset(query, 0, sizeof(query));
    }

    const raumtemp_stand_t r = raumtemp_stand();
    cJSON *o = cJSON_CreateObject();
    if (!o) return json_senden(req, NULL);
    cJSON_AddBoolToObject(o, "ok", ok);
    if (ble >= 0) cJSON_AddBoolToObject(o, "ble", ble == 1);
    // Kommen die BLE-Pakete dieses Fuehlers an? Nur dann schaltet
    // er auf BLE um und meldet per WLAN nur noch alle wlan_takt_s Sekunden.
    // Fehlt das Feld (aeltere Heizung), bleibt er bei der WLAN-Meldung.
    if (ok && id[0]) {
        cJSON_AddBoolToObject(o, "ble_empfang", ble_empfang_frisch(id));
        cJSON_AddNumberToObject(o, "wlan_takt_s", BLE_WLAN_TAKT_S);
    }

    // Wie der Melder hier heisst. Hat ihm jemand in der Oberflaeche einen
    // Namen gegeben, steht der hier — sonst der eben gemeldete. Der Fuehler
    // kann ihn uebernehmen und auf sein eigenes Display schreiben, damit dort
    // "Wohnzimmer" steht und nicht sein Werksname. Wer ihn ignoriert, verliert
    // nichts: die Heizung zeigt ihren Namen ohnehin an.
    if (ok) {
        // Schluessel genauso bilden wie die Firmware beim Melden, sonst
        // antwortete die Heizung zu einem anderen Fuehler als dem, der fragt.
        const char *gemeldet   = name[0] ? name : "Raumfühler";
        const char *schluessel = id[0]   ? id   : gemeldet;
        char eigen[RAUMTEMP_NAME_MAX];
        cJSON_AddStringToObject(o, "name",
            raumtemp_name(schluessel, eigen, sizeof(eigen)) ? eigen : gemeldet);
    }
    char regel_id[RAUMTEMP_ID_MAX];
    raumtemp_regelfuehler(regel_id, sizeof(regel_id));
    const char *melder_id = id[0] ? id : (name[0] ? name : "Raumfühler");
    cJSON_AddBoolToObject(o, "regelt_uns", ok && strcmp(regel_id, melder_id) == 0);
    cJSON_AddBoolToObject(o, "gueltig", r.quelle != RAUMTEMP_QUELLE_KEINE);
    cJSON_AddStringToObject(o, "quelle", r.name);
    if (r.quelle != RAUMTEMP_QUELLE_KEINE) {
        cJSON_AddNumberToObject(o, "grad", r.grad_c);
        cJSON_AddNumberToObject(o, "alter_s", r.alter_s);
    }
    if (!ok) cJSON_AddStringToObject(o, "fehler",
        "Parameter t fehlt oder liegt ausserhalb -40..60 Grad");
    return json_senden(req, o);
}

// BLE-Empfang der Raumfuehler (die Pakete regeln). Diagnose:
// Empfangsrate, Luecken, Signalstaerke, Werte je angemeldetem Fuehler. Bewusst ein eigener Endpunkt und nicht Teil von /api/state, das
// periodisch an alle Clients geht.
static esp_err_t api_ble_get(httpd_req_t *req) {
    cJSON *o = cJSON_CreateObject();
    if (o) ble_empfang_json(o);
    return json_senden(req, o);
}

// Bluetooth-Fuehler koppeln und entfernen. Rumpf als text/plain, ein Befehl:
//   start            Suche beginnen
//   ja 123456        angezeigter Code stimmt mit dem des Fuehlers ueberein
//   nein 123456      er stimmt nicht
//   ende             abbrechen oder Ergebnis wegraeumen
//   entfernen <id>   Fuehler abmelden und loeschen
// Der Code gehoert in die Antwort: Eine veraltete Seite kann so keinen neuen
// bestaetigen. Antwort ist der Stand wie bei GET.
static esp_err_t api_ble_post(httpd_req_t *req) {
    char rumpf[40] = {0};
    bool ok = req->content_len > 0 && req->content_len < sizeof(rumpf);
    for (size_t n = 0; ok && n < req->content_len;) {
        const int k = httpd_req_recv(req, rumpf + n, req->content_len - n);
        if (k <= 0) ok = false;
        else n += (size_t)k;
    }
    char *wert = strchr(rumpf, ' ');
    if (wert) *wert++ = '\0';

    bool gilt = true;                  // Befehl passt zum derzeitigen Stand
    if (ok && !wert && strcmp(rumpf, "start") == 0) {
        kopplung_starten();
    } else if (ok && !wert && strcmp(rumpf, "ende") == 0) {
        kopplung_beenden();
    } else if (ok && wert && strlen(wert) == 6 && strspn(wert, "0123456789") == 6 &&
               (strcmp(rumpf, "ja") == 0 || strcmp(rumpf, "nein") == 0)) {
        gilt = kopplung_antworten((uint32_t)strtoul(wert, NULL, 10), rumpf[0] == 'j');
    } else if (ok && wert && strcmp(rumpf, "entfernen") == 0) {
        gilt = ble_fuehler_entfernen(wert);
    } else {
        ok = false;
    }
    if (!ok) httpd_resp_set_status(req, "400 Bad Request");
    else if (!gilt) httpd_resp_set_status(req, "409 Conflict");
    cJSON *o = cJSON_CreateObject();
    if (o) {
        cJSON_AddBoolToObject(o, "ok", ok && gilt);
        ble_empfang_json(o);
    }
    return json_senden(req, o);
}

// --- WLAN-Einrichtung ------------------------------------------------------
// Die Zugangsdaten liegen im NVS, nicht in der Firmware. Ein Nachbauer
// verbindet sich also einmal mit dem Hotspot und traegt sein Netz ein,
// statt die Quelltexte anzufassen und neu zu flashen.

static esp_err_t api_wifi_get(httpd_req_t *req) {
    char ssid[WIFI_SSID_MAX];
    const bool gespeichert = settings_get_wifi(ssid, sizeof(ssid), NULL, 0);
    const heater_state_t s = heater_state_snapshot();
    const bool hotspot = wifi_ist_hotspot();

    cJSON *o = cJSON_CreateObject();
    if (!o) return json_senden(req, NULL);
    cJSON_AddBoolToObject(o, "ok", true);
    cJSON_AddBoolToObject(o, "hotspot", hotspot);
    cJSON_AddBoolToObject(o, "verbunden", s.wifi_link && !hotspot);
    cJSON_AddStringToObject(o, "ssid", gespeichert ? ssid : "");
    cJSON_AddNumberToObject(o, "rssi", s.wifi_rssi);

    // Damit die Seite den Hotspot-Zugang anzeigen kann, ohne ihn ein zweites
    // Mal fest einzutragen — Nachbauer aendern ihn nur in app_config.h.
    const char *ap_ssid, *ap_pass;
    wifi_ap_zugang(&ap_ssid, &ap_pass);
    cJSON_AddStringToObject(o, "ap_ssid", ap_ssid);
    cJSON_AddStringToObject(o, "ap_pass", ap_pass);
    return json_senden(req, o);
}

// Dauert ein paar Sekunden — die Seite zeigt solange einen Hinweis.
static esp_err_t api_wifi_scan_get(httpd_req_t *req) {
    static wifi_scan_eintrag_t liste[WIFI_SCAN_MAX];   // nicht auf den Stack
    uint16_t n = WIFI_SCAN_MAX;
    const esp_err_t err = wifi_scan(liste, &n);

    cJSON *o = cJSON_CreateObject();
    if (!o) return json_senden(req, NULL);
    cJSON_AddBoolToObject(o, "ok", err == ESP_OK);
    if (err != ESP_OK)
        cJSON_AddStringToObject(o, "fehler", esp_err_to_name(err));

    cJSON *arr = cJSON_AddArrayToObject(o, "netze");
    for (uint16_t i = 0; arr && i < n; i++) {
        if (!liste[i].ssid[0]) continue;              // versteckte SSID
        cJSON *e = cJSON_CreateObject();
        if (!e) break;
        cJSON_AddStringToObject(e, "ssid", liste[i].ssid);
        cJSON_AddNumberToObject(e, "rssi", liste[i].rssi);
        cJSON_AddBoolToObject(e, "offen", liste[i].offen);
        cJSON_AddItemToArray(arr, e);
    }
    return json_senden(req, o);
}

// Zugangsdaten uebernehmen. Bewusst POST mit JSON-Rumpf: in einer GET-URL
// stuende das WLAN-Passwort im Browserverlauf und in jedem Server-Log.
static esp_err_t api_wifi_save_post(httpd_req_t *req) {
    if (c6_update_busy()) {
        httpd_resp_set_status(req, "409 Conflict");
        return httpd_resp_sendstr(req, "C6-Update aktiv");
    }
    char rumpf[256];
    if (req->content_len <= 0 || req->content_len >= (int)sizeof(rumpf)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Rumpf zu gross");
        return ESP_FAIL;
    }
    int gelesen = 0;
    while (gelesen < req->content_len) {
        int r = httpd_req_recv(req, rumpf + gelesen, req->content_len - gelesen);
        if (r <= 0) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Abbruch beim Lesen");
            return ESP_FAIL;
        }
        gelesen += r;
    }
    rumpf[gelesen] = '\0';

    cJSON *in = cJSON_Parse(rumpf);
    const cJSON *j_ssid = cJSON_GetObjectItemCaseSensitive(in, "ssid");
    const cJSON *j_pass = cJSON_GetObjectItemCaseSensitive(in, "pass");

    esp_err_t err = ESP_ERR_INVALID_ARG;
    if (cJSON_IsString(j_ssid) && j_ssid->valuestring[0])
        err = settings_set_wifi(j_ssid->valuestring,
                                cJSON_IsString(j_pass) ? j_pass->valuestring : "");
    cJSON_Delete(in);

    // Der Funk wird beim Start eingerichtet — der Wechsel braucht einen
    // Neustart. Erst antworten, damit die Seite die Meldung noch bekommt.
    if (err == ESP_OK) {
        const esp_timer_create_args_t ta = { .callback = neustart_cb, .name = "reboot_wifi" };
        esp_timer_handle_t t;
        if (esp_timer_create(&ta, &t) == ESP_OK)
            esp_timer_start_once(t, 1200 * 1000);
    }

    cJSON *o = cJSON_CreateObject();
    if (!o) return json_senden(req, NULL);
    cJSON_AddBoolToObject(o, "ok", err == ESP_OK);
    cJSON_AddBoolToObject(o, "neustart", err == ESP_OK);
    if (err != ESP_OK)
        cJSON_AddStringToObject(o, "fehler", "SSID fehlt oder ist zu lang");
    return json_senden(req, o);
}

// PIN pruefen: /api/pin?pin=1234 — der Geschuetzt-Reiter fragt damit einmal
// nach, bevor er die Regler freigibt. Jeder falsche Versuch zaehlt.
static esp_err_t api_pin_get(httpd_req_t *req) {
    char query[32], pin[8] = {0};
    pin_ergebnis_t lage = PIN_GESPERRT;
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK &&
        httpd_query_key_value(query, "pin", pin, sizeof(pin)) == ESP_OK)
        lage = settings_pin_pruefen(pin[0] ? pin : NULL);

    cJSON *o = cJSON_CreateObject();
    if (!o) return json_senden(req, NULL);
    cJSON_AddBoolToObject(o, "ok", lage == PIN_OK);
    cJSON_AddStringToObject(o, "ergebnis",
                            lage == PIN_OK ? "ok" :
                            lage == PIN_FALSCH ? "falsch" : "gesperrt");
    cJSON_AddNumberToObject(o, "sperre_s", settings_pin_sperre_s());
    return json_senden(req, o);
}

// PIN aendern: POST mit {"alt":"1688","neu":"4711"} — die alte muss stimmen.
static esp_err_t api_pin_post(httpd_req_t *req) {
    char rumpf[96];
    if (req->content_len <= 0 || req->content_len >= (int)sizeof(rumpf)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Rumpf zu gross");
        return ESP_FAIL;
    }
    int gelesen = 0;
    while (gelesen < req->content_len) {
        int r = httpd_req_recv(req, rumpf + gelesen, req->content_len - gelesen);
        if (r <= 0) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Abbruch beim Lesen");
            return ESP_FAIL;
        }
        gelesen += r;
    }
    rumpf[gelesen] = '\0';

    cJSON *in = cJSON_Parse(rumpf);
    const cJSON *j_alt = cJSON_GetObjectItemCaseSensitive(in, "alt");
    const cJSON *j_neu = cJSON_GetObjectItemCaseSensitive(in, "neu");

    const char *fehler = NULL;
    if (settings_pin_pruefen(cJSON_IsString(j_alt) ? j_alt->valuestring : NULL)
        != PIN_OK)
        fehler = "Alte PIN falsch oder gesperrt";
    else if (settings_set_pin(cJSON_IsString(j_neu) ? j_neu->valuestring : NULL)
             != ESP_OK)
        fehler = "Neue PIN muss aus genau 4 Ziffern bestehen";
    cJSON_Delete(in);

    cJSON *o = cJSON_CreateObject();
    if (!o) return json_senden(req, NULL);
    cJSON_AddBoolToObject(o, "ok", fehler == NULL);
    if (fehler) cJSON_AddStringToObject(o, "fehler", fehler);
    return json_senden(req, o);
}

// MQTT-Zugang anzeigen — ohne Passwort, das bleibt im NVS.
static esp_err_t api_mqtt_get(httpd_req_t *req) {
    mqtt_zugang_t z;
    const bool da = settings_get_mqtt(&z);

    cJSON *o = cJSON_CreateObject();
    if (!o) return json_senden(req, NULL);
    cJSON_AddBoolToObject(o, "ok", true);
    cJSON_AddBoolToObject(o, "aktiv", da);
    cJSON_AddBoolToObject(o, "verbunden", mqtt_verbunden());
    cJSON_AddStringToObject(o, "uri", da ? z.uri : "");
    cJSON_AddStringToObject(o, "user", da ? z.user : "");
    cJSON_AddStringToObject(o, "rt_topic", da ? z.rt_topic : "");
    return json_senden(req, o);
}

// Zugang uebernehmen. POST mit JSON-Rumpf wie beim WLAN — das Passwort
// gehoert nicht in eine GET-URL. Leere URI schaltet MQTT ab. Ein leeres
// "pass" bei vorhandenem alten Zugang laesst das alte Passwort stehen,
// damit die Seite es nie zurueckschicken muss.
static esp_err_t api_mqtt_save_post(httpd_req_t *req) {
    char rumpf[384];
    if (req->content_len <= 0 || req->content_len >= (int)sizeof(rumpf)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Rumpf zu gross");
        return ESP_FAIL;
    }
    int gelesen = 0;
    while (gelesen < req->content_len) {
        int r = httpd_req_recv(req, rumpf + gelesen, req->content_len - gelesen);
        if (r <= 0) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Abbruch beim Lesen");
            return ESP_FAIL;
        }
        gelesen += r;
    }
    rumpf[gelesen] = '\0';

    cJSON *in = cJSON_Parse(rumpf);
    const cJSON *j_uri  = cJSON_GetObjectItemCaseSensitive(in, "uri");
    const cJSON *j_user = cJSON_GetObjectItemCaseSensitive(in, "user");
    const cJSON *j_pass = cJSON_GetObjectItemCaseSensitive(in, "pass");
    const cJSON *j_rt   = cJSON_GetObjectItemCaseSensitive(in, "rt_topic");

    const char *uri  = cJSON_IsString(j_uri)  ? j_uri->valuestring  : "";
    const char *user = cJSON_IsString(j_user) ? j_user->valuestring : "";
    const char *pass = cJSON_IsString(j_pass) ? j_pass->valuestring : "";
    const char *rt   = cJSON_IsString(j_rt)   ? j_rt->valuestring   : "";

    mqtt_zugang_t alt;
    if (!pass[0] && settings_get_mqtt(&alt))
        pass = alt.pass;                       // Passwort unveraendert lassen

    const esp_err_t err = settings_set_mqtt(uri, user, pass, rt);
    cJSON_Delete(in);
    if (err == ESP_OK) mqtt_neustart();

    cJSON *o = cJSON_CreateObject();
    if (!o) return json_senden(req, NULL);
    cJSON_AddBoolToObject(o, "ok", err == ESP_OK);
    if (err != ESP_OK)
        cJSON_AddStringToObject(o, "fehler", "Eingabe zu lang oder ungueltig");
    return json_senden(req, o);
}

// Mitschnitt abholen — damit man beim Einbau an der Heizung nicht mit dem
// Laptop am USB-Kabel danebenstehen muss.
//   /api/log                    die letzten Logzeilen
//   /api/log?was=frames         die letzten Bus-Frames als Hex
//   /api/log?was=vorher         die letzten Zeilen vor dem Neustart
//   /api/log?seit=<nr>          nur Neues (fortlaufende Nummer aus "stand")
//
// Die Antwort geht stueckweise raus (httpd_resp_send_chunk): ein fertiges
// JSON waeren einige Kilobyte, und der httpd-Task hat 4 kB Stack.
static esp_err_t api_log_get(httpd_req_t *req) {
    char query[64], v[16];
    uint32_t seit = 0;
    bool frames = false, vorher = false;

    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK) {
        if (httpd_query_key_value(query, "seit", v, sizeof(v)) == ESP_OK)
            seit = (uint32_t)strtoul(v, NULL, 10);
        if (httpd_query_key_value(query, "was", v, sizeof(v)) == ESP_OK) {
            frames = strcmp(v, "frames") == 0;
            vorher = strcmp(v, "vorher") == 0;
        }
    }

    const uint32_t stand = frames ? logbuch_frame_stand() :
                           vorher ? logbuch_vorher_anzahl() : logbuch_text_stand();
    const uint32_t tiefe = frames ? LOGBUCH_FRAME_ANZAHL : LOGBUCH_TEXT_ZEILEN;
    // Weiter zurueck als der Ring reicht, geht nicht — dann faengt die
    // Antwort eben spaeter an, und "ab" sagt dem Abrufer, was er verpasst hat.
    uint32_t ab = (stand > tiefe && seit < stand - tiefe) ? stand - tiefe : seit;

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");

    char stueck[LOGBUCH_ZEILE_MAX * 2 + 16];
    int n = snprintf(stueck, sizeof(stueck), "{\"stand\":%lu,\"ab\":%lu,\"%s\":[",
                     (unsigned long)stand, (unsigned long)ab,
                     frames ? "frames" : "zeilen");
    httpd_resp_send_chunk(req, stueck, n);

    // Gezaehlt wird, was wirklich rausgeht: Zwischen "ab" und "stand" kann ein
    // Eintrag aus dem Ring fallen, waehrend die Antwort laeuft. Haenge man das
    // Komma an der Schleifenzaehler auf, begaenne die Liste nach einem
    // uebersprungenen ersten Eintrag mit "[," — und waere ungueltiges JSON.
    uint32_t gesendet = 0;
    for (uint32_t nr = ab; nr < stand; nr++) {
        const char *komma = gesendet ? "," : "";
        if (frames) {
            uint32_t zeit = 0; bool tx = false;
            uint8_t roh[LOGBUCH_FRAME_MAX]; size_t len = sizeof(roh);
            if (!logbuch_frame_holen(nr, &zeit, &tx, roh, &len)) continue;

            n = snprintf(stueck, sizeof(stueck), "%s{\"t\":%lu,\"tx\":%s,\"b\":\"",
                         komma, (unsigned long)zeit, tx ? "true" : "false");
            for (size_t i = 0; i < len && n < (int)sizeof(stueck) - 8; i++)
                n += snprintf(stueck + n, sizeof(stueck) - n, "%02X", roh[i]);
            n += snprintf(stueck + n, sizeof(stueck) - n, "\"}");
        } else {
            char zeile[LOGBUCH_ZEILE_MAX];
            if (!(vorher ? logbuch_vorher_holen(nr, zeile, sizeof(zeile))
                         : logbuch_text_holen(nr, zeile, sizeof(zeile)))) continue;

            n = snprintf(stueck, sizeof(stueck), "%s\"", komma);
            // Anfuehrungszeichen und Schraegstriche maskieren; alles andere
            // hat der Mitschnitt schon beim Ablegen aussortiert.
            for (const char *p = zeile; *p && n < (int)sizeof(stueck) - 4; p++) {
                if (*p == '"' || *p == '\\') stueck[n++] = '\\';
                stueck[n++] = *p;
            }
            stueck[n++] = '"';
        }
        httpd_resp_send_chunk(req, stueck, n);
        gesendet++;
    }

    httpd_resp_send_chunk(req, "]}", 2);
    return httpd_resp_send_chunk(req, NULL, 0);   // Ende der Antwort
}

// ---------------------------------------------------------------------------
// Update ueber Netz (POST /api/ota?pin=…)
//
// Der Rumpf ist das rohe Firmware-Abbild (build/dieselheizung-fw.bin).
// Geschrieben wird immer in die gerade NICHT laufende App-Partition; erst wenn
// das Abbild vollstaendig angekommen und von esp_ota_end() geprueft ist, wird
// umgeschaltet. Ein Abbruch mitten im Upload kostet damit nichts — die
// laufende Fassung liegt unangetastet daneben.
//
// Hinter der PIN, aus demselben Grund wie die Gemischwerte: Ein offener
// Update-Endpunkt im Heimnetz waere die bequemste Art, sich das Geraet zu
// zerschiessen. Die Pruefung sitzt hier in der Firmware, nicht in der Seite.
// ---------------------------------------------------------------------------
static esp_err_t ota_empfangen(httpd_req_t *req) {
    char query[64], pin[8] = {0};
    if (httpd_req_get_url_query_str(req, query, sizeof(query)) == ESP_OK)
        httpd_query_key_value(query, "pin", pin, sizeof(pin));
    if (settings_pin_pruefen(pin[0] ? pin : NULL) != PIN_OK) {
        ESP_LOGW(TAG, "Update abgelehnt: PIN falsch oder gesperrt");
        httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "PIN falsch oder gesperrt");
        return ESP_FAIL;
    }

    const esp_partition_t *ziel = esp_ota_get_next_update_partition(NULL);
    if (!ziel) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                            "Keine zweite App-Partition — altes Flash-Layout?");
        return ESP_FAIL;
    }
    if (req->content_len <= 0 || (size_t)req->content_len > ziel->size) {
        ESP_LOGE(TAG, "Abbild passt nicht: %d Byte, Partition %lu",
                 req->content_len, (unsigned long)ziel->size);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Abbild zu gross oder leer");
        return ESP_FAIL;
    }

    if (!controller_wartung_beginnen()) {
        httpd_resp_set_status(req, "409 Conflict");
        httpd_resp_set_type(req, "text/plain; charset=utf-8");
        httpd_resp_sendstr(req, "Update nur bei frisch bestätigtem Stillstand, "
                               "ohne Priming oder ausstehende Befehle möglich.");
        return ESP_FAIL;
    }

    // Anzeige dunkel, bevor irgendetwas am Flash passiert.
    //
    // Beim Loeschen und Beschreiben ist der Flash-Cache zeitweise aus; die
    // Anzeige bekommt in diesen Fenstern keinen Nachschub und flackert
    // hellblau, mit der Schrift schwach durchscheinend. Harmlos, sieht aber
    // nach einem sterbenden Geraet aus — wer davorsteht, soll nicht auf die
    // Idee kommen, den Stecker zu ziehen.
    //
    // VOR esp_ota_begin(): Dort wird die Zielpartition am Stueck geloescht,
    // und das ist der laute Teil. Beim ersten Versuch stand das Abdunkeln
    // dahinter — es flackerte unveraendert, weil zu dem Zeitpunkt schon alles
    // vorbei war. Loeschen dauert Sekunden (der Task-Watchdog schlug dabei
    // an), Schreiben sind kurze Nadelstiche.
    //
    // Nur das Licht, nicht das Panel: Die Oberflaeche laeuft weiter und steht
    // unveraendert da, sobald es wieder hell wird.
    const int licht = display_backlight_get();
    display_backlight_set(0);

    // Aus demselben Grund schweigt der Bus-Watchdog waehrenddessen: Beim Loeschen
    // und Beschreiben des Flash steht dessen Cache, und der Bus-Master kommt
    // sekundenlang nicht dazu, sich zu melden. Ohne die Pause wuerde
    // ausgerechnet ein laufendes Update den Neustart ausloesen.
    controller_bus_watchdog_pausieren(true);

    ESP_LOGW(TAG, "Update beginnt: %d Byte nach %s", req->content_len, ziel->label);
    esp_ota_handle_t h;
    esp_err_t err = esp_ota_begin(ziel, req->content_len, &h);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_begin: %s", esp_err_to_name(err));
        display_backlight_set(licht);
        controller_bus_watchdog_pausieren(false);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Partition nicht bereit");
        controller_wartung_beenden();
        return ESP_FAIL;
    }

    // Weder auf den Stack (der httpd-Task hat 6 kB fuer alle Handler zusammen)
    // noch statisch: Statisch waeren es 4 kB internes RAM, dauerhaft belegt fuer
    // etwas, das ein paar Mal im Jahr laeuft — und davon ist auf diesem Board
    // nichts uebrig. Ein statischer Puffer dieser Groesse liess die Firmware
    // schon vor app_main sterben ("vApplicationGetTimerTaskMemory ... !=NULL":
    // die FreeRTOS-Timer-Task bekam keinen Stack mehr). Also aus dem PSRAM,
    // und nur solange das Update laeuft.
    const size_t PUF = 4096;
    char *puf = heap_caps_malloc(PUF, MALLOC_CAP_SPIRAM);
    if (!puf) {
        display_backlight_set(licht);
        controller_bus_watchdog_pausieren(false);
        esp_ota_abort(h);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Kein Speicher");
        controller_wartung_beenden();
        return ESP_FAIL;
    }
    int rest = req->content_len;
    while (rest > 0) {
        const int will = (rest < (int)PUF) ? rest : (int)PUF;
        const int r = httpd_req_recv(req, puf, will);
        if (r <= 0) {
            // Abbruch mitten im Upload: aufraeumen und die alte Fassung
            // weiterlaufen lassen. Umgeschaltet wurde noch nichts.
            ESP_LOGE(TAG, "Update abgebrochen, %d Byte fehlten", rest);
            display_backlight_set(licht);
            controller_bus_watchdog_pausieren(false);
            free(puf);
            esp_ota_abort(h);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Abbruch beim Lesen");
            controller_wartung_beenden();
            return ESP_FAIL;
        }
        if ((err = esp_ota_write(h, puf, r)) != ESP_OK) {
            ESP_LOGE(TAG, "esp_ota_write: %s", esp_err_to_name(err));
            display_backlight_set(licht);
            controller_bus_watchdog_pausieren(false);
            free(puf);
            esp_ota_abort(h);
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Schreibfehler");
            controller_wartung_beenden();
            return ESP_FAIL;
        }
        rest -= r;
    }
    free(puf);
    display_backlight_set(licht);
    controller_bus_watchdog_pausieren(false);

    // Prueft Pruefsumme und Kopf des Abbilds. Erst danach umschalten.
    if ((err = esp_ota_end(h)) != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_end: %s", esp_err_to_name(err));
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                            err == ESP_ERR_OTA_VALIDATE_FAILED
                                ? "Abbild ungueltig — keine Firmware fuer dieses Geraet?"
                                : "Abschluss fehlgeschlagen");
        controller_wartung_beenden();
        return ESP_FAIL;
    }
    if ((err = esp_ota_set_boot_partition(ziel)) != ESP_OK) {
        ESP_LOGE(TAG, "set_boot_partition: %s", esp_err_to_name(err));
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Umschalten fehlgeschlagen");
        controller_wartung_beenden();
        return ESP_FAIL;
    }

    ESP_LOGW(TAG, "Update geschrieben nach %s — Neustart", ziel->label);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_sendstr(req, "{\"ok\":true,\"neustart\":true}");

    // Erst antworten, dann neu starten — sonst sieht die Seite nur einen
    // Abbruch und meldete einen Fehler, obwohl das Update gelungen ist.
    const esp_timer_create_args_t ta = { .callback = neustart_cb, .name = "reboot_ota" };
    esp_timer_handle_t t;
    if (esp_timer_create(&ta, &t) == ESP_OK) esp_timer_start_once(t, 800 * 1000);
    return ESP_OK;
}

static esp_err_t api_ota_post(httpd_req_t *req) {
    if (!wifi_ota_sperren()) {
        httpd_resp_set_status(req, "503 Service Unavailable");
        return httpd_resp_sendstr(req, "WLAN verbindet sich neu. Bitte erneut versuchen.");
    }
    const esp_err_t err = ota_empfangen(req);
    wifi_ota_freigeben();
    return err;
}

// ---------------------------------------------------------------------------
// WebSocket-Push (/ws)
//
// Die Flutter-App hing mit ihrem Ein-Sekunden-Takt sichtbar hinter dem Display
// her. Statt sie haeufiger fragen zu lassen, schiebt das Geraet den Zustand
// jetzt von sich aus. /api/state bleibt unveraendert bestehen: die Webseite und
// jeder aeltere Client laufen damit weiter wie bisher.
//
// Bewusst simpel gehalten — es wird stumpf getaktet gesendet, nicht auf
// Aenderung geprueft. Uhrzeit und Laufzeit im JSON aendern sich ohnehin jede
// Sekunde, ein Vergleich wuerde also fast nie greifen und nur Rechenzeit und
// eine zweite Pufferkopie kosten. Bei ~700 Byte alle 250 ms sind das rund
// 3 kB/s pro Client.
// ---------------------------------------------------------------------------
// 500 ms statt 250: Der Zustand ändert sich nicht schneller, als man ihn
// ablesen kann, und auf einer schwachen Funkstrecke zählt jedes Paket, das
// nicht gesendet werden muss. Gegen das Display fällt der Unterschied nicht
// auf — gegen sekündliches Polling schon.
#define WS_TAKT_MS       500
#define MAX_OFFENE_SOCKETS 10   // muss zu config.max_open_sockets passen

static esp_err_t ws_handler(httpd_req_t *req) {
    // ACHTUNG: Beim Handshake laeuft dieser Handler NICHT. esp_http_server
    // beantwortet den Handshake selbst und kehrt vorher zurueck
    // (httpd_uri.c: "If the request is websocket handshake, then do not call
    // the uri->handler"). Ein "hier merke ich mir den neuen Client" gaebe es
    // also nie — deshalb holt sich der Push-Task die Clients unten direkt
    // beim Server. Aufgerufen wird der Handler nur fuer eingehende Rahmen.

    // Ping/Pong und Close erledigt der Server selbst. Was ein Client sonst
    // schickt, brauchen wir nicht (Befehle laufen ueber /api/cmd) — abgeholt
    // werden muss der Rahmen trotzdem, sonst verstopft er den Socket.
    httpd_ws_frame_t f = { .type = HTTPD_WS_TYPE_TEXT };
    esp_err_t r = httpd_ws_recv_frame(req, &f, 0);      // erst nur die Laenge
    if (r != ESP_OK) return r;
    if (f.len == 0) return ESP_OK;

    uint8_t rahmen[128];
    if (f.len >= sizeof(rahmen)) {
        ESP_LOGW(TAG, "WebSocket-Rahmen zu gross (%u Byte), Verbindung wird beendet",
                 (unsigned)f.len);
        return ESP_FAIL;
    }
    f.payload = rahmen;
    return httpd_ws_recv_frame(req, &f, sizeof(rahmen) - 1);
}

// Sendet an jeden offenen Socket, der ein WebSocket ist. Der Server fuehrt
// die Liste ohnehin — eine eigene waere nur eine zweite Wahrheit, die beim
// Trennen veralten kann. Rueckgabe: Anzahl belieferter Clients.
static int ws_broadcast(const char *json, size_t len) {
    int    fds[MAX_OFFENE_SOCKETS];
    size_t anzahl = MAX_OFFENE_SOCKETS;
    if (httpd_get_client_list(s_server, &anzahl, fds) != ESP_OK) return 0;

    httpd_ws_frame_t f = {
        .final   = true,
        .type    = HTTPD_WS_TYPE_TEXT,
        .payload = (uint8_t *)json,
        .len     = len,
    };
    int beliefert = 0;
    for (size_t i = 0; i < anzahl; i++) {
        if (httpd_ws_get_fd_info(s_server, fds[i]) != HTTPD_WS_CLIENT_WEBSOCKET)
            continue;                       // gewoehnliche HTTP-Verbindung
        if (httpd_ws_send_frame_async(s_server, fds[i], &f) == ESP_OK)
            beliefert++;
        // Fehler brauchen kein Aufraeumen: den Socket schliesst der Server,
        // und beim naechsten Takt steht er nicht mehr in der Liste.
    }
    return beliefert;
}

// Eigener Task mit einem einmalig angelegten Heap-Puffer. Ein lokales
// char[STATE_JSON_MAX] liess seit test4 bei der Zahlenformatierung mit
// Heizungsdaten den 5-kB-Stack ueberlaufen, auch ohne WebSocket-Clients.
static void ws_push_task(void *arg) {
    (void)arg;
    char *json = malloc(STATE_JSON_MAX);
    if (!json) {
        ESP_LOGE(TAG, "WebSocket-Zustandspuffer nicht anlegbar");
        vTaskDelete(NULL);
        return;
    }
    int  zuletzt = 0, gleichstand = 0;

    while (true) {
        vTaskDelay(pdMS_TO_TICKS(WS_TAKT_MS));
        if (!s_server) continue;

        int n = state_json_bauen(json, STATE_JSON_MAX);
        if (n < 0 || n >= STATE_JSON_MAX) {
            ESP_LOGE(TAG, "Zustands-JSON passt nicht in den Puffer (%d Bytes)", n);
            continue;
        }
        // Nicht bei jeder Schwankung melden: Auf einer schwachen Funkstrecke
        // scheitert schon mal ein einzelnes Senden, und der Zaehler wackelt
        // zwischen 0 und 1. Das hat den Mitschnitt zugemuellt, bis die
        // brauchbaren Meldungen aus dem Ring gefallen waren. Erst nach
        // mehreren Takten in Folge gilt eine Aenderung als echt.
        int jetzt = ws_broadcast(json, (size_t)n);
        if (jetzt == zuletzt) {
            gleichstand = 0;
        } else if (++gleichstand >= 4) {          // ~2 Sekunden
            ESP_LOGI(TAG, "WebSocket-Clients: %d", jetzt);
            zuletzt = jetzt;
            gleichstand = 0;
        }
    }
}

// Im Hotspot zeigt der DNS-Dienst jede Adresse auf dieses Geraet. Damit die
// Betriebssysteme daraus ein "Anmeldung erforderlich" machen, muss jede
// unbekannte Adresse umgeleitet werden — das deckt die Pruefadressen von
// Android (/generate_204), iOS (/hotspot-detect.html) und Windows
// (/ncsi.txt) in einem Aufwasch ab. Im Heimnetz bleibt es bei 404.
static esp_err_t nicht_gefunden(httpd_req_t *req, httpd_err_code_t fehler) {
    if (!wifi_ist_hotspot()) {
        httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Nicht gefunden");
        return ESP_FAIL;
    }
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    httpd_resp_send(req, NULL, 0);
    return ESP_OK;
}

void webserver_start(void) {
    // Wird bei jedem GOT_IP gerufen — nach einem Reconnect laeuft der Server
    // aber noch und Port 80 ist belegt. Ohne diese Sperre scheiterte
    // httpd_start dann jedes Mal mit einer Fehlermeldung im Log.
    if (s_server) return;

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.lru_purge_enable = true;
    // Platz fuer WLAN, getrenntes C6-Update und BLE-Diagnose (Vorgabe sind 8).
    // 28 bei derzeit 25 belegten — die Grenze schweigend zu reissen hiesse,
    // dass ein Endpunkt einfach fehlt und niemand weiss, warum.
    config.max_uri_handlers = 28;
    // WebSocket-Clients halten ihren Socket dauerhaft offen. Mit der Vorgabe
    // von 7 blieben neben App und Webseite kaum noch Verbindungen fuer die
    // gewoehnlichen Anfragen — die Obergrenze ist CONFIG_LWIP_MAX_SOCKETS
    // (16) minus 3. Wird es doch eng, wirft lru_purge den aeltesten raus.
    config.max_open_sockets = MAX_OFFENE_SOCKETS;
    // Vorgabe sind 4 kB. Die Handler bauen ihre Antworten auf dem Stack, und
    // die Einstellungsseite liefert inzwischen auch die Fuehlerliste mit —
    // lieber etwas Luft als ein Ueberlauf, der als Absturz erscheint.
    config.stack_size = 6144;
    // Vorgabe sind 5 s je Lese-/Schreibvorgang. Das genuegt fuer die kurzen
    // Abfragen, aber ein Firmware-Update schiebt zwei Megabyte durch — auf
    // einer schwachen Funkstrecke reicht eine Huerde von fuenf Sekunden
    // (Retransmit, kurzer Funkschatten), und der Upload braeche kurz vor
    // Schluss ab. 15 s kosten nichts: Sie greifen nur, wenn ohnehin nichts
    // mehr kommt.
    config.recv_wait_timeout = 15;
    config.send_wait_timeout = 15;
    httpd_handle_t server = NULL;
    if (httpd_start(&server, &config) != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start fehlgeschlagen");
        return;
    }
    s_server = server;
    static const httpd_uri_t u_root  = { .uri = "/",          .method = HTTP_GET, .handler = root_get };
    static const httpd_uri_t u_tank  = { .uri = "/api/tank", .method = HTTP_POST, .handler = api_tank_post };
    static const httpd_uri_t u_tw_get = { .uri = "/api/tankwaage", .method = HTTP_GET, .handler = api_tankwaage_get };
    static const httpd_uri_t u_tw_post = { .uri = "/api/tankwaage", .method = HTTP_POST, .handler = api_tankwaage_post };
    static const httpd_uri_t u_state = { .uri = "/api/state", .method = HTTP_GET, .handler = api_state_get };
    static const httpd_uri_t u_cmd   = { .uri = "/api/cmd",   .method = HTTP_GET, .handler = api_cmd_get };
    static const httpd_uri_t u_zeit  = { .uri = "/api/zeit",  .method = HTTP_GET, .handler = api_zeit_get };
    static const httpd_uri_t u_set   = { .uri = "/api/settings", .method = HTTP_GET, .handler = api_settings_get };
    static const httpd_uri_t u_lang = { .uri = "/api/language", .method = HTTP_POST, .handler = api_language_post };
    static const httpd_uri_t u_plan  = { .uri = "/api/zeitplan", .method = HTTP_GET, .handler = api_zeitplan_get };
    static const httpd_uri_t u_rtemp = { .uri = "/api/raumtemp",  .method = HTTP_GET,  .handler = api_raumtemp_get };
    static const httpd_uri_t u_wifi  = { .uri = "/api/wifi",      .method = HTTP_GET,  .handler = api_wifi_get };
    static const httpd_uri_t u_wscan = { .uri = "/api/wifi/scan", .method = HTTP_GET,  .handler = api_wifi_scan_get };
    static const httpd_uri_t u_wsave = { .uri = "/api/wifi/save", .method = HTTP_POST, .handler = api_wifi_save_post };
    static const httpd_uri_t u_mqtt  = { .uri = "/api/mqtt",      .method = HTTP_GET,  .handler = api_mqtt_get };
    static const httpd_uri_t u_msave = { .uri = "/api/mqtt/save", .method = HTTP_POST, .handler = api_mqtt_save_post };
    static const httpd_uri_t u_pin   = { .uri = "/api/pin",       .method = HTTP_GET,  .handler = api_pin_get };
    static const httpd_uri_t u_pinp  = { .uri = "/api/pin",       .method = HTTP_POST, .handler = api_pin_post };
    static const httpd_uri_t u_log   = { .uri = "/api/log",       .method = HTTP_GET,  .handler = api_log_get };
    static const httpd_uri_t u_ota   = { .uri = "/api/ota",       .method = HTTP_POST, .handler = api_ota_post };
    static const httpd_uri_t u_c6    = { .uri = "/api/c6",        .method = HTTP_GET, .handler = c6_update_status_get };
    static const httpd_uri_t u_c6ota = { .uri = "/api/c6/ota",    .method = HTTP_POST, .handler = c6_update_post };
    static const httpd_uri_t u_ble   = { .uri = "/api/ble",       .method = HTTP_GET,  .handler = api_ble_get };
    static const httpd_uri_t u_blep  = { .uri = "/api/ble",       .method = HTTP_POST, .handler = api_ble_post };
    static const httpd_uri_t u_ws    = { .uri = "/ws",            .method = HTTP_GET,  .handler = ws_handler,
                                         .is_websocket = true };
    httpd_register_uri_handler(server, &u_root);
    httpd_register_uri_handler(server, &u_tank);
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &u_tw_get));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &u_tw_post));
    httpd_register_uri_handler(server, &u_state);
    httpd_register_uri_handler(server, &u_cmd);
    httpd_register_uri_handler(server, &u_zeit);
    httpd_register_uri_handler(server, &u_set);
    httpd_register_uri_handler(server, &u_lang);
    httpd_register_uri_handler(server, &u_plan);
    httpd_register_uri_handler(server, &u_rtemp);
    httpd_register_uri_handler(server, &u_wifi);
    httpd_register_uri_handler(server, &u_wscan);
    httpd_register_uri_handler(server, &u_wsave);
    httpd_register_uri_handler(server, &u_mqtt);
    httpd_register_uri_handler(server, &u_msave);
    httpd_register_uri_handler(server, &u_pin);
    httpd_register_uri_handler(server, &u_pinp);
    httpd_register_uri_handler(server, &u_log);
    httpd_register_uri_handler(server, &u_ota);
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &u_c6));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &u_c6ota));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &u_ble));
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &u_blep));
    httpd_register_uri_handler(server, &u_ws);
    httpd_register_err_handler(server, HTTPD_404_NOT_FOUND, nicht_gefunden);

    // JSON-Puffer liegt im Heap; Stack bleibt fuer cJSON/Zahlenformatierung.
    xTaskCreate(ws_push_task, "ws_push", 5120, NULL, 4, NULL);
    ESP_LOGI(TAG, "Webserver laeuft: http://<ip>/ (WebSocket unter /ws)");
}

bool webserver_bereit(void) { return s_server != NULL; }
