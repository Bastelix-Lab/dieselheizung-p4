#include "settings.h"
#include "verbrauch.h"

#include <string.h>
#include <stdatomic.h>
#include "app_config.h"
#include "controller.h"   // CTRL_SOLL_MIN/MAX — Grenzen des Sollwerts
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "settings";
static const char *NVS_NAMESPACE = "heizung";

static settings_t s_cfg;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static atomic_flag s_language_busy = ATOMIC_FLAG_INIT;
// Gemeinsame Schreibsperre fuer Automatik und Betriebsart, ohne Flash-Zugriff
// unter dem kurzen RAM-Spinlock. Gleichzeitige UI/HTTP-Schreiber warten nicht.
static atomic_flag s_automatik_busy = ATOMIC_FLAG_INIT;
bool settings_automatik_rahmen_begin(void) {
    return !atomic_flag_test_and_set(&s_automatik_busy);
}
void settings_automatik_rahmen_ende(void) {
    atomic_flag_clear(&s_automatik_busy);
}
typedef struct {
    uint8_t version, aktiv, ein_c, aus_c;
} automatik_config_record_t;

static bool automatik_grenzen_gueltig(uint8_t ein_c, uint8_t aus_c) {
    return ein_c >= CTRL_SOLL_MIN && aus_c <= CTRL_SOLL_MAX && ein_c < aus_c;
}
typedef struct {
    uint8_t version, flags;
    uint16_t tara_g;
    uint32_t kapazitaet_ml;
    uint8_t quelle;
    char id[TANK_WAAGE_ID_LEN];
    uint8_t reserviert[2];
} tank_config_record_t;

static esp_err_t nvs_schreiben(const char *key, uint8_t wert) {
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_u8(h, key, wert);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

static esp_err_t nvs_schreiben16(const char *key, uint16_t wert) {
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_u16(h, key, wert);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

void settings_init(void) {
    settings_t cfg = {
        .net_mode     = NET_MODE_CLIENT,
        .heiz_modus   = HEIZ_MODUS_THERMOSTAT,
        .regel_sanft = true,
        .automatik_aktiv = false,
        .automatik_ein_c = 12,
        .automatik_aus_c = 15,
        .tank_dichte_g_l = 835,
        // Kein Leergewicht vorgeben: Ein fremder Tank wiegt anders, und ein zu
        // kleiner Wert zeigt zu viel Diesel an. Mit Waage bleibt Start gesperrt,
        // bis das eigene Leergewicht eingetragen ist.
        .tank_tara_g = 0,
        .tank_tara_gueltig = false,
        .tank_kapazitaet_ml = TANK_KAPAZITAET_STANDARD_ML,
        .pumpe_ml1000_dml = 220, // unkalibrierte 22-ml-Annahme, in UI bezeichnet
        .pump_min_dHz = APP_PUMP_MIN_DHZ,
        .pump_max_dHz = APP_PUMP_MAX_DHZ,
        .notbetrieb_dHz = APP_PUMP_MIN_DHZ,
        .fan_min_rpm  = APP_FAN_MIN_RPM,
        .fan_max_rpm  = APP_FAN_MAX_RPM,
        .voltage_dV   = APP_VOLTAGE_DV,
        .fan_sensor   = APP_FAN_SENSOR,
        .glow_power   = APP_GLOW_POWER,
    };

    bool notbetrieb_geladen = false;
    uint8_t bisherige_hz = 0;
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) == ESP_OK) {
        uint8_t v; uint16_t v16;
        if (nvs_get_u8(h, "language", &v) == ESP_OK && v <= LANG_EN) cfg.language = (language_t)v;
        nvs_get_u8(h, "soll_hz", &bisherige_hz);
        if (nvs_get_u16(h, "tank_dichte", &v16) == ESP_OK && v16 >= 800 && v16 <= 900) cfg.tank_dichte_g_l = v16;
        // Ein Blob vermeidet halb gespeicherte Quelle/Tara-Kombinationen.
        tank_config_record_t tank = {0};
        size_t tank_len = sizeof(tank);
        if (nvs_get_blob(h, "tank_cfg", &tank, &tank_len) == ESP_OK &&
            tank.flags <= 3 && tank.tara_g <= 30000 &&
            ((tank.version == 1 && tank_len == 4) ||
             (tank.version == 2 && tank_len == 8 && tank_kapazitaet_gueltig(tank.kapazitaet_ml)) ||
             (tank.version == 3 && tank_len == sizeof(tank) && tank_kapazitaet_gueltig(tank.kapazitaet_ml) &&
              tank.quelle <= TANK_QUELLE_DIREKT && !!(tank.flags & 1) == (tank.quelle != TANK_QUELLE_MANUELL) &&
              tank.id[12] == 0 && (tank.quelle != TANK_QUELLE_DIREKT || tank_waage_id_lesen(tank.id, NULL))))) {
            cfg.tank_waage = (tank.flags & 1) != 0;
            cfg.tank_tara_gueltig = (tank.flags & 2) != 0;
            cfg.tank_tara_g = tank.tara_g;
            // Altes Vier-Byte-Blob hatte keine Kapazitaet: Quelle/Tara erhalten,
            // die damals fest verwendeten 20 l als expliziten Standard migrieren.
            if (tank.version >= 2) cfg.tank_kapazitaet_ml = tank.kapazitaet_ml;
            cfg.tank_quelle = tank.version == 3 ? (tank_quelle_t)tank.quelle :
                (cfg.tank_waage ? TANK_QUELLE_MQTT : TANK_QUELLE_MANUELL);
            if (tank.version == 3 && tank_waage_id_lesen(tank.id, NULL))
                tank_waage_id_lesen(tank.id, cfg.tank_waage_id);
        }
        if (nvs_get_u8(h, "regel_sanft", &v) == ESP_OK && v <= 1) cfg.regel_sanft = v;
        if (nvs_get_u16(h, "pumpe_ml1000", &v16) == ESP_OK && v16 >= 50 && v16 <= 1000) cfg.pumpe_ml1000_dml = v16;
        if (nvs_get_u8(h, "net_mode", &v) == ESP_OK) {
            // Migration: bis 27.07.2026 war 2 = Bluetooth (verhielt sich wie
            // Aus) und 3 = Aus. 2 faellt nun von selbst auf Aus, 3 wird umgebogen.
            if (v == 3) v = NET_MODE_OFF;
            if (v < NET_MODE_ANZAHL) cfg.net_mode = (net_mode_t)v;
        }
        if (nvs_get_u8(h, "heiz_modus", &v) == ESP_OK && v <= HEIZ_MODUS_FEST_HZ)
            cfg.heiz_modus = (heiz_modus_t)v;
        automatik_config_record_t automatik = {0};
        size_t automatik_len = sizeof(automatik);
        if (nvs_get_blob(h, "automatik", &automatik, &automatik_len) == ESP_OK &&
            automatik_len == sizeof(automatik) && automatik.version == 1 &&
            automatik.aktiv <= 1 && automatik_grenzen_gueltig(automatik.ein_c, automatik.aus_c)) {
            cfg.automatik_aktiv = automatik.aktiv && cfg.heiz_modus == HEIZ_MODUS_THERMOSTAT;
            cfg.automatik_generation = cfg.automatik_aktiv ? 1 : 0;
            cfg.automatik_ein_c = automatik.ein_c;
            cfg.automatik_aus_c = automatik.aus_c;
        }
        if (nvs_get_u8(h, "pump_min", &v) == ESP_OK)
            cfg.pump_min_dHz = v;
        if (nvs_get_u8(h, "pump_max", &v) == ESP_OK)
            cfg.pump_max_dHz = v;
        if (nvs_get_u8(h, "notbetrieb_hz", &v) == ESP_OK) { cfg.notbetrieb_dHz = v; notbetrieb_geladen = true; }
        if (nvs_get_u16(h, "fan_min", &v16) == ESP_OK)
            cfg.fan_min_rpm = v16;
        if (nvs_get_u16(h, "fan_max", &v16) == ESP_OK)
            cfg.fan_max_rpm = v16;
        if (nvs_get_u8(h, "voltage", &v) == ESP_OK)
            cfg.voltage_dV = v;
        if (nvs_get_u8(h, "fan_sensor", &v) == ESP_OK)
            cfg.fan_sensor = v;
        if (nvs_get_u8(h, "glow_power", &v) == ESP_OK)
            cfg.glow_power = v;
        nvs_close(h);
    } else {
        ESP_LOGI(TAG, "Keine gespeicherten Einstellungen — nutze Vorgaben");
    }

    // Unsinnige Kombinationen abfangen, egal woher sie kommen. Das ist die
    // letzte Instanz vor dem Bus: ein unplausibler Wert wandert bei
    // Startbyte 0x76 ins EEPROM der Heizung und bleibt dort.
    if (cfg.pump_min_dHz >= PUMP_DHZ_MAX_ERLAUBT) cfg.pump_min_dHz = APP_PUMP_MIN_DHZ;
    if (cfg.pump_min_dHz < PUMP_DHZ_MIN_ERLAUBT) cfg.pump_min_dHz = PUMP_DHZ_MIN_ERLAUBT;
    if (cfg.pump_max_dHz > PUMP_DHZ_MAX_ERLAUBT) cfg.pump_max_dHz = PUMP_DHZ_MAX_ERLAUBT;
    if (cfg.pump_max_dHz <= cfg.pump_min_dHz)     cfg.pump_max_dHz = cfg.pump_min_dHz + 1;

    if (!notbetrieb_geladen) cfg.notbetrieb_dHz = bisherige_hz ? bisherige_hz : cfg.pump_min_dHz;
    if (cfg.notbetrieb_dHz < cfg.pump_min_dHz) cfg.notbetrieb_dHz = cfg.pump_min_dHz;
    if (cfg.notbetrieb_dHz > cfg.pump_max_dHz) cfg.notbetrieb_dHz = cfg.pump_max_dHz;

    if (cfg.fan_min_rpm >= FAN_RPM_MAX_ERLAUBT) cfg.fan_min_rpm = APP_FAN_MIN_RPM;
    if (cfg.fan_min_rpm < FAN_RPM_MIN_ERLAUBT)   cfg.fan_min_rpm = FAN_RPM_MIN_ERLAUBT;
    if (cfg.fan_max_rpm > FAN_RPM_MAX_ERLAUBT)   cfg.fan_max_rpm = FAN_RPM_MAX_ERLAUBT;
    if (cfg.fan_max_rpm <= cfg.fan_min_rpm)      cfg.fan_max_rpm = cfg.fan_min_rpm + 100;

    // Nur die beiden dokumentierten Spannungen sind zulaessig — ein anderer
    // Wert loest an der Heizung Spannungsfehler aus (E-01/E-02).
    if (cfg.voltage_dV != 120 && cfg.voltage_dV != 240) cfg.voltage_dV = 120;
    if (cfg.fan_sensor != 1 && cfg.fan_sensor != 2)     cfg.fan_sensor = 1;
    if (cfg.glow_power < 1 || cfg.glow_power > 6)       cfg.glow_power = 5;

    portENTER_CRITICAL(&s_mux);
    s_cfg = cfg;
    portEXIT_CRITICAL(&s_mux);

    // Einmalige Migration: Die bisher vorgewaehlte feste Leistung bleibt
    // beim Upgrade erhalten, danach ist der Ersatzwert davon unabhaengig.
    if (!notbetrieb_geladen && nvs_schreiben("notbetrieb_hz", cfg.notbetrieb_dHz) != ESP_OK)
        ESP_LOGW(TAG, "Ersatzfrequenz konnte noch nicht separat gespeichert werden");

    // BEWUSST KEINE Uebernahme von WLAN-Daten aus app_config.h mehr: die
    // Strings landen sonst in .rodata und damit im fertigen Binary. Wer eine
    // .bin zum Flashen weitergibt, verteilt sein WLAN-Passwort mit
    // ("strings dieselheizung-fw.bin" macht es sichtbar). Eingerichtet wird
    // ueber den Hotspot; die Zugangsdaten liegen ausschliesslich im NVS.

    ESP_LOGI(TAG, "Betriebsart: %s, Pumpe %u.%u–%u.%u Hz",
             settings_net_mode_name(cfg.net_mode),
             cfg.pump_min_dHz / 10, cfg.pump_min_dHz % 10,
             cfg.pump_max_dHz / 10, cfg.pump_max_dHz % 10);
    ESP_LOGI(TAG, "Sprache: %s", cfg.language == LANG_EN ? "en" : "de");
}

settings_t settings_get(void) {
    portENTER_CRITICAL(&s_mux);
    settings_t c = s_cfg;
    portEXIT_CRITICAL(&s_mux);
    return c;
}

esp_err_t settings_set_language(language_t language) {
    if (language != LANG_DE && language != LANG_EN) return ESP_ERR_INVALID_ARG;
    // Display und HTTP koennen gleichzeitig schreiben. Kein Warten unter
    // einem Spinlock; ein beschaeftigter Schreiber wird sauber abgelehnt.
    if (atomic_flag_test_and_set(&s_language_busy)) return ESP_FAIL;
    esp_err_t err = ESP_OK;
    if (settings_get().language != language) {
        err = nvs_schreiben("language", (uint8_t)language);
        if (err == ESP_OK) {
            portENTER_CRITICAL(&s_mux);
            s_cfg.language = language;
            s_cfg.language_revision++;
            portEXIT_CRITICAL(&s_mux);
        }
    }
    atomic_flag_clear(&s_language_busy);
    return err;
}

esp_err_t settings_set_net_mode(net_mode_t modus) {
    if (modus >= NET_MODE_ANZAHL) return ESP_ERR_INVALID_ARG;

    portENTER_CRITICAL(&s_mux);
    s_cfg.net_mode = modus;
    portEXIT_CRITICAL(&s_mux);

    ESP_LOGI(TAG, "Betriebsart -> %s (wirkt nach Neustart)",
             settings_net_mode_name(modus));
    return nvs_schreiben("net_mode", (uint8_t)modus);
}

esp_err_t settings_set_pump(uint8_t min_dHz, uint8_t max_dHz) {
    if (min_dHz < PUMP_DHZ_MIN_ERLAUBT || max_dHz > PUMP_DHZ_MAX_ERLAUBT ||
        max_dHz <= min_dHz)
        return ESP_ERR_INVALID_ARG;

    portENTER_CRITICAL(&s_mux);
    s_cfg.pump_min_dHz = min_dHz;
    s_cfg.pump_max_dHz = max_dHz;
    if (s_cfg.notbetrieb_dHz < min_dHz) s_cfg.notbetrieb_dHz = min_dHz;
    if (s_cfg.notbetrieb_dHz > max_dHz) s_cfg.notbetrieb_dHz = max_dHz;
    const uint8_t not_hz = s_cfg.notbetrieb_dHz;
    portEXIT_CRITICAL(&s_mux);

    ESP_LOGI(TAG, "Pumpe -> %u.%u–%u.%u Hz",
             min_dHz / 10, min_dHz % 10, max_dHz / 10, max_dHz % 10);

    esp_err_t err = nvs_schreiben("pump_min", min_dHz);
    if (err == ESP_OK) err = nvs_schreiben("pump_max", max_dHz);
    if (err == ESP_OK) err = nvs_schreiben("notbetrieb_hz", not_hz);
    return err;
}

esp_err_t settings_set_heiz_modus(heiz_modus_t modus) {
    if (modus != HEIZ_MODUS_THERMOSTAT && modus != HEIZ_MODUS_FEST_HZ)
        return ESP_ERR_INVALID_ARG;

    if (!settings_automatik_rahmen_begin()) return ESP_ERR_INVALID_STATE;
    const settings_t vorher = settings_get();
    esp_err_t err = ESP_OK;
    if (modus == HEIZ_MODUS_FEST_HZ && vorher.automatik_aktiv) err = ESP_ERR_INVALID_STATE;
    else if (vorher.heiz_modus != modus) {
        err = nvs_schreiben("heiz_modus", (uint8_t)modus);
        if (err == ESP_OK) {
            portENTER_CRITICAL(&s_mux);
            s_cfg.heiz_modus = modus;
            portEXIT_CRITICAL(&s_mux);
            ESP_LOGI(TAG, "Betriebsart der Heizung -> %s", settings_heiz_modus_name(modus));
        }
    }
    settings_automatik_rahmen_ende();
    return err;
}

// Aufrufer haelt s_automatik_busy; keine rekursive Sperre waehrend NVS.
static esp_err_t automatik_setzen_gesperrt(bool aktiv, uint8_t ein_c, uint8_t aus_c,
                                         settings_t vorher) {
    esp_err_t err = ESP_OK;
    if (aktiv && vorher.heiz_modus != HEIZ_MODUS_THERMOSTAT) err = ESP_ERR_INVALID_STATE;
    else if (vorher.automatik_aktiv != aktiv || vorher.automatik_ein_c != ein_c ||
             vorher.automatik_aus_c != aus_c) {
        const automatik_config_record_t automatik = {1, aktiv ? 1 : 0, ein_c, aus_c};
        nvs_handle_t h;
        err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
        if (err == ESP_OK) {
            err = nvs_set_blob(h, "automatik", &automatik, sizeof(automatik));
            if (err == ESP_OK) err = nvs_commit(h);
            nvs_close(h);
        }
        if (err == ESP_OK) {
            portENTER_CRITICAL(&s_mux);
            s_cfg.automatik_aktiv = aktiv;
            s_cfg.automatik_ein_c = ein_c;
            s_cfg.automatik_aus_c = aus_c;
            if (aktiv && !vorher.automatik_aktiv) s_cfg.automatik_generation++;
            portEXIT_CRITICAL(&s_mux);
            ESP_LOGI(TAG, "Automatik -> %s, ein <= %u C, aus >= %u C", aktiv ? "ein" : "aus", ein_c, aus_c);
        }
    }
    return err;
}

esp_err_t settings_set_automatik(bool aktiv, uint8_t ein_c, uint8_t aus_c) {
    if (!automatik_grenzen_gueltig(ein_c, aus_c)) return ESP_ERR_INVALID_ARG;
    if (!settings_automatik_rahmen_begin()) return ESP_ERR_INVALID_STATE;
    const esp_err_t err = automatik_setzen_gesperrt(aktiv, ein_c, aus_c, settings_get());
    settings_automatik_rahmen_ende();
    return err;
}

esp_err_t settings_automatik_stop_sichern(uint32_t generation) {
    if (!settings_automatik_rahmen_begin()) return ESP_ERR_INVALID_STATE;
    const settings_t jetzt = settings_get();
    // Ein alter Stop darf eine bewusste neue Aktivierung nicht zuruecknehmen.
    // Die Grenzen werden innerhalb derselben Sperre frisch uebernommen.
    const esp_err_t err = jetzt.automatik_generation != generation ? ESP_ERR_INVALID_STATE :
        automatik_setzen_gesperrt(false, jetzt.automatik_ein_c, jetzt.automatik_aus_c, jetzt);
    settings_automatik_rahmen_ende();
    return err;
}

const char *settings_heiz_modus_name(heiz_modus_t modus) {
    return (modus == HEIZ_MODUS_FEST_HZ) ? "Fest-Hz" : "Thermostat";
}

esp_err_t settings_set_fan(uint16_t min_rpm, uint16_t max_rpm) {
    if (min_rpm < FAN_RPM_MIN_ERLAUBT || max_rpm > FAN_RPM_MAX_ERLAUBT ||
        max_rpm <= min_rpm)
        return ESP_ERR_INVALID_ARG;

    portENTER_CRITICAL(&s_mux);
    s_cfg.fan_min_rpm = min_rpm;
    s_cfg.fan_max_rpm = max_rpm;
    portEXIT_CRITICAL(&s_mux);

    ESP_LOGI(TAG, "Luefter -> %u–%u rpm", min_rpm, max_rpm);

    esp_err_t err = nvs_schreiben16("fan_min", min_rpm);
    if (err == ESP_OK) err = nvs_schreiben16("fan_max", max_rpm);
    return err;
}

esp_err_t settings_set_heizung(uint8_t voltage_dV, uint8_t fan_sensor,
                               uint8_t glow_power) {
    if (voltage_dV != 120 && voltage_dV != 240)  return ESP_ERR_INVALID_ARG;
    if (fan_sensor != 1 && fan_sensor != 2)      return ESP_ERR_INVALID_ARG;
    if (glow_power < 1 || glow_power > 6)        return ESP_ERR_INVALID_ARG;

    portENTER_CRITICAL(&s_mux);
    s_cfg.voltage_dV = voltage_dV;
    s_cfg.fan_sensor = fan_sensor;
    s_cfg.glow_power = glow_power;
    portEXIT_CRITICAL(&s_mux);

    ESP_LOGI(TAG, "Heizung -> %u,%u V, SN-%u, PF-%u",
             voltage_dV / 10, voltage_dV % 10, fan_sensor, glow_power);

    esp_err_t err = nvs_schreiben("voltage", voltage_dV);
    if (err == ESP_OK) err = nvs_schreiben("fan_sensor", fan_sensor);
    if (err == ESP_OK) err = nvs_schreiben("glow_power", glow_power);
    return err;
}

bool settings_get_wifi(char *ssid, size_t ssid_len, char *pass, size_t pass_len) {
    if (!ssid || ssid_len == 0) return false;
    ssid[0] = '\0';
    if (pass && pass_len) pass[0] = '\0';

    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) return false;

    size_t len = ssid_len;
    bool da = (nvs_get_str(h, "wifi_ssid", ssid, &len) == ESP_OK) && ssid[0];
    if (da && pass && pass_len) {
        len = pass_len;
        if (nvs_get_str(h, "wifi_pass", pass, &len) != ESP_OK)
            pass[0] = '\0';          // offenes Netz ist zulaessig
    }
    nvs_close(h);
    if (!da) ssid[0] = '\0';
    return da;
}

esp_err_t settings_set_wifi(const char *ssid, const char *pass) {
    if (!ssid) return ESP_ERR_INVALID_ARG;
    if (strlen(ssid) >= WIFI_SSID_MAX) return ESP_ERR_INVALID_ARG;
    if (pass && strlen(pass) >= WIFI_PASS_MAX) return ESP_ERR_INVALID_ARG;

    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;

    err = nvs_set_str(h, "wifi_ssid", ssid);
    if (err == ESP_OK) err = nvs_set_str(h, "wifi_pass", pass ? pass : "");
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);

    if (err == ESP_OK)
        ESP_LOGI(TAG, "WLAN gespeichert: SSID=\"%s\"%s", ssid,
                 (pass && *pass) ? "" : " (offen)");
    return err;
}

const char *settings_net_mode_name(net_mode_t modus) {
    switch (modus) {
        case NET_MODE_CLIENT:    return "Heim-WLAN";
        case NET_MODE_AP:        return "Hotspot";
        case NET_MODE_OFF:       return "Aus";
        default:                 return "?";
    }
}

// --- MQTT-Zugang -------------------------------------------------------------

bool settings_get_mqtt(mqtt_zugang_t *z) {
    if (!z) return false;
    memset(z, 0, sizeof(*z));

    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) return false;

    size_t len = sizeof(z->uri);
    bool da = (nvs_get_str(h, "mqtt_uri", z->uri, &len) == ESP_OK) && z->uri[0];
    if (da) {
        len = sizeof(z->user);
        if (nvs_get_str(h, "mqtt_user", z->user, &len) != ESP_OK) z->user[0] = '\0';
        len = sizeof(z->pass);
        if (nvs_get_str(h, "mqtt_pass", z->pass, &len) != ESP_OK) z->pass[0] = '\0';
        len = sizeof(z->rt_topic);
        if (nvs_get_str(h, "mqtt_rt", z->rt_topic, &len) != ESP_OK) z->rt_topic[0] = '\0';
    }
    nvs_close(h);
    if (!da) z->uri[0] = '\0';
    return da;
}

esp_err_t settings_set_mqtt(const char *uri, const char *user,
                            const char *pass, const char *rt_topic) {
    if (!uri) return ESP_ERR_INVALID_ARG;
    if (strlen(uri) >= MQTT_URI_MAX) return ESP_ERR_INVALID_ARG;
    if (user && strlen(user) >= MQTT_USER_MAX) return ESP_ERR_INVALID_ARG;
    if (pass && strlen(pass) >= MQTT_PASS_MAX) return ESP_ERR_INVALID_ARG;
    if (rt_topic && strlen(rt_topic) >= MQTT_TOPIC_MAX) return ESP_ERR_INVALID_ARG;

    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;

    err = nvs_set_str(h, "mqtt_uri", uri);
    if (err == ESP_OK) err = nvs_set_str(h, "mqtt_user", user ? user : "");
    if (err == ESP_OK) err = nvs_set_str(h, "mqtt_pass", pass ? pass : "");
    if (err == ESP_OK) err = nvs_set_str(h, "mqtt_rt", rt_topic ? rt_topic : "");
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);

    if (err == ESP_OK)
        ESP_LOGI(TAG, "MQTT gespeichert: %s%s", uri[0] ? uri : "(aus)",
                 (user && *user) ? " mit Anmeldung" : "");
    return err;
}

// --- Geraete-PIN -------------------------------------------------------------

#define PIN_MAX_FEHLER   5
#define PIN_SPERRE_US    (60LL * 1000 * 1000)

static uint8_t s_pin_fehler;
static int64_t s_pin_sperre_bis;

void settings_get_pin(char pin[PIN_LAENGE + 1]) {
    strcpy(pin, "1688");                        // Werks-PIN wie am Original

    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) return;
    char buf[PIN_LAENGE + 1];
    size_t len = sizeof(buf);
    if (nvs_get_str(h, "pin", buf, &len) == ESP_OK && strlen(buf) == PIN_LAENGE)
        strcpy(pin, buf);
    nvs_close(h);
}

static bool pin_gueltig(const char *p) {
    if (!p || strlen(p) != PIN_LAENGE) return false;
    for (int i = 0; i < PIN_LAENGE; i++)
        if (p[i] < '0' || p[i] > '9') return false;
    return true;
}

esp_err_t settings_set_pin(const char *neu) {
    if (!pin_gueltig(neu)) return ESP_ERR_INVALID_ARG;

    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_str(h, "pin", neu);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err == ESP_OK) ESP_LOGI(TAG, "PIN geaendert");
    return err;
}

uint32_t settings_pin_sperre_s(void) {
    const int64_t rest = s_pin_sperre_bis - esp_timer_get_time();
    return rest > 0 ? (uint32_t)(rest / 1000000) + 1 : 0;
}

pin_ergebnis_t settings_pin_pruefen(const char *versuch) {
    if (settings_pin_sperre_s() > 0) return PIN_GESPERRT;

    char soll[PIN_LAENGE + 1];
    settings_get_pin(soll);
    if (versuch && strcmp(versuch, soll) == 0) {
        s_pin_fehler = 0;
        return PIN_OK;
    }

    if (++s_pin_fehler >= PIN_MAX_FEHLER) {
        s_pin_fehler = 0;
        s_pin_sperre_bis = esp_timer_get_time() + PIN_SPERRE_US;
        ESP_LOGW(TAG, "PIN: zu viele Fehlversuche — 60 s gesperrt");
        return PIN_GESPERRT;
    }
    return PIN_FALSCH;
}

// --- Sollzustand -------------------------------------------------------------

bool settings_soll_laden(uint8_t *grad_c, uint8_t *dHz) {
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) return false;
    uint8_t v;
    bool gefunden = false;
    // Die Grenzen stehen hier noch einmal: ein verstellter oder halb
    // beschriebener NVS-Eintrag darf keinen unmoeglichen Sollwert auf den
    // Bus bringen. Die Heizung uebernaehme ihn wortwoertlich.
    if (grad_c && nvs_get_u8(h, "soll_temp", &v) == ESP_OK &&
        v >= CTRL_SOLL_MIN && v <= CTRL_SOLL_MAX) {
        *grad_c = v;
        gefunden = true;
    }
    if (dHz && nvs_get_u8(h, "soll_hz", &v) == ESP_OK && v > 0) {
        *dHz = v;
        gefunden = true;
    }
    nvs_close(h);
    return gefunden;
}

esp_err_t settings_soll_sichern(uint8_t grad_c, uint8_t dHz) {
    if (grad_c < CTRL_SOLL_MIN || grad_c > CTRL_SOLL_MAX)
        return ESP_ERR_INVALID_ARG;
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    // nvs_set_u8 schreibt nur, wenn sich der Wert wirklich unterscheidet —
    // eine unveraenderte Sicherung kostet also keinen Schreibzyklus.
    err = nvs_set_u8(h, "soll_temp", grad_c);
    if (err == ESP_OK) err = nvs_set_u8(h, "soll_hz", dHz);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}


esp_err_t settings_set_notbetrieb(uint8_t dHz) {
    const settings_t c = settings_get();
    if (dHz < c.pump_min_dHz || dHz > c.pump_max_dHz) return ESP_ERR_INVALID_ARG;
    const esp_err_t err = nvs_schreiben("notbetrieb_hz", dHz);
    if (err != ESP_OK) return err;
    portENTER_CRITICAL(&s_mux);
    s_cfg.notbetrieb_dHz = dHz;
    portEXIT_CRITICAL(&s_mux);
    ESP_LOGI(TAG, "Ersatzfrequenz bei Fuehlerausfall: %u.%u Hz", dHz / 10, dHz % 10);
    return ESP_OK;
}

// Persistieren vor Laufzeitwechsel: Fehler darf nicht als gespeichert gelten.
esp_err_t settings_set_regel_sanft(bool an) {
    esp_err_t err = nvs_schreiben("regel_sanft", an);
    if (err == ESP_OK) {
        portENTER_CRITICAL(&s_mux);
        s_cfg.regel_sanft = an;
        portEXIT_CRITICAL(&s_mux);
    }
    return err;
}
esp_err_t settings_set_pumpenmenge(uint16_t dml) {
    if (dml < 50 || dml > 1000) return ESP_ERR_INVALID_ARG;
    esp_err_t err = nvs_schreiben16("pumpe_ml1000", dml);
    if (err == ESP_OK) {
        portENTER_CRITICAL(&s_mux);
        s_cfg.pumpe_ml1000_dml = dml;
        portEXIT_CRITICAL(&s_mux);
    }
    return err;
}

esp_err_t settings_set_tankdichte(uint16_t g_l) {
    if (g_l < 800 || g_l > 900) return ESP_ERR_INVALID_ARG;
    esp_err_t err = nvs_schreiben16("tank_dichte", g_l);
    if (err == ESP_OK) {
        portENTER_CRITICAL(&s_mux);
        s_cfg.tank_dichte_g_l = g_l;
        portEXIT_CRITICAL(&s_mux);
    }
    return err;
}

esp_err_t settings_set_tankquelle_id(tank_quelle_t quelle, const char *id, uint16_t tara_g, bool tara_gueltig, uint32_t kapazitaet_ml) {
    char normal[TANK_WAAGE_ID_LEN] = {0};
    if (quelle < TANK_QUELLE_MANUELL || quelle > TANK_QUELLE_DIREKT || tara_g > 30000 ||
        !tank_kapazitaet_gueltig(kapazitaet_ml) ||
        (quelle == TANK_QUELLE_DIREKT && !tank_waage_id_lesen(id, normal))) return ESP_ERR_INVALID_ARG;
    // Auch eine zuvor ausgewaehlte MAC beim manuellen/MQTT-Betrieb merken.
    if (quelle != TANK_QUELLE_DIREKT && id && *id && !tank_waage_id_lesen(id, normal)) return ESP_ERR_INVALID_ARG;
    tank_config_record_t tank;
    memset(&tank, 0, sizeof(tank));
    tank.version = 3;
    tank.flags = (quelle != TANK_QUELLE_MANUELL ? 1 : 0) | (tara_gueltig ? 2 : 0);
    tank.tara_g = tara_g;
    tank.kapazitaet_ml = kapazitaet_ml;
    tank.quelle = quelle;
    memcpy(tank.id, normal, sizeof(tank.id));
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_blob(h, "tank_cfg", &tank, sizeof(tank));
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err == ESP_OK) {
        portENTER_CRITICAL(&s_mux);
        s_cfg.tank_waage = quelle != TANK_QUELLE_MANUELL;
        s_cfg.tank_quelle = quelle;
        memcpy(s_cfg.tank_waage_id, normal, sizeof(normal));
        s_cfg.tank_tara_g = tara_g;
        s_cfg.tank_tara_gueltig = tara_gueltig;
        s_cfg.tank_kapazitaet_ml = kapazitaet_ml;
        portEXIT_CRITICAL(&s_mux);
    }
    return err;
}

esp_err_t settings_set_tankquelle(bool waage, uint16_t tara_g, bool tara_gueltig, uint32_t kapazitaet_ml) {
    const settings_t cfg = settings_get();
    // Legacy-Clients duerfen beim Kalibrieren eine Direktwaage nicht auf MQTT umschalten.
    tank_quelle_t quelle = waage ? (cfg.tank_waage ? settings_tankquelle(&cfg) : TANK_QUELLE_MQTT) : TANK_QUELLE_MANUELL;
    return settings_set_tankquelle_id(quelle, cfg.tank_waage_id, tara_g, tara_gueltig, kapazitaet_ml);
}
