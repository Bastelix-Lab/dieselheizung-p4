// Dauerhafte Einstellungen in NVS: Betriebsart der Funkschnittstelle und
// die geschuetzten Heizungsparameter.
//
// Writer: Display-Oberflaeche (spaeter auch Webseite), Reader: Bus-Master
// und WLAN-Modul. Zugriff nur ueber die Funktionen unten.
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"
#include "language.h"
#include "verbrauch.h"

// Bluetooth gab es hier mal als Platzhalter (Wert 2) — gestrichen am
// 27.07.2026: die Handy-App spricht HTTP ueber Heim-WLAN oder Hotspot,
// BLE braeuchte niemand. settings_init() biegt alte NVS-Werte um.
typedef enum {
    NET_MODE_CLIENT = 0,    // Heim-WLAN (Station)
    NET_MODE_AP,            // eigener Access Point, z. B. beim Camping
    NET_MODE_OFF,           // Funk aus, Bedienung nur ueber das Display
    NET_MODE_ANZAHL
} net_mode_t;

// Die Heizungsparameter sind GERAETESPEZIFISCH — sie stehen im geschuetzten
// Menue des Original-Bedienteils (PIN 1688) und unterscheiden sich je nach
// Heizung deutlich. Sie gehoeren deshalb in den NVS und in die Oberflaeche,
// nicht in die Firmware: ein Nachbauer liest sie an seinem Originaldisplay
// ab und traegt sie ein, ohne etwas neu zu kompilieren.
// Betriebsart der Heizung, wie am Original-Bedienteil umschaltbar:
//   Thermostat — Raumtemperatur, wahlweise sanfte P4-Regelung oder
//                urspruengliche Zweistufenregelung der Heizung.
//   Fest-Hz    — man waehlt die Pumpenfrequenz direkt. Mehr Hertz heisst
//                mehr Diesel, schnellerer Luefter, mehr Waerme. Ohne
//                Temperaturrueckmeldung, laeuft also durch bis zum Abschalten.
typedef enum {
    HEIZ_MODUS_THERMOSTAT = 0,
    HEIZ_MODUS_FEST_HZ    = 1,
} heiz_modus_t;

typedef struct {
    language_t language;
    uint32_t language_revision; // Laufzeitzaehler gegen verspaetete Web-Antworten
    net_mode_t net_mode;
    heiz_modus_t heiz_modus;
    bool regel_sanft;
    bool automatik_aktiv;    // lokale Ein-/Ausschaltregelung statt HA/Zeitplan
    uint8_t automatik_ein_c; // Start bei <= dieser Temperatur
    uint8_t automatik_aus_c; // Stopp bei >= dieser Temperatur
    uint32_t automatik_generation; // nur RAM: jede bewusste false->true-Aktivierung
    uint16_t tank_dichte_g_l; // Diesel, Vorgabe 835 g/l; Waage meldet BRUTTO
    uint16_t tank_tara_g;     // Behaelter + alles, was mitgewogen wird
    bool tank_tara_gueltig;  // 0 g muss ebenfalls ausdruecklich bestaetigt werden
    bool tank_waage;         // Kompatibilitaet: true bei MQTT oder Direktwaage
    tank_quelle_t tank_quelle;
    char tank_waage_id[TANK_WAAGE_ID_LEN]; // nur ausgewaehlte Direktwaage
    uint32_t tank_kapazitaet_ml; // 1..100 l, Vorgabe 20 l; absoluter Inhalt separat
    uint16_t pumpe_ml1000_dml; // 0,1 ml je 1000 Huebe; nur Verbrauchsschaetzung
    uint8_t    pump_min_dHz;    // 0,1 Hz — untere Foerdermenge
    uint8_t    notbetrieb_dHz; // eigene Ersatzfrequenz bei Ausfall aller Raumfuehler
    uint8_t    pump_max_dHz;    // 0,1 Hz — obere Foerdermenge
    uint16_t   fan_min_rpm;     // untere Luefterdrehzahl
    uint16_t   fan_max_rpm;     // obere Luefterdrehzahl
    uint8_t    voltage_dV;      // 0,1 V — 120 = 12 V, 240 = 24 V
    uint8_t    fan_sensor;      // 1 oder 2 (Menuepunkt SN-1 / SN-2)
    uint8_t    glow_power;      // 1..6 (Menuepunkt PF-1 .. PF-6)
} settings_t;

// Alte Aufrufer setzen nur tank_waage. Deren Waage war immer MQTT.
static inline tank_quelle_t settings_tankquelle(const settings_t *cfg) {
    return !cfg->tank_waage ? TANK_QUELLE_MANUELL :
        cfg->tank_quelle == TANK_QUELLE_DIREKT ? TANK_QUELLE_DIREKT : TANK_QUELLE_MQTT;
}

// Grenzen fuer die Pumpenverstellung (0,1 Hz). Bewusst eng gehalten:
// die Werte bestimmen das Gemisch und damit die Verbrennung.
#define PUMP_DHZ_MIN_ERLAUBT    8       // 0,8 Hz
#define PUMP_DHZ_MAX_ERLAUBT    60      // 6,0 Hz

// Lueftergrenzen laut Protokolldoku und beobachteten Originalwerten
// (2 kW ab ~1450, 5 kW bis 4500).
#define FAN_RPM_MIN_ERLAUBT     1000
#define FAN_RPM_MAX_ERLAUBT     6000

// Einmal beim Boot aufrufen, vor allen anderen Modulen: laedt aus NVS,
// faellt auf die Vorgaben aus app_config.h zurueck.
void settings_init(void);

settings_t settings_get(void);

// Setzen und sofort in NVS ablegen.
esp_err_t settings_set_net_mode(net_mode_t modus);
esp_err_t settings_set_pump(uint8_t min_dHz, uint8_t max_dHz);
esp_err_t settings_set_fan(uint16_t min_rpm, uint16_t max_rpm);
esp_err_t settings_set_heiz_modus(heiz_modus_t modus);
esp_err_t settings_set_notbetrieb(uint8_t dHz);
esp_err_t settings_set_regel_sanft(bool an);
// Ein zusammenhaengender NVS-Datensatz, erst nach erfolgreichem Commit wirksam.
// 8..35 Grad, ein < aus. Aktivieren nur im Thermostatbetrieb; Fest-Hz wird
// bei aktiver Automatik abgelehnt. Unveraenderte Werte schreiben kein Flash.
esp_err_t settings_set_automatik(bool aktiv, uint8_t ein_c, uint8_t aus_c);
// Nach gesendetem manuellem Stop ausserhalb der Controller-Sperre aufrufen.
// Nur dieselbe Aktivierung ausschalten; neue Aktivierung bleibt unberuehrt.
// Uebernimmt aktuelle Grenzen unter Guard, kein Schreiben wenn bereits aus.
esp_err_t settings_automatik_stop_sichern(uint32_t generation);
// Kurzer Controller-Frameguard von Settings-Snapshot bis UART-Ausgabe. Kein
// Warten/Allokieren; false = Settings werden gerade geschrieben. Unter dem
// Guard duerfen keine Settings-Setter aufgerufen werden. Nur nach true beenden.
bool settings_automatik_rahmen_begin(void);
void settings_automatik_rahmen_ende(void);
esp_err_t settings_set_pumpenmenge(uint16_t dml);
esp_err_t settings_set_language(language_t language);

// "Thermostat" / "Fest-Hz" fuer die Anzeige.
const char *settings_heiz_modus_name(heiz_modus_t modus);

// Werte aus dem geschuetzten Menue: Betriebsspannung (120 oder 240 = 0,1 V),
// Drehzahlsensor (1 = SN-1, 2 = SN-2), Gluehkerzenleistung (1..6 = PF-x).
esp_err_t settings_set_heizung(uint8_t voltage_dV, uint8_t fan_sensor,
                               uint8_t glow_power);

// --- WLAN-Zugangsdaten -----------------------------------------------------
// Liegen als Strings im NVS, nicht in app_config.h: eingerichtet wird ueber
// den Hotspot, ein neues Netz kostet also kein Neuflashen. Absichtlich nicht
// in settings_t gespiegelt — gelesen wird nur beim Verbindungsaufbau.
#define WIFI_SSID_MAX   33      // 32 Zeichen + Abschluss
#define WIFI_PASS_MAX   65      // 64 Zeichen + Abschluss

// Holt die gespeicherten Zugangsdaten. Liefert false, wenn noch keine
// SSID hinterlegt ist (dann gehoert das Geraet in den Hotspot-Betrieb).
// pass darf NULL sein, wenn nur die SSID interessiert.
bool settings_get_wifi(char *ssid, size_t ssid_len, char *pass, size_t pass_len);

// Speichert Zugangsdaten. Eine leere SSID loescht den Eintrag.
esp_err_t settings_set_wifi(const char *ssid, const char *pass);

// Klartext fuer Anzeige ("Heim-WLAN", "Hotspot", ...).
const char *settings_net_mode_name(net_mode_t modus);

// --- Geraete-PIN fuer den geschuetzten Bereich -------------------------------
// Schuetzt die Gemisch- und Heizungswerte (wie die PIN 1688 im Original).
// Die Pruefung sitzt in der FIRMWARE, nicht in der Oberflaeche — sonst waere
// sie Theater, die API bliebe ja offen. Web und Display teilen sich den
// Fehlversuchszaehler: ab 5 falschen Eingaben 60 s Sperre.
#define PIN_LAENGE 4

typedef enum { PIN_OK, PIN_FALSCH, PIN_GESPERRT } pin_ergebnis_t;

// Liefert die gespeicherte PIN; ohne Eintrag die Werks-PIN "1688".
void settings_get_pin(char pin[PIN_LAENGE + 1]);

// Neue PIN speichern — genau 4 Ziffern, sonst ESP_ERR_INVALID_ARG.
esp_err_t settings_set_pin(const char *neu);

// Versuch pruefen (NULL/leer zaehlt als falsch). Zaehlt Fehlversuche.
pin_ergebnis_t settings_pin_pruefen(const char *versuch);

// Restdauer einer laufenden Sperre in Sekunden, 0 = frei.
uint32_t settings_pin_sperre_s(void);

// --- MQTT-Zugang -------------------------------------------------------------
// Wie das WLAN: Strings im NVS, zur Laufzeit einstellbar (Web-Modal), nichts
// einkompiliert. Eine leere Broker-URI bedeutet "MQTT aus".
#define MQTT_URI_MAX    97      // z.B. mqtt://192.168.1.20:1883
#define MQTT_USER_MAX   33
#define MQTT_PASS_MAX   65
#define MQTT_TOPIC_MAX  97      // Raumtemperatur-Topic (Abo)

typedef struct {
    char uri[MQTT_URI_MAX];
    char user[MQTT_USER_MAX];
    char pass[MQTT_PASS_MAX];
    char rt_topic[MQTT_TOPIC_MAX];  // externes Raumtemperatur-Topic, leer = aus
} mqtt_zugang_t;

// Holt den gespeicherten Zugang. Liefert false, wenn keine URI hinterlegt
// ist (MQTT dann aus); die Struktur ist trotzdem definiert (leere Strings).
bool settings_get_mqtt(mqtt_zugang_t *z);

// Speichert den Zugang. Leere URI loescht den Eintrag (= MQTT aus).
// user/pass/rt_topic duerfen NULL sein (werden dann als leer gespeichert).
esp_err_t settings_set_mqtt(const char *uri, const char *user,
                            const char *pass, const char *rt_topic);

// --- Sollzustand ueber einen Neustart hinweg ---------------------------------
// Ein Reset (Brownout, Absturz, Watchdog) stoppt die Heizung NICHT — sie
// laeuft mit ihrer letzten Anweisung weiter. Stuende der Sollwert danach
// wieder auf der Werksvorgabe, wuerde ploetzlich gegen einen Wert geregelt,
// den niemand eingestellt hat. Deshalb ueberlebt er im NVS.
//
// Bewusst NICHT gespeichert wird "an/aus": Was die Heizung tut, sagt sie im
// RunState selbst, und ein Geraet, das nach einem Stromausfall von allein
// Diesel foerdert, waere eine unangenehme Ueberraschung.

// Liefert false, wenn noch nie etwas gesichert wurde (dann bleiben die
// uebergebenen Werte unveraendert).
bool settings_soll_laden(uint8_t *grad_c, uint8_t *dHz);

// Sichert beide Sollwerte. Der Aufrufer entprellt — jeder Tastendruck
// einzeln ins Flash zu schreiben, kostet Schreibzyklen.
esp_err_t settings_soll_sichern(uint8_t grad_c, uint8_t dHz);


esp_err_t settings_set_tankdichte(uint16_t g_l);
// Atomarer NVS-Baustein. Laufende UI/API benutzt tankstand_quelle_setzen(),
// damit absoluter Vorrat, Invalidierung und Nachfuellrevision zusammenpassen.
esp_err_t settings_set_tankquelle(bool waage, uint16_t tara_g, bool tara_gueltig, uint32_t kapazitaet_ml);

// Expliziter Transportwechsel; Quelle und ausgewaehlte MAC werden atomar gespeichert.
esp_err_t settings_set_tankquelle_id(tank_quelle_t quelle, const char *id, uint16_t tara_g, bool tara_gueltig, uint32_t kapazitaet_ml);
