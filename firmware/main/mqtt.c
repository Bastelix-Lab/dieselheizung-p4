#include "mqtt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_timer.h"
#include "esp_app_desc.h"
#include "mqtt_client.h"
#include "cJSON.h"

#include "bluewire.h"
#include "settings.h"
#include "tankstand.h"
#include "heater_state.h"
#include "controller.h"
#include "raumtemp.h"
#include "ble_empfang.h"
#include "fuehlerfunk.h"

static const char *TAG = "mqtt";

#define STATE_INTERVALL_MS  3000

static esp_mqtt_client_handle_t s_client;
static SemaphoreHandle_t s_lock;              // schuetzt s_client bei Neustart
static volatile bool s_connected;
static TaskHandle_t s_task;

// Geraete-Kennung aus der MAC, einmal gebaut: Nachbauer koennen mehrere
// Geraete an denselben Broker haengen, ohne sich in die Quere zu kommen.
static char s_id[24];                          // dieselheizung-a1b2c3
static char s_base[32];                        // dieselheizung/a1b2c3
static char s_tank_topic[64];
static char s_rt_topic[MQTT_TOPIC_MAX];        // Abo fuer die Raumtemperatur
static volatile bool s_feuchte_bekannt;        // je Luftfeuchte gesehen?
static volatile bool s_akku_bekannt;           // je Akkuspannung des Regelfuehlers gesehen?
static volatile bool s_disc_neu;               // Discovery beim naechsten Takt neu senden

static void kennung_bauen(void) {
    if (s_id[0]) return;
    // Nicht ESP_MAC_WIFI_STA: das Funkmodul ist der C6, auf der P4 kommen
    // dafuer nur Nullen. Die eFuse-Basis-MAC des P4 ist immer da und eindeutig.
    uint8_t mac[6] = {0};
    esp_efuse_mac_get_default(mac);
    snprintf(s_id, sizeof(s_id), "dieselheizung-%02x%02x%02x",
             mac[3], mac[4], mac[5]);
    snprintf(s_base, sizeof(s_base), "dieselheizung/%02x%02x%02x",
             mac[3], mac[4], mac[5]);
}

// --- Discovery ---------------------------------------------------------------

// Topic: homeassistant/<komponente>/<id>_<objekt>/config, retained — Home
// Assistant merkt sich die Entitaet damit ueber Neustarts hinweg.
static void disc_senden(const char *komponente, const char *objekt,
                        const char *rumpf) {
    const size_t len = strlen(rumpf);
    if (len < 3 || rumpf[0] != '{' || rumpf[len - 1] != '}') return;
    // Offizielle MQTT-Discovery-Herkunft, zentral fuer jede Entitaet.
    // Nur das kleine Origin-Objekt serialisieren: kein zweiter kompletter
    // JSON-Baum und kein zusaetzlicher grosser Stackpuffer.
    cJSON *origin = cJSON_CreateObject();
    if (!origin) return;
    const bool vollstaendig = cJSON_AddStringToObject(origin, "name", "Bastelix-Lab") &&
        cJSON_AddStringToObject(origin, "sw_version", esp_app_get_description()->version) &&
        cJSON_AddStringToObject(origin, "support_url", "https://bastelix-lab.com");
    char *herkunft = vollstaendig ? cJSON_PrintUnformatted(origin) : NULL;
    cJSON_Delete(origin);
    if (!herkunft) return;
    static const char feld[] = ",\"origin\":";
    const size_t origin_len = strlen(herkunft);
    // len-1 + Feld + Origin + '}' + NUL, exakt auf dem Heap bemessen.
    char *json = malloc(len + origin_len + sizeof(feld));
    if (!json) { cJSON_free(herkunft); return; }
    memcpy(json, rumpf, len - 1);
    memcpy(json + len - 1, feld, sizeof(feld) - 1);
    memcpy(json + len + sizeof(feld) - 2, herkunft, origin_len);
    json[len + sizeof(feld) - 2 + origin_len] = '}';
    json[len + sizeof(feld) - 1 + origin_len] = 0;
    cJSON_free(herkunft);
    char topic[96];
    snprintf(topic, sizeof(topic), "homeassistant/%s/%s_%s/config",
             komponente, s_id, objekt);
    esp_mqtt_client_publish(s_client, topic, json, 0, 1, 1 /* retain */);
    free(json);
}

// Gemeinsamer Schwanz jedes Config-JSONs: Verfuegbarkeit + Geraeteblock.
// %s = s_base, danach der Geraeteblock.
static int schwanz(char *buf, size_t n) {
    const esp_app_desc_t *app = esp_app_get_description();
    return snprintf(buf, n,
        "\"avty_t\":\"%s/status\","
        "\"dev\":{\"ids\":[\"%s\"],\"name\":\"Dieselheizung\","
        "\"mf\":\"Bastelix-Lab\",\"mdl\":\"ESP32-P4 Ersatz-Controller\","
        "\"sw\":\"%s\"}",
        s_base, s_id, app->version);
}

// Einfacher Sensor aus dem State-JSON. dev_cla/einheit/ent_cat duerfen
// NULL sein.
static void disc_sensor(const char *objekt, const char *name,
                        const char *feld, const char *dev_cla,
                        const char *einheit, const char *icon,
                        bool diagnose) {
    char sz[256]; schwanz(sz, sizeof(sz));
    char buf[640];
    int n = snprintf(buf, sizeof(buf),
        "{\"name\":\"%s\",\"uniq_id\":\"%s_%s\","
        "\"stat_t\":\"%s/state\",\"val_tpl\":\"{{ value_json.%s }}\"",
        name, s_id, objekt, s_base, feld);
    if (dev_cla) n += snprintf(buf + n, sizeof(buf) - n, ",\"dev_cla\":\"%s\"", dev_cla);
    if (einheit) n += snprintf(buf + n, sizeof(buf) - n, ",\"unit_of_meas\":\"%s\"", einheit);
    if (icon)    n += snprintf(buf + n, sizeof(buf) - n, ",\"ic\":\"%s\"", icon);
    if (diagnose)n += snprintf(buf + n, sizeof(buf) - n, ",\"ent_cat\":\"diagnostic\"");
    snprintf(buf + n, sizeof(buf) - n, ",%s}", sz);
    disc_senden("sensor", objekt, buf);
}

// Das climate-Geraet haengt an zwei Verbindungen: P4 online UND Heizungsbus.
// Unabhaengige Raum-/SHT-Sensoren behalten ihre eigene Verfuegbarkeit.
static void disc_climate_senden(const char *rumpf) {
    cJSON *o = cJSON_Parse(rumpf);
    if (!o) return;
    cJSON_DeleteItemFromObject(o, "avty_t");
    cJSON *av = cJSON_AddArrayToObject(o, "availability");
    cJSON *board = av ? cJSON_CreateObject() : NULL;
    cJSON *bus = av ? cJSON_CreateObject() : NULL;
    if (!av || !board || !bus) {
        cJSON_Delete(board);
        cJSON_Delete(bus);
        cJSON_Delete(o);
        return;
    }
    char topic[64];
    snprintf(topic, sizeof(topic), "%s/status", s_base);
    cJSON_AddStringToObject(board, "topic", topic);
    cJSON_AddItemToArray(av, board);
    snprintf(topic, sizeof(topic), "%s/state", s_base);
    cJSON_AddStringToObject(bus, "topic", topic);
    cJSON_AddStringToObject(bus, "value_template", "{{ 'online' if value_json.bus_ok else 'offline' }}");
    cJSON_AddItemToArray(av, bus);
    cJSON_AddStringToObject(o, "availability_mode", "all");
    char *json = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (json) { disc_senden("climate", "climate", json); cJSON_free(json); }
}

// Eigene Verbrauchssensoren am vorhandenen HA-Geraet. Der Mengenwert ist
// seit Heizungsstart und kann beim Pumpenfaktorwechsel neu skaliert werden:
// bewusst KEIN total_increasing, das waere ein falscher Langzeitzaehler.
static void disc_verbrauch_sensor(bool menge) {
    cJSON *o = cJSON_CreateObject();
    if (!o) return;
    char topic[64], id[64];
    const char *objekt = menge ? "diesel_seit_start" : "diesel_aktuell";
    snprintf(id, sizeof(id), "%s_%s", s_id, objekt);
    cJSON_AddStringToObject(o, "unique_id", id);
    cJSON_AddStringToObject(o, "name", menge ? "Diesel seit Heizungsstart geschätzt" : "Dieselverbrauch geschätzt");
    snprintf(topic, sizeof(topic), "%s/state", s_base);
    cJSON_AddStringToObject(o, "state_topic", topic);
    cJSON_AddStringToObject(o, "value_template", menge ? "{{ value_json.verbrauch_liter }}" : "{{ value_json.verbrauch_l_h }}");
    cJSON_AddStringToObject(o, "unit_of_measurement", menge ? "L" : "L/h");
    cJSON_AddStringToObject(o, "device_class", menge ? "volume" : "volume_flow_rate");
    if (!menge) cJSON_AddStringToObject(o, "state_class", "measurement");
    cJSON_AddNumberToObject(o, "suggested_display_precision", 3);
    cJSON_AddNumberToObject(o, "expire_after", 15);
    snprintf(topic, sizeof(topic), "%s/status", s_base);
    cJSON_AddStringToObject(o, "availability_topic", topic);
    cJSON *dev = cJSON_AddObjectToObject(o, "device");
    if (dev) {
        cJSON *ids = cJSON_AddArrayToObject(dev, "identifiers");
        if (ids) cJSON_AddItemToArray(ids, cJSON_CreateString(s_id));
        cJSON_AddStringToObject(dev, "name", "Dieselheizung");
        cJSON_AddStringToObject(dev, "manufacturer", "Bastelix-Lab");
        cJSON_AddStringToObject(dev, "model", "ESP32-P4 Ersatz-Controller");
        cJSON_AddStringToObject(dev, "sw_version", esp_app_get_description()->version);
    }
    char *json = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (json) { disc_senden("sensor", objekt, json); cJSON_free(json); }
}

static void disc_interner_sensor(bool feuchte) {
    cJSON *o = cJSON_CreateObject();
    if (!o) return;
    const char *feld = feuchte ? "intern_feuchte" : "intern_temp";
    char topic[64], id[64], vorlage[96];
    snprintf(id, sizeof(id), "%s_%s", s_id, feld);
    cJSON_AddStringToObject(o, "unique_id", id);
    cJSON_AddStringToObject(o, "name", feuchte ? "Interner SHT Luftfeuchte" : "Interner SHT Temperatur");
    snprintf(topic, sizeof(topic), "%s/state", s_base);
    cJSON_AddStringToObject(o, "state_topic", topic);
    snprintf(vorlage, sizeof(vorlage), "{{ value_json.%s }}", feld);
    cJSON_AddStringToObject(o, "value_template", vorlage);
    cJSON_AddStringToObject(o, "device_class", feuchte ? "humidity" : "temperature");
    cJSON_AddStringToObject(o, "unit_of_measurement", feuchte ? "%" : "°C");
    cJSON_AddStringToObject(o, "state_class", "measurement");
    cJSON_AddNumberToObject(o, "expire_after", 15);
    cJSON_AddStringToObject(o, "availability_mode", "all");
    cJSON *av = cJSON_AddArrayToObject(o, "availability");
    cJSON *board = av ? cJSON_CreateObject() : NULL;
    cJSON *sensor = av ? cJSON_CreateObject() : NULL;
    if (board) {
        snprintf(topic, sizeof(topic), "%s/status", s_base);
        cJSON_AddStringToObject(board, "topic", topic);
        cJSON_AddItemToArray(av, board);
    }
    if (sensor) {
        snprintf(topic, sizeof(topic), "%s/state", s_base);
        cJSON_AddStringToObject(sensor, "topic", topic);
        snprintf(vorlage, sizeof(vorlage), "{{ 'online' if value_json.%s is number else 'offline' }}", feld);
        cJSON_AddStringToObject(sensor, "value_template", vorlage);
        cJSON_AddItemToArray(av, sensor);
    }
    cJSON *dev = cJSON_AddObjectToObject(o, "device");
    if (dev) {
        cJSON *ids = cJSON_AddArrayToObject(dev, "identifiers");
        if (ids) cJSON_AddItemToArray(ids, cJSON_CreateString(s_id));
        cJSON_AddStringToObject(dev, "name", "Dieselheizung");
        cJSON_AddStringToObject(dev, "manufacturer", "Bastelix-Lab");
    }
    if (!av || !board || !sensor || !dev) { cJSON_Delete(o); return; }
    char *json = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (json) { disc_senden("sensor", feld, json); cJSON_free(json); }
}

static void discovery_publizieren(void) {
    char sz[256]; schwanz(sz, sizeof(sz));
    char buf[1024];
    const settings_t cfg = settings_get();

    // Herzstueck: climate. Die gemessene Temperatur kommt nur mit, wenn
    // eine Quelle sie liefert — sonst zeigt HA keinen erfundenen Wert.
    snprintf(buf, sizeof(buf),
        "{\"name\":\"Heizung\",\"uniq_id\":\"%s_climate\","
        "\"modes\":[\"off\",\"heat\"],"
        "\"mode_cmd_t\":\"%s/cmd/mode\","
        "\"mode_stat_t\":\"%s/state\",\"mode_stat_tpl\":\"{{ value_json.mode }}\","
        "\"temp_cmd_t\":\"%s/cmd/soll\","
        "\"temp_stat_t\":\"%s/state\",\"temp_stat_tpl\":\"{{ value_json.soll }}\","
        "\"curr_temp_t\":\"%s/state\","
        "\"curr_temp_tpl\":\"{%% if value_json.temp_ok %%}{{ value_json.ist }}{%% endif %%}\","
        "\"act_t\":\"%s/state\",\"act_tpl\":\"{{ value_json.action }}\","
        "\"min_temp\":%d,\"max_temp\":%d,\"temp_step\":1,%s}",
        s_id, s_base, s_base, s_base, s_base, s_base, s_base,
        CTRL_SOLL_MIN, CTRL_SOLL_MAX, sz);
    disc_climate_senden(buf);

    // Betriebsart als Auswahl (spiegelt die EINSTELLUNG, nicht den
    // Notbetrieb — der ist am Zustand "Fest-Hz erzwungen" ablesbar).
    snprintf(buf, sizeof(buf),
        "{\"name\":\"Betriebsart\",\"uniq_id\":\"%s_modus\","
        "\"ops\":[\"Thermostat\",\"Fest-Hz\"],"
        "\"cmd_t\":\"%s/cmd/heiz_modus\","
        "\"stat_t\":\"%s/state\",\"val_tpl\":\"{{ value_json.modus }}\","
        "\"ic\":\"mdi:sync\",%s}",
        s_id, s_base, s_base, sz);
    disc_senden("select", "modus", buf);

    // Foerderrate fuer den Fest-Hz-Betrieb. Grenzen aus den Einstellungen;
    // nach deren Aenderung schickt mqtt_neustart() die Discovery neu.
    snprintf(buf, sizeof(buf),
        "{\"name\":\"Pumpe Sollfrequenz\",\"uniq_id\":\"%s_soll_hz\","
        "\"cmd_t\":\"%s/cmd/hz\","
        "\"stat_t\":\"%s/state\",\"val_tpl\":\"{{ value_json.soll_hz }}\","
        "\"min\":%u.%u,\"max\":%u.%u,\"step\":0.1,"
        "\"unit_of_meas\":\"Hz\",\"mode\":\"box\",\"ic\":\"mdi:fuel\",%s}",
        s_id, s_base, s_base,
        cfg.pump_min_dHz / 10, cfg.pump_min_dHz % 10,
        cfg.pump_max_dHz / 10, cfg.pump_max_dHz % 10, sz);
    disc_senden("number", "soll_hz", buf);

    // Busverbindung zur Heizung als Diagnose-Sensor.
    snprintf(buf, sizeof(buf),
        "{\"name\":\"Heizungs-Bus\",\"uniq_id\":\"%s_bus\","
        "\"stat_t\":\"%s/state\","
        "\"val_tpl\":\"{{ 'ON' if value_json.bus_ok else 'OFF' }}\","
        "\"dev_cla\":\"connectivity\",\"ent_cat\":\"diagnostic\",%s}",
        s_id, s_base, sz);
    disc_senden("binary_sensor", "bus", buf);

    disc_sensor("zustand", "Zustand",       "run_text", NULL,          NULL,     "mdi:information-outline", false);
    disc_sensor("hx",      "Wärmetauscher", "hx_temp",  "temperature", "°C",     NULL,          false);
    disc_sensor("pumpe",   "Pumpe",         "pump_hz",  NULL,          "Hz",     "mdi:fuel",    false);
    disc_sensor("luefter", "Lüfter",        "fan_rpm",  NULL,          "U/min",  "mdi:fan",     false);
    disc_sensor("spannung","Spannung",      "voltage",  "voltage",     "V",      NULL,          true);
    disc_sensor("fehler",  "Fehlercode",    "error",    NULL,          NULL,     "mdi:alert-circle-outline", true);
    // Die nackte Zahl sagt niemandem etwas, wenn die Heizung im Winter um
    // vier Uhr stehenbleibt — der Klartext gehoert mit in die Meldung.
    disc_sensor("fehlertext", "Fehler",      "fehler_text", NULL,       NULL,     "mdi:alert-circle-outline", false);

    disc_verbrauch_sensor(false);
    disc_verbrauch_sensor(true);
    disc_sensor("tank_liter", "Tankinhalt geschätzt", "tank_liter", "volume", "L", "mdi:storage-tank", false);
    disc_sensor("tank_prozent", "Tankfüllstand geschätzt", "tank_prozent", NULL, "%", "mdi:storage-tank", false);
    disc_interner_sensor(false);
    disc_interner_sensor(true);

    // Der Raumfuehler als EIGENES, verknuepftes HA-Geraet (via_device):
    // der Sensor selbst kennt keinen Broker, die Heizung ist sein Gateway.
    char raum[256];
    snprintf(raum, sizeof(raum),
        "\"avty_t\":\"%s/status\","
        "\"dev\":{\"ids\":[\"%s-raum\"],\"name\":\"Raumfühler Dieselheizung\","
        "\"mf\":\"Bastelix-Lab\",\"via_device\":\"%s\"}",
        s_base, s_id, s_id);

    snprintf(buf, sizeof(buf),
        "{\"name\":\"Temperatur\",\"uniq_id\":\"%s_raum_temp\","
        "\"stat_t\":\"%s/state\","
        "\"val_tpl\":\"{%% if value_json.temp_ok %%}{{ value_json.ist }}{%% endif %%}\","
        "\"dev_cla\":\"temperature\",\"unit_of_meas\":\"°C\",%s}",
        s_id, s_base, raum);
    disc_senden("sensor", "raum_temp", buf);

    snprintf(buf, sizeof(buf),
        "{\"name\":\"Quelle\",\"uniq_id\":\"%s_raum_quelle\","
        "\"stat_t\":\"%s/state\",\"val_tpl\":\"{{ value_json.temp_quelle }}\","
        "\"ic\":\"mdi:map-marker\",\"ent_cat\":\"diagnostic\",%s}",
        s_id, s_base, raum);
    disc_senden("sensor", "raum_quelle", buf);

    // Feuchte erst ankuendigen, wenn je ein Wert gemeldet wurde — sonst
    // steht in HA dauerhaft eine leere Entitaet herum.
    if (s_feuchte_bekannt) {
        snprintf(buf, sizeof(buf),
            "{\"name\":\"Luftfeuchte\",\"uniq_id\":\"%s_raum_feuchte\","
            "\"stat_t\":\"%s/state\","
            "\"val_tpl\":\"{%% if value_json.feuchte is defined %%}"
            "{{ value_json.feuchte }}{%% endif %%}\","
            "\"dev_cla\":\"humidity\",\"unit_of_meas\":\"%%\",%s}",
            s_id, s_base, raum);
        disc_senden("sensor", "raum_feuchte", buf);
    }

    // Ebenso der Akku: nur Bluetooth-Fuehler am Akku melden ihn.
    if (s_akku_bekannt) {
        snprintf(buf, sizeof(buf),
            "{\"name\":\"Akku\",\"uniq_id\":\"%s_raum_akku\","
            "\"stat_t\":\"%s/state\","
            "\"val_tpl\":\"{%% if value_json.raum_akku_v is defined %%}"
            "{{ value_json.raum_akku_v }}{%% endif %%}\","
            "\"dev_cla\":\"voltage\",\"unit_of_meas\":\"V\",\"ent_cat\":\"diagnostic\",%s}",
            s_id, s_base, raum);
        disc_senden("sensor", "raum_akku", buf);
        snprintf(buf, sizeof(buf),
            "{\"name\":\"Akku schwach\",\"uniq_id\":\"%s_raum_akku_schwach\","
            "\"stat_t\":\"%s/state\","
            "\"val_tpl\":\"{%% if value_json.raum_akku_schwach is defined %%}"
            "{{ 'ON' if value_json.raum_akku_schwach else 'OFF' }}{%% else %%}None{%% endif %%}\","
            "\"dev_cla\":\"battery\",\"ent_cat\":\"diagnostic\",%s}",
            s_id, s_base, raum);
        disc_senden("binary_sensor", "raum_akku_schwach", buf);
    }
}

// --- State -------------------------------------------------------------------

static void state_publizieren(void) {
    const heater_state_t s = heater_state_snapshot();
    const settings_t cfg = settings_get();
    const bool bus_ok = controller_bus_state() == CTRL_BUS_OK;

    // Anzeige-Fehlercode wie am Original-Display. Gerechnet wird das im
    // Protokollkern, damit Display, Webseite und HA dieselbe Zahl zeigen.
    const unsigned fehler = bluewire_fehler_code(s.error);

    const char *action = "off";
    if (s.run_state >= 1 && s.run_state <= 5)      action = "heating";
    else if (s.run_state >= 6 && s.run_state <= 8) action = "cooling";

    cJSON *o = cJSON_CreateObject();
    if (!o) return;
    if (bus_ok) {
        cJSON_AddStringToObject(o, "mode", s.on ? "heat" : "off");
        cJSON_AddStringToObject(o, "action", action);
    } else {
        cJSON_AddNullToObject(o, "mode");
        cJSON_AddNullToObject(o, "action");
    }
    cJSON_AddStringToObject(o, "modus", settings_heiz_modus_name(cfg.heiz_modus));
    cJSON_AddStringToObject(o, "temp_quelle", s.temp_quelle);
    uint8_t feuchte;
    if (raumtemp_feuchte(&feuchte)) cJSON_AddNumberToObject(o, "feuchte", feuchte);
    char regel[RAUMTEMP_ID_MAX];
    uint16_t akku_mV;
    raumtemp_regelfuehler(regel, sizeof(regel));
    if (ble_empfang_akku(regel, &akku_mV)) {
        cJSON_AddNumberToObject(o, "raum_akku_v", akku_mV / 1000.0);
        cJSON_AddBoolToObject(o, "raum_akku_schwach", akku_mV < FF_AKKU_WARN_MV);
        if (!s_akku_bekannt) {
            s_akku_bekannt = true;
            s_disc_neu = true;      // Akku-Entitaeten nachreichen
        }
    }
    cJSON_AddNumberToObject(o, "ist", s.ist_temp);
    cJSON_AddBoolToObject(o, "temp_ok", s.temp_gueltig);
    cJSON_AddNumberToObject(o, "soll", s.soll_temp);
    cJSON_AddNumberToObject(o, "soll_hz", s.soll_dHz / 10.0);
    if (bus_ok) cJSON_AddNumberToObject(o, "pump_hz", s.pump_dHz / 10.0);
    else cJSON_AddNullToObject(o, "pump_hz");
    cJSON_AddBoolToObject(o, "fest_hz", s.fest_hz);
    cJSON_AddBoolToObject(o, "sanft", s.sanft_aktiv);
    cJSON_AddNumberToObject(o, "regel_hz", s.soll_dHz / 10.0);
    cJSON_AddBoolToObject(o, "notbetrieb", cfg.heiz_modus == HEIZ_MODUS_THERMOSTAT && !s.temp_gueltig);
    if (bus_ok) {
        cJSON_AddNumberToObject(o, "hx_temp", s.hx_temp_C);
        cJSON_AddNumberToObject(o, "fan_rpm", s.fan_rpm);
        cJSON_AddNumberToObject(o, "voltage", s.voltage_dV / 10.0);
        cJSON_AddNumberToObject(o, "error", fehler);
        cJSON_AddStringToObject(o, "fehler_text", bluewire_fehler_text(s.error));
    } else {
        cJSON_AddNullToObject(o, "hx_temp");
        cJSON_AddNullToObject(o, "fan_rpm");
        cJSON_AddNullToObject(o, "voltage");
        cJSON_AddNullToObject(o, "error");
        cJSON_AddNullToObject(o, "fehler_text");
    }
    cJSON_AddStringToObject(o, "run_text", bus_ok ? bluewire_runstate_name(s.run_state) : "Status unbekannt");
    const verbrauch_t diesel = heater_state_verbrauch();
    const double rate = verbrauch_rate_l_h(&diesel, esp_timer_get_time(), cfg.pumpe_ml1000_dml);
    if (bus_ok && isfinite(rate)) cJSON_AddNumberToObject(o, "verbrauch_l_h", rate);
    else cJSON_AddNullToObject(o, "verbrauch_l_h");
    cJSON_AddNumberToObject(o, "verbrauch_liter", verbrauch_liter(&diesel, cfg.pumpe_ml1000_dml));
    cJSON_AddNumberToObject(o, "pumpenmenge_ml_1000", cfg.pumpe_ml1000_dml / 10.0);
    const tankstand_t tank = tankstand_get();
    cJSON_AddNumberToObject(o, "tank_kapazitaet_l", tank.kapazitaet_ml / 1000.0);
    cJSON_AddBoolToObject(o, "verbrauch_teilweise", tank.zyklus_teilweise);
    const raumtemp_lokalwerte_t intern = raumtemp_lokalwerte();
    if (intern.temperatur_ok) cJSON_AddNumberToObject(o, "intern_temp", intern.temperatur_dC / 10.0);
    else cJSON_AddNullToObject(o, "intern_temp");
    if (intern.feuchte_ok) cJSON_AddNumberToObject(o, "intern_feuchte", intern.feuchte);
    else cJSON_AddNullToObject(o, "intern_feuchte");
    if (tank.bekannt) {
        cJSON_AddNumberToObject(o, "tank_liter", tank.liter);
        if (tank.kapazitaet_ml >= 1000)
            cJSON_AddNumberToObject(o, "tank_prozent", tank.liter * 100000.0 / tank.kapazitaet_ml);
        else cJSON_AddNullToObject(o, "tank_prozent");
    } else {
        cJSON_AddNullToObject(o, "tank_liter");
        cJSON_AddNullToObject(o, "tank_prozent");
    }
    cJSON_AddBoolToObject(o, "tank_start_ok", tank.start_ok);
    cJSON_AddBoolToObject(o, "start_ok", controller_start_moeglich());
    cJSON_AddBoolToObject(o, "bus_ok", bus_ok);
    cJSON_AddNumberToObject(o, "rssi", s.wifi_rssi);
    char *buf = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (!buf) return;
    char topic[48];
    snprintf(topic, sizeof(topic), "%s/state", s_base);
    esp_mqtt_client_publish(s_client, topic, buf, 0, 0, 0);
    cJSON_free(buf);
}

// Discovery-Neuaufbau wird nur angestossen und laeuft dann HIER im
// MQTT-Task: die Config-Puffer (>1 KiB) wuerden den Stack des Webserver-
// oder LVGL-Tasks sprengen (auf der Hardware passiert: Absturz beim
// Pumpengrenzen-Setzen mit verbundenem Broker).

static void publish_task(void *arg) {
    for (;;) {
        if (xSemaphoreTake(s_lock, portMAX_DELAY) == pdTRUE) {
            if (s_client && s_connected) {
                if (s_disc_neu) { s_disc_neu = false; discovery_publizieren(); }
                state_publizieren();
            }
            xSemaphoreGive(s_lock);
        }
        vTaskDelay(pdMS_TO_TICKS(STATE_INTERVALL_MS));
    }
}

// --- Kommandos ---------------------------------------------------------------

// Externe Raumtemperatur: nackte Zahl oder JSON mit "temperature".
static void raumtemp_aus_payload(const char *pl) {
    char *ende = NULL;
    float grad = strtof(pl, &ende);
    if (ende == pl) {
        cJSON *o = cJSON_Parse(pl);
        const cJSON *t = cJSON_GetObjectItemCaseSensitive(o, "temperature");
        if (cJSON_IsNumber(t)) { grad = (float)t->valuedouble; ende = (char *)pl + 1; }
        cJSON_Delete(o);
    }
    if (ende != pl && !raumtemp_extern_melden(grad, "MQTT", "mqtt"))
        ESP_LOGW(TAG, "Raumtemperatur %.1f verworfen", grad);
}

static void kommando(const char *topic, int tlen, const char *pl) {
    // Raumtemperatur-Abo? Das Topic ist frei waehlbar und faengt nicht
    // zwingend mit unserer Basis an — zuerst pruefen.
    if (s_rt_topic[0] && (int)strlen(s_rt_topic) == tlen &&
        strncmp(topic, s_rt_topic, tlen) == 0) {
        raumtemp_aus_payload(pl);
        return;
    }

    const char *rest = NULL;
    const size_t basislen = strlen(s_base);
    if ((size_t)tlen > basislen + 5 && strncmp(topic, s_base, basislen) == 0 &&
        strncmp(topic + basislen, "/cmd/", 5) == 0)
        rest = topic + basislen + 5;
    if (!rest) return;
    const int restlen = tlen - (int)(rest - topic);

    if (restlen == 4 && strncmp(rest, "mode", 4) == 0) {
        if (strcasecmp(pl, "heat") == 0)      controller_post_cmd(CTRL_CMD_START);
        else if (strcasecmp(pl, "off") == 0)  controller_post_cmd(CTRL_CMD_STOP);
    } else if (restlen == 4 && strncmp(rest, "soll", 4) == 0) {
        controller_post_soll((uint8_t)atoi(pl));
    } else if (restlen == 2 && strncmp(rest, "hz", 2) == 0) {
        controller_post_hz((uint8_t)(strtof(pl, NULL) * 10.0f + 0.5f));
    } else if (restlen == 10 && strncmp(rest, "heiz_modus", 10) == 0) {
        settings_set_heiz_modus(strcasecmp(pl, "Fest-Hz") == 0
                                ? HEIZ_MODUS_FEST_HZ : HEIZ_MODUS_THERMOSTAT);
    }
}

// --- Client ------------------------------------------------------------------

static void on_mqtt(void *arg, esp_event_base_t base, int32_t id, void *data) {
    esp_mqtt_event_handle_t ev = data;
    switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_CONNECTED: {
        s_connected = true;
        ESP_LOGI(TAG, "Verbunden — Discovery + Abos");
        char topic[128];
        snprintf(topic, sizeof(topic), "%s/status", s_base);
        esp_mqtt_client_publish(ev->client, topic, "online", 0, 1, 1);
        discovery_publizieren();
        snprintf(topic, sizeof(topic), "%s/cmd/#", s_base);
        esp_mqtt_client_subscribe(ev->client, topic, 1);
        if (s_rt_topic[0])
            esp_mqtt_client_subscribe(ev->client, s_rt_topic, 0);
        esp_mqtt_client_subscribe(ev->client, s_tank_topic, 0);
        state_publizieren();
        break;
    }
    case MQTT_EVENT_DISCONNECTED:
        s_connected = false;
        break;
    case MQTT_EVENT_DATA: {
        if (s_tank_topic[0] && ev->topic_len == (int)strlen(s_tank_topic) &&
            !strncmp(ev->topic, s_tank_topic, ev->topic_len)) {
            // Alte Broker-Snapshots duerfen nach Boot keinen frischen Tank vortaeuschen.
            if (ev->retain) { heater_state_set_tank(0, false); break; }
            // Keine alten retained-Werte oder Teilnachrichten als frisch ausgeben.
            if (ev->retain || ev->current_data_offset || ev->total_data_len != ev->data_len || ev->data_len >= 48) {
                heater_state_set_tank(0, false);
                break;
            }
            char zahl[48];
            memcpy(zahl, ev->data, ev->data_len); zahl[ev->data_len] = 0;
            double kg = 0;
            bool ok = tank_kg_lesen(zahl, &kg);
            heater_state_set_tank(ok ? kg : 0, ok);
            break;
        }
        // Payload in einen Puffer mit Abschluss holen; Kommandos sind kurz.
        char pl[96];
        int n = ev->data_len < (int)sizeof(pl) - 1 ? ev->data_len : (int)sizeof(pl) - 1;
        memcpy(pl, ev->data, n);
        pl[n] = '\0';
        kommando(ev->topic, ev->topic_len, pl);
        break;
    }
    default:
        break;
    }
}

void mqtt_start(void) {
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    if (s_client) return;

    mqtt_zugang_t z;
    if (!settings_get_mqtt(&z)) {
        ESP_LOGI(TAG, "Keine Broker-URI hinterlegt — MQTT aus");
        return;
    }
    kennung_bauen();
    snprintf(s_tank_topic, sizeof(s_tank_topic), "%s/tank/gewicht_kg", s_base);
    strlcpy(s_rt_topic, z.rt_topic, sizeof(s_rt_topic));

    static char lwt_topic[48];
    snprintf(lwt_topic, sizeof(lwt_topic), "%s/status", s_base);

    const esp_mqtt_client_config_t cfg = {
        .broker.address.uri = z.uri,
        .credentials.username = z.user[0] ? z.user : NULL,
        .credentials.authentication.password = z.pass[0] ? z.pass : NULL,
        .credentials.client_id = s_id,
        .session.keepalive = 30,
        .session.last_will = {
            .topic = lwt_topic, .msg = "offline", .qos = 1, .retain = 1,
        },
    };

    xSemaphoreTake(s_lock, portMAX_DELAY);
    s_client = esp_mqtt_client_init(&cfg);
    if (s_client) {
        esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID, on_mqtt, NULL);
        esp_mqtt_client_start(s_client);
        ESP_LOGI(TAG, "Client gestartet: %s als %s", z.uri, s_id);
    }
    xSemaphoreGive(s_lock);

    if (!s_task && s_client)
        xTaskCreate(publish_task, "mqtt_pub", 6144, NULL, 5, &s_task);
}

void mqtt_neustart(void) {
    if (!s_lock) s_lock = xSemaphoreCreateMutex();
    xSemaphoreTake(s_lock, portMAX_DELAY);
    if (s_client) {
        // Sauber abmelden: LWT feuert bei absichtlichem Trennen nicht.
        if (s_connected) {
            char topic[48];
            snprintf(topic, sizeof(topic), "%s/status", s_base);
            esp_mqtt_client_publish(s_client, topic, "offline", 0, 1, 1);
        }
        esp_mqtt_client_stop(s_client);
        esp_mqtt_client_destroy(s_client);
        s_client = NULL;
        s_connected = false;
    }
    xSemaphoreGive(s_lock);
    mqtt_start();
}

bool mqtt_verbunden(void) {
    return s_connected;
}

void mqtt_discovery_neu(void) {
    s_disc_neu = true;      // der MQTT-Task erledigt es beim naechsten Takt
}

void mqtt_raumsensor_gesehen(void) {
    if (!s_feuchte_bekannt) {
        s_feuchte_bekannt = true;
        s_disc_neu = true;  // Feuchte-Entitaet nachreichen
    }
}

const char *mqtt_tank_topic(void) { return s_tank_topic; }
