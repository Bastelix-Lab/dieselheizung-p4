// =====================================================================
// LVGL-Oberflaeche auf dem 4,3"-Panel (Guition JC4880P443).
//
// Zeigt denselben Zustand wie die Webseite und nutzt dieselben Kommandos.
// Das Panel ist nativ 480x800 (hochkant); die Oberflaeche laeuft gedreht
// im Querformat 800x480.
//
// Die Schriften liegen unter main/fonts/ und enthalten Latin-1 (Umlaute,
// Grad-Zeichen) samt LVGL-Symbolen - die eingebauten Montserrat-Fonts
// koennen nur ASCII.
// =====================================================================
#include "ui.h"
#include <stdarg.h>

#include "ble_link.h"
#include "bluewire.h"
#include "controller.h"
#include "c6_update.h"
#include "display.h"
#include "esp_app_desc.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_netif.h"
#include "esp_lvgl_port.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "heater_state.h"
#include "raumtemp.h"
#include "mqtt.h"
#include "settings.h"
#include <stdatomic.h>
#include "tankstand.h"
#include "wifi.h"
#include "zeit.h"
#include "zeitplan.h"

static const char *TAG = "ui";
static _Atomic uint32_t s_ui_ticks;

uint32_t ui_fortschritt(void) {
    return atomic_load_explicit(&s_ui_ticks, memory_order_relaxed);
}

// Eigene Schriften: Montserrat mit Latin-1 (Umlaute, Grad-Zeichen) plus die
// LVGL-Symbole. Erzeugt mit lv_font_conv, siehe firmware/README.md.
// font_de_14 ersetzt LVGLs eingebautes Montserrat 14 als Erbschrift der
// Betriebsseite. Der eingebaute Font kann nur ASCII — jedes ü, ö, ä oder ß
// in einem Label ohne eigene Schriftzuweisung wurde als leeres Kaestchen
// gezeichnet. Gleiche Groesse, nur groesserer Zeichensatz, deshalb aendert
// sich am Layout nichts.
LV_FONT_DECLARE(font_de_14);
LV_FONT_DECLARE(font_de_20);
LV_FONT_DECLARE(font_de_28);
LV_FONT_DECLARE(font_de_64);

static language_t s_ui_language;
// Nur Objektzeiger + Zeiger auf const-Flashtexte. Keine zweite Oberflaeche,
// keine Kopie beider Sprachen pro Label. Alle Zugriffe im LVGL-Kontext.
#define UI_LANGUAGE_LABELS 176 // +128 Byte auf P4 fuer Automatikseite; Tankdialog-Reserve bleibt erhalten
static struct { lv_obj_t *obj; const translation_t *text; } s_language_labels[UI_LANGUAGE_LABELS];
static void language_label_deleted(lv_event_t *e) {
    lv_obj_t *obj = lv_event_get_target(e);
    for (size_t i = 0; i < UI_LANGUAGE_LABELS; i++)
        if (s_language_labels[i].obj == obj) s_language_labels[i].obj = NULL;
}
static void language_label_bind(lv_obj_t *obj, const translation_t *text) {
    size_t free_slot = UI_LANGUAGE_LABELS;
    for (size_t i = 0; i < UI_LANGUAGE_LABELS; i++) {
        if (s_language_labels[i].obj == obj) { s_language_labels[i].text = text; return; }
        if (!s_language_labels[i].obj && free_slot == UI_LANGUAGE_LABELS) free_slot = i;
    }
    if (!text) return;
    if (free_slot == UI_LANGUAGE_LABELS) {
        ESP_LOGE(TAG, "Sprach-Labeltabelle voll");
        return;
    }
    s_language_labels[free_slot].obj = obj;
    s_language_labels[free_slot].text = text;
    lv_obj_add_event_cb(obj, language_label_deleted, LV_EVENT_DELETE, NULL);
}
static const char *ui_tr(const char *de) { return language_text(s_ui_language, de); }
static void ui_label_raw(lv_obj_t *obj, const char *text) {
    language_label_bind(obj, NULL);
    lv_label_set_text(obj, text);
}
static void ui_label_text(lv_obj_t *obj, const char *de) {
    const translation_t *text = language_find(de);
    language_label_bind(obj, text);
    if (text) lv_label_set_text_static(obj, s_ui_language == LANG_EN ? text->en : text->de);
    else lv_label_set_text(obj, de);
}
static void ui_label_format(lv_obj_t *obj, const char *fmt, ...) LV_FORMAT_ATTRIBUTE(2, 3);
static void ui_label_format(lv_obj_t *obj, const char *fmt, ...) {
    language_label_bind(obj, NULL);
    va_list args;
    va_start(args, fmt);
    lv_label_set_text_vfmt(obj, ui_tr(fmt), args);
    va_end(args);
}
static void language_static_refresh(void) {
    for (size_t i = 0; i < UI_LANGUAGE_LABELS; i++) {
        const translation_t *text = s_language_labels[i].text;
        if (s_language_labels[i].obj && text)
            lv_label_set_text_static(s_language_labels[i].obj, s_ui_language == LANG_EN ? text->en : text->de);
    }
}
#define lv_label_set_text ui_label_text
#define lv_label_set_text_fmt ui_label_format

static lv_obj_t *s_language_error;
static void language_button_cb(lv_event_t *e) {
    (void)e;
    const language_t next = settings_get().language == LANG_EN ? LANG_DE : LANG_EN;
    if (settings_set_language(next) != ESP_OK) {
        ESP_LOGW(TAG, "Sprache konnte nicht gespeichert werden");
        if (!s_language_error) {
            s_language_error = lv_label_create(lv_layer_top());
            lv_obj_set_style_text_font(s_language_error, &font_de_14, 0);
            lv_obj_set_style_bg_color(s_language_error, lv_color_hex(0x18284F), 0);
            lv_obj_set_style_bg_opa(s_language_error, LV_OPA_COVER, 0);
            lv_obj_set_style_pad_all(s_language_error, 8, 0);
            lv_obj_align(s_language_error, LV_ALIGN_BOTTOM_MID, 0, -8);
        }
        lv_label_set_text(s_language_error, "Sprache konnte nicht gespeichert werden");
        lv_obj_remove_flag(s_language_error, LV_OBJ_FLAG_HIDDEN);
    } else if (s_language_error) lv_obj_add_flag(s_language_error, LV_OBJ_FLAG_HIDDEN);
    // Der LVGL-Timer uebernimmt die Sprache, ohne Eingaben/Seiten neu aufzubauen.
}
static lv_obj_t *language_button(lv_obj_t *parent) {
    lv_obj_t *button = lv_button_create(parent);
    lv_obj_set_size(button, 100, 32);
    lv_obj_add_event_cb(button, language_button_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *label = lv_label_create(button);
    lv_label_set_text(label, "DE / EN");
    lv_obj_set_style_text_font(label, &font_de_14, 0);
    lv_obj_center(label);
    return button;
}

// Farbwelt der Webseite (dunkles Blau-Glas).
#define COL_BG          lv_color_hex(0x0A1024)
#define COL_CARD        lv_color_hex(0x18284F)
#define COL_ACCENT      lv_color_hex(0x6F9DFF)
#define COL_TEXT        lv_color_hex(0xE8EDFB)
#define COL_TEXT_DIM    lv_color_hex(0x93A4CC)
#define COL_OK          lv_color_hex(0x4ADE80)
#define COL_WARN        lv_color_hex(0xF87171)

static lv_obj_t *s_lbl_status;
static lv_obj_t *s_btn_start;      // wird gesperrt, solange kein START moeglich ist
static lv_obj_t *s_btn_soll_minus, *s_btn_soll_plus;
static lv_obj_t *s_btn_regel;      // Regelfuehler durchschalten
static lv_obj_t *s_lbl_regel;
static lv_obj_t *s_lbl_regel_hint;
static lv_obj_t *s_lbl_uhr;
static lv_obj_t *s_lbl_ist;
static lv_obj_t *s_lbl_ist_txt;     // Beschriftung unter der grossen Zahl
static lv_obj_t *s_lbl_soll;
static lv_obj_t *s_lbl_fehler;
static lv_obj_t *s_lbl_fuss;
static lv_obj_t *s_val_spannung;
static lv_obj_t *s_val_luefter;
static lv_obj_t *s_val_hx;
static lv_obj_t *s_val_pumpe;
static lv_obj_t *s_val_gluehkerze;

// Einstellungsseite
static lv_obj_t *s_screen_haupt;
static lv_obj_t *s_screen_setup;
static lv_obj_t *s_modus_knopf[NET_MODE_ANZAHL];
static lv_obj_t *s_heiz_knopf[2];       // Thermostat / Fest-Hz

// Service-Seite: die Werte des geschuetzten Menues (1688) + Priming
static lv_obj_t *s_screen_service;
static lv_obj_t *s_service_sperre;      // PIN-Overlay ueber der Seite
static lv_obj_t *s_lbl_pin_punkte;
static lv_obj_t *s_lbl_pin_info;
static char      s_pin_puffer[PIN_LAENGE + 1];
static bool      s_service_entsperrt;
static lv_obj_t *s_lbl_pumpe_min;
static lv_obj_t *s_lbl_pumpe_max;
static lv_obj_t *s_lbl_fan_min;
static lv_obj_t *s_lbl_fan_max;
static lv_obj_t *s_volt_knopf[2];       // U-12 / U-24
static lv_obj_t *s_sn_knopf[2];         // SN-1 / SN-2
static lv_obj_t *s_pf_knopf[6];         // PF-1 .. PF-6
static lv_obj_t *s_lbl_priming;

// Info-Seite
static lv_obj_t *s_screen_info;
static lv_obj_t *s_lbl_info_netz;
static lv_obj_t *s_lbl_info_ap;    // Zugang zum geraeteeigenen WLAN
static lv_obj_t *s_lbl_info_speicher;
static lv_obj_t *s_lbl_info_zeit;
static lv_obj_t *s_lbl_info_built;

// Reihenfolge beim Wischen (im Kreis):
// Betrieb -> Automatik -> Zeitschaltuhr -> Einstellungen -> Service -> Übersicht
#define SEITEN 6
#define SEITE_INFO 5
static lv_obj_t *s_seiten[SEITEN];
static int s_seite_idx = 0;

// Lokale Automatik: nur ein kleiner Bearbeitungsentwurf, keine zweite Settings-Kopie.
static lv_obj_t *s_screen_automatik;
static lv_obj_t *s_auto_aktiv, *s_auto_ein, *s_auto_aus, *s_auto_status, *s_auto_hinweis;
static bool s_auto_edit_aktiv, s_auto_edit_dirty;
static uint8_t s_auto_edit_ein, s_auto_edit_aus;
static bool s_auto_basis_aktiv;
static uint8_t s_auto_basis_ein, s_auto_basis_aus;

// Zeitschaltuhr: Uebersicht (Wisch-Seite) und Editor (nur ueber Antippen)
static lv_obj_t *s_screen_plan;
static lv_obj_t *s_screen_plan_edit;
static lv_obj_t *s_lbl_plan_naechster;
static lv_obj_t *s_plan_zeile[ZEITPLAN_SLOTS];
static lv_obj_t *s_lbl_plan_tage[ZEITPLAN_SLOTS];
static lv_obj_t *s_lbl_plan_zeit[ZEITPLAN_SLOTS];
static lv_obj_t *s_lbl_plan_soll[ZEITPLAN_SLOTS];

// Editor-Zustand: der bearbeitete Eintrag liegt hier, bis "Sichern" kommt.
static int        s_edit_idx;
static zeitplan_t s_edit;
static lv_obj_t  *s_edit_titel;
static lv_obj_t  *s_edit_tag_knopf[7];
static lv_obj_t  *s_edit_lbl_ein;
static lv_obj_t  *s_edit_lbl_aus;
static lv_obj_t  *s_edit_lbl_soll;
static lv_obj_t  *s_edit_lbl_aktiv;

LV_IMAGE_DECLARE(logo_bastelix);

// --- Bausteine -------------------------------------------------------

// Karte im Glass-Stil: leicht aufgehellte Flaeche mit weichem Rand.
static lv_obj_t *karte_neu(lv_obj_t *parent) {
    lv_obj_t *k = lv_obj_create(parent);
    lv_obj_set_style_bg_color(k, COL_CARD, 0);
    lv_obj_set_style_bg_opa(k, LV_OPA_50, 0);
    lv_obj_set_style_border_color(k, lv_color_white(), 0);
    lv_obj_set_style_border_opa(k, LV_OPA_20, 0);
    lv_obj_set_style_border_width(k, 1, 0);
    lv_obj_set_style_radius(k, 14, 0);
    lv_obj_set_style_pad_all(k, 10, 0);
    lv_obj_clear_flag(k, LV_OBJ_FLAG_SCROLLABLE);
    return k;
}

// Kleine Messwert-Kachel: Beschriftung oben, Wert darunter.
static lv_obj_t *kachel_neu(lv_obj_t *parent, const char *titel) {
    lv_obj_t *k = karte_neu(parent);
    lv_obj_set_flex_grow(k, 1);
    lv_obj_set_height(k, LV_PCT(100));
    lv_obj_set_flex_flow(k, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(k, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    // Beschriftung darf zwei Zeilen hoch sein ("Wärme-/tauscher" passt sonst
    // nicht in die Kachel). Feste Hoehe fuer alle, damit die Werte darunter
    // in jeder Kachel auf gleicher Hoehe stehen.
    lv_obj_t *t = lv_label_create(k);
    lv_label_set_text(t, titel);
    lv_obj_set_style_text_color(t, COL_TEXT_DIM, 0);
    lv_obj_set_style_text_font(t, &font_de_20, 0);
    lv_obj_set_width(t, LV_PCT(100));
    lv_obj_set_height(t, 48);
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_t *v = lv_label_create(k);
    lv_label_set_text(v, "--");
    lv_obj_set_style_text_color(v, COL_TEXT, 0);
    lv_obj_set_style_text_font(v, &font_de_28, 0);
    return v;
}

static void cmd_event_cb(lv_event_t *e) {
    controller_cmd_t cmd = (controller_cmd_t)(intptr_t)lv_event_get_user_data(e);
    bool ok = controller_post_cmd(cmd);
    ESP_LOGI(TAG, "Kommando %d vom Display: %s", (int)cmd, ok ? "angenommen" : "abgelehnt");
}

static lv_obj_t *knopf_neu(lv_obj_t *parent, const char *text,
                           controller_cmd_t cmd, lv_color_t farbe) {
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_style_bg_color(b, farbe, 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_80, 0);
    lv_obj_set_style_radius(b, 12, 0);
    lv_obj_set_flex_grow(b, 1);
    lv_obj_set_height(b, LV_PCT(100));
    lv_obj_add_event_cb(b, cmd_event_cb, LV_EVENT_CLICKED, (void *)(intptr_t)cmd);
    // Aussehen fuer gesperrte Knoepfe (LVGL unterdrueckt dann auch die Klicks)
    lv_obj_set_style_bg_opa(b, LV_OPA_20, LV_STATE_DISABLED);
    lv_obj_set_style_text_color(b, lv_color_hex(0x7A899B), LV_STATE_DISABLED);

    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_font(l, &font_de_28, 0);
    lv_obj_center(l);
    return b;
}

// --- Seitenhilfe: ein gemeinsamer, nur bei Bedarf angelegter Dialog -----
typedef enum { HILFE_BETRIEB, HILFE_AUTOMATIK, HILFE_PLAN, HILFE_EDITOR, HILFE_SETUP, HILFE_SERVICE, HILFE_INFO, HILFE_ANZAHL } hilfe_kontext_t;
static lv_obj_t *s_hilfe_overlay, *s_hilfe_scroll;
static const char *const s_hilfe_titel[HILFE_ANZAHL] = {
    "Hilfe: Betrieb",
    "Hilfe: Heizautomatik",
    "Hilfe: Zeitpläne",
    "Hilfe: Zeitplan bearbeiten",
    "Hilfe: Einstellungen",
    "Hilfe: Service",
    "Hilfe: Übersicht",
};
static const char *const s_hilfe_texte[HILFE_ANZAHL] = {
    "Start und Stopp\nStart ist nur bei bestätigtem Stillstand, gültigem Bus und freigegebenem Tank möglich. Stopp beendet den Betrieb mit Nachglühen und Abkühlen. Netzteil und Bus dafür eingeschaltet lassen.\n\nTemperatur und Leistung\nIm Thermostatbetrieb wählen Soll -/+ die Raumtemperatur. Fest-Hz wählt die Pumpenfrequenz. Ein fehlender Raumfühler führt im laufenden Thermostatbetrieb zur eingestellten Ersatzfrequenz.\n\nLokale Automatik\nIst sie aktiv, zeigt die Hauptseite ihre beiden Grenzen; Start und Sollwerttasten sind dann gesperrt. Die Grenzen lassen sich auf der nächsten Seite ändern. Stopp bleibt möglich und deaktiviert die Automatik.\n\nMesswerte\nOhne aktuelle Heizungsantwort werden Heizungswerte als -- angezeigt. Raumfühler, WLAN und Uhr können trotzdem weiter gültig sein. Nach einem Fehler nicht blind erneut starten: erst Ursache und Heizungszustand prüfen.",
    "Grenzen und Speichern\nVorgabe: Start bei/unter 12 °C, Stopp bei/über 15 °C. Beide Grenzen sind von 8 bis 35 °C einstellbar; dazwischen muss mindestens 1 °C liegen. Erst Sichern übernimmt den Entwurf. Zum Aktivieren muss Thermostat gewählt sein. Zwischen den Grenzen bleibt der bisherige Zustand erhalten.\n\nLaufzeit und Pause\nEin Temperaturstopp wartet zehn Minuten ab bestätigtem Läuft ab. Die Zündphase wird nicht abgebrochen; die Temperatur kann deshalb über die obere Grenze steigen. Den vollständigen Nachlauf abwarten, danach zehn Minuten Pause ab Aus/Standby. Auch nach Einschalten des P4 oder erneutem Aktivieren gilt diese Pause.\n\nStartfreigaben\nTank unter 5 % oder Vorrat unbekannt: kein neuer Start. Laufender Heizbetrieb wird dadurch nicht gestoppt. Ohne gültige Raumtemperatur kein Start; eine laufende Heizung nutzt bei Fühlerausfall die eingestellte Ersatzfrequenz.\n\nStopp und Stromausfall\nStopp deaktiviert die Automatik und fährt kontrolliert herunter. Automatik nur auszuschalten stoppt einen laufenden Heizbetrieb nicht. Nach Stromausfall darf eine gespeicherte aktive Automatik mit gültigen Temperatur-, Bus- und Tankdaten wieder übernehmen.\n\nHA, Zeitpläne und Fehler\nDie P4-Zeitpläne pausieren bei lokaler Automatik. Andere Start-, Sollwert-, Hz- und Vorfüllbefehle sind gesperrt. Eine konkurrierende HA-Automation abschalten: Ihr Stopp würde die lokale Automatik deaktivieren. Nach Fehlstart, Heizungsfehler oder unerwartetem Betriebsende die Ursache prüfen und Automatik bewusst aus- und wieder einschalten. Mit direkt verfügbaren Fühler- und Tankdaten ist kein HA oder Internet nötig.",
    "Zeitpläne bedienen\nÄndern öffnet den gewählten Eintrag. Tage, Ein- und Ausschaltzeit, Solltemperatur und aktiv einstellen; erst Sichern speichert. Vier Einträge sind möglich. Eine Ausschaltzeit vor der Einschaltzeit führt über Mitternacht.\n\nUhr und Startsperren\nOhne gültige Uhrzeit schaltet kein Zeitplan. Neue Starts brauchen eine frische Heizungsantwort und gültigen Vorrat über der Startsperre. Nachlauf wird nicht abgebrochen.\n\nZusammenspiel\nDie lokale Heizautomatik pausiert alle P4-Zeitpläne. Nach ihrem Ausschalten wird kein verstrichener Start nachgeholt. Ein manueller Stopp hat Vorrang vor dem laufenden Plan; der nächste reguläre Schaltpunkt kann wieder schalten.\n\nUnbeaufsichtigter Betrieb\nVor Aktivierung Auspuff, Zuluft, Versorgung und Tank prüfen. Zum normalen Stoppen das Netzteil nicht abschalten.",
    "Eintrag bearbeiten\nAktiv schaltet diesen Eintrag ein oder aus. Gewählte Wochentage werden hervorgehoben. Stunden ändern sich einzeln, Minuten in Fünferschritten. Die Solltemperatur ist von 8 bis 35 °C einstellbar.\n\nSichern und Zurück\nSichern übernimmt alle Werte dieses Eintrags. Zurück verlässt den Editor ohne Speichern. Ein Sprachwechsel oder die Hilfe verändert den Entwurf nicht.\n\nSchaltverhalten\nBei Ausschaltzeit vor Einschaltzeit läuft das Zeitfenster über Mitternacht. Gleiche Ein- und Ausschaltzeit bedeutet ein Zeitfenster von 24 Stunden. Eine gültige Uhrzeit und die üblichen Startfreigaben sind erforderlich; die lokale Automatik pausiert Zeitpläne.",
    "Betriebsart\nThermostat regelt nach dem ausgewählten Raumfühler. Fest-Hz arbeitet ohne Temperaturregelung; die Hauptseite wählt direkt die Pumpenfrequenz. Mehr Hertz bedeutet mehr Brennstoff und Wärme. Lokale Automatik benötigt Thermostatbetrieb.\n\nRegelfühler\nAntippen wählt einen der direkt gemeldeten Fühler. Es regelt immer nur eine Quelle. Fehlt der gewählte externe Fühler, wird ein gültiger eingebauter Fühler verwendet. Fehlt jeder gültige Raumwert, nutzt eine laufende Heizung die Ersatzfrequenz; lokale Automatik startet dann nicht neu.\n\nFühler koppeln\nNimmt einen Bluetooth-Fühler auf, der unten \"Heizung: Fühler koppeln\" zeigt. Fühler und Display zeigen danach denselben Code; erst nach der Bestätigung hier oder auf der Webseite wird er übernommen. Entfernen geht auf der Webseite.\n\nVerbindung\nEine geänderte Verbindungsart wirkt nach Neustart. Im Hotspotbetrieb ist die Webseite unter 192.168.4.1 erreichbar. Name und Zugangsdaten des Geräte-WLANs stehen auf Übersicht. Heim-WLAN und optional MQTT lassen sich über die Webseite einrichten.\n\nTank und Neustart\nTank / Nachfüllen öffnet die Vorratsverwaltung. Unter 5 % oder bei unbekanntem Vorrat bleiben neue Starts gesperrt. Ein P4-Neustart ersetzt keinen Heizungsstopp; bei laufender Heizung zuerst den gewünschten Betriebszustand bewusst festlegen.",
    "Geschützter Bereich\nDer PIN schützt Betriebsparameter. Pumpen- und Lüftergrenzen bestimmen das Verbrennungsgemisch. Nur passende, bekannte Werte einstellen; ein Übertragen an die Heizung kann deren gespeicherte Werte ändern.\n\nVorfüllen\nVorfüllen fördert Diesel ohne Zündung. Es ist nur bei bestätigtem Stillstand erlaubt und endet spätestens nach 30 Sekunden. Taste gedrückt halten; Loslassen stoppt sofort. Wischen verhindert versehentliches Auslösen. Fehlende Busantwort oder Startsperre brechen ab. Unter 5 % oder bei unbekanntem Vorrat bleibt Vorfüllen gesperrt; ebenso bei lokaler Automatik.\n\nHilfe ist keine Freigabe\nDas Öffnen dieser Hilfe entsperrt keinen PIN und sendet keine Heizungsbefehle. Bei Startproblemen oder Fehlern zuerst Ursache, Versorgung und Verkabelung prüfen.",
    "Geräteinformationen\nVersion und Erstellungszeit kennzeichnen die installierte Firmware. Freier interner Speicher und PSRAM helfen bei der Diagnose. Adresse zeigt die aktuelle Verbindung.\n\nEigenes WLAN\nDie hier angezeigten Zugangsdaten gehören zum Geräte-WLAN. Sie sind für die direkte Verbindung gedacht und sollten nicht in öffentlichen Screenshots erscheinen.\n\nUhr und Temperatur\nDie Uhrzeile nennt ihre Quelle, zum Beispiel Uhrenmodul oder Zeitserver. Eine dort angehängte Modultemperatur stammt vom Uhrenmodul, nicht vom Raumfühler. Zeitpläne brauchen eine gültige Uhrzeit; lokale Heizautomatik arbeitet mit Laufzeitmessung und braucht keine Wanduhr.\n\nDiagnose und Updates\nWeitere Einstellungen, Mitschnitte und Diagnose-Download liegen auf der Webseite. Firmware nur bei geeignetem Heizungszustand aktualisieren. Ein Update oder Neustart ersetzt keinen kontrollierten Heizungsstopp.",
};
static void hilfe_geloescht_cb(lv_event_t *e) {
    if (lv_event_get_target(e) == s_hilfe_overlay) s_hilfe_overlay = s_hilfe_scroll = NULL;
}
static void hilfe_ereignis_cb(lv_event_t *e) {
    if (lv_event_get_code(e) == LV_EVENT_CLICKED || lv_event_get_code(e) == LV_EVENT_GESTURE) {
        lv_event_stop_bubbling(e);
        lv_event_stop_processing(e);
    }
}
static void hilfe_schliessen(void) {
    if (!s_hilfe_overlay) return;
    lv_obj_delete(s_hilfe_overlay); // DELETE gibt auch alle Sprachlabel-Slots frei.
    s_hilfe_overlay = s_hilfe_scroll = NULL;
}
static void hilfe_schliessen_cb(lv_event_t *e) { (void)e; hilfe_schliessen(); }
static void hilfe_oeffnen(hilfe_kontext_t kontext) {
    if (kontext < 0 || kontext >= HILFE_ANZAHL) return;
    if (s_hilfe_overlay) return; // Wiederholtes Tippen baut keine zweite Kopie auf.
    s_hilfe_overlay = lv_obj_create(lv_layer_top());
    lv_obj_set_size(s_hilfe_overlay, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(s_hilfe_overlay, 0, 0);
    lv_obj_add_flag(s_hilfe_overlay, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(s_hilfe_overlay, LV_OBJ_FLAG_EVENT_BUBBLE | LV_OBJ_FLAG_GESTURE_BUBBLE);
    lv_obj_add_event_cb(s_hilfe_overlay, hilfe_geloescht_cb, LV_EVENT_DELETE, NULL);
    lv_obj_add_event_cb(s_hilfe_overlay, hilfe_ereignis_cb, LV_EVENT_ALL, NULL);
    lv_obj_set_style_pad_all(s_hilfe_overlay, 16, 0);
    lv_obj_set_style_border_width(s_hilfe_overlay, 0, 0);
    lv_obj_set_style_radius(s_hilfe_overlay, 0, 0);
    lv_obj_set_style_bg_color(s_hilfe_overlay, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(s_hilfe_overlay, LV_OPA_60, 0);
    lv_obj_clear_flag(s_hilfe_overlay, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *dialog = lv_obj_create(s_hilfe_overlay);
    lv_obj_set_size(dialog, LV_PCT(100), LV_PCT(100));
    lv_obj_center(dialog);
    lv_obj_set_style_bg_color(dialog, COL_CARD, 0);
    lv_obj_set_style_text_color(dialog, COL_TEXT, 0);
    lv_obj_set_style_text_font(dialog, &font_de_20, 0);
    lv_obj_set_style_pad_all(dialog, 12, 0);
    lv_obj_set_style_pad_row(dialog, 10, 0);
    lv_obj_set_flex_flow(dialog, LV_FLEX_FLOW_COLUMN);
    lv_obj_clear_flag(dialog, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *titel = lv_label_create(dialog);
    lv_label_set_text(titel, s_hilfe_titel[kontext]);
    lv_obj_set_width(titel, LV_PCT(100));
    lv_obj_set_style_text_font(titel, &font_de_28, 0);
    lv_label_set_long_mode(titel, LV_LABEL_LONG_WRAP);
    s_hilfe_scroll = lv_obj_create(dialog);
    lv_obj_set_width(s_hilfe_scroll, LV_PCT(100));
    lv_obj_set_height(s_hilfe_scroll, 1);
    lv_obj_set_flex_grow(s_hilfe_scroll, 1);
    lv_obj_set_style_pad_all(s_hilfe_scroll, 6, 0);
    lv_obj_set_style_bg_opa(s_hilfe_scroll, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_hilfe_scroll, 0, 0);
    lv_obj_set_scroll_dir(s_hilfe_scroll, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(s_hilfe_scroll, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_t *text = lv_label_create(s_hilfe_scroll);
    lv_obj_set_style_text_color(text, COL_TEXT, 0);
    lv_obj_set_width(text, LV_PCT(100));
    lv_label_set_long_mode(text, LV_LABEL_LONG_WRAP);
    lv_label_set_text(text, s_hilfe_texte[kontext]);
    lv_obj_t *close = lv_button_create(dialog);
    lv_obj_set_size(close, LV_PCT(100), 42);
    lv_obj_set_style_bg_color(close, lv_color_hex(0x27365F), 0);
    lv_obj_add_event_cb(close, hilfe_schliessen_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *cl = lv_label_create(close);
    lv_label_set_text(cl, "Schließen");
    lv_obj_center(cl);
}
static void hilfe_auf_cb(lv_event_t *e) {
    hilfe_oeffnen((hilfe_kontext_t)(intptr_t)lv_event_get_user_data(e));
}
static lv_obj_t *hilfe_knopf(lv_obj_t *parent, hilfe_kontext_t kontext) {
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, 40, 32);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x27365F), 0);
    lv_obj_set_style_radius(b, 10, 0);
    lv_obj_add_event_cb(b, hilfe_auf_cb, LV_EVENT_CLICKED, (void *)(intptr_t)kontext);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, "?");
    lv_obj_set_style_text_font(l, &font_de_20, 0);
    lv_obj_center(l);
    return b;
}
// Gleiche Platzierung auf allen Seiten: Fragezeichen direkt neben DE/EN.
static lv_obj_t *seiten_kopf(lv_obj_t *parent, const char *text, hilfe_kontext_t kontext) {
    lv_obj_t *kopf = lv_obj_create(parent);
    lv_obj_remove_style_all(kopf);
    lv_obj_set_size(kopf, LV_PCT(100), 36);
    lv_obj_set_flex_flow(kopf, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(kopf, 8, 0);
    lv_obj_set_flex_align(kopf, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *titel = lv_label_create(kopf);
    lv_label_set_text(titel, text);
    lv_obj_set_style_text_font(titel, &font_de_28, 0);
    lv_obj_set_style_text_color(titel, COL_TEXT, 0);
    lv_obj_set_flex_grow(titel, 1);
    hilfe_knopf(kopf, kontext);
    language_button(kopf);
    return titel;
}

// --- Einstellungsseite -----------------------------------------------

// Auswahlknopf als gewaehlt/ungewaehlt zeichnen (Akzent + weisser Rand).
static void knopf_markieren(lv_obj_t *b, bool aktiv) {
    lv_obj_set_style_bg_color(b, aktiv ? COL_ACCENT : lv_color_hex(0x27365F), 0);
    lv_obj_set_style_bg_opa(b, aktiv ? LV_OPA_COVER : LV_OPA_60, 0);
    lv_obj_set_style_border_width(b, aktiv ? 2 : 0, 0);
    lv_obj_set_style_border_color(b, lv_color_white(), 0);
}

// Schaltet reihum auf den naechsten gemeldeten Fuehler. Nach dem letzten
// kommt "keiner festgelegt" — damit laesst sich die Auswahl auch am Display
// zuruecksetzen, ohne die Weboberflaeche zu bemuehen.
static void regelfuehler_cb(lv_event_t *e) {
    (void)e;
    raumtemp_fuehler_t f[RAUMTEMP_FUEHLER_MAX];
    const size_t n = raumtemp_fuehler_liste(f, RAUMTEMP_FUEHLER_MAX);
    if (!n) return;

    int aktuell = -1;
    for (size_t i = 0; i < n; i++) if (f[i].regelt) aktuell = (int)i;

    if (aktuell < 0)                    raumtemp_regelfuehler_setzen(f[0].id);
    else if (aktuell + 1 < (int)n)      raumtemp_regelfuehler_setzen(f[aktuell + 1].id);
    else                                raumtemp_regelfuehler_setzen(NULL);
}

// Gewaehlte Betriebs- und Verbindungsart hervorheben.
static void setup_auffrischen(void) {
    settings_t cfg = settings_get();
    for (int i = 0; i < NET_MODE_ANZAHL; i++)
        knopf_markieren(s_modus_knopf[i], i == (int)cfg.net_mode);
    for (int i = 0; i < 2; i++)
        knopf_markieren(s_heiz_knopf[i], i == (int)cfg.heiz_modus);
}

// Service-Seite: Grenzen und 1688-Werte auffrischen.
static void service_auffrischen(void) {
    settings_t cfg = settings_get();
    lv_label_set_text_fmt(s_lbl_pumpe_min, "%u.%u Hz",
                          cfg.pump_min_dHz / 10, cfg.pump_min_dHz % 10);
    lv_label_set_text_fmt(s_lbl_pumpe_max, "%u.%u Hz",
                          cfg.pump_max_dHz / 10, cfg.pump_max_dHz % 10);
    lv_label_set_text_fmt(s_lbl_fan_min, "%u", cfg.fan_min_rpm);
    lv_label_set_text_fmt(s_lbl_fan_max, "%u", cfg.fan_max_rpm);

    knopf_markieren(s_volt_knopf[0], cfg.voltage_dV != 240);
    knopf_markieren(s_volt_knopf[1], cfg.voltage_dV == 240);
    for (int i = 0; i < 2; i++)
        knopf_markieren(s_sn_knopf[i], (int)cfg.fan_sensor == i + 1);
    for (int i = 0; i < 6; i++)
        knopf_markieren(s_pf_knopf[i], (int)cfg.glow_power == i + 1);
}

static void modus_cb(lv_event_t *e) {
    net_mode_t m = (net_mode_t)(intptr_t)lv_event_get_user_data(e);
    settings_set_net_mode(m);
    setup_auffrischen();
}

static void heiz_modus_cb(lv_event_t *e) {
    heiz_modus_t m = (heiz_modus_t)(intptr_t)lv_event_get_user_data(e);
    settings_set_heiz_modus(m);
    setup_auffrischen();
}

// Kodierung im user_data: 0 = min runter, 1 = min hoch, 2 = max runter, 3 = max hoch
static void pumpe_cb(lv_event_t *e) {
    int was = (int)(intptr_t)lv_event_get_user_data(e);
    settings_t cfg = settings_get();
    uint8_t min = cfg.pump_min_dHz, max = cfg.pump_max_dHz;

    switch (was) {
        case 0: if (min > PUMP_DHZ_MIN_ERLAUBT) min--; break;
        case 1: if (min + 1 < max)              min++; break;
        case 2: if (max - 1 > min)              max--; break;
        case 3: if (max < PUMP_DHZ_MAX_ERLAUBT) max++; break;
    }
    if (settings_set_pump(min, max) == ESP_OK) {
        service_auffrischen();
        mqtt_discovery_neu();       // Grenzen stehen im number-Config von HA
    }
}

// Geblaese in 50er-Schritten, gleiche Kodierung wie bei der Pumpe.
static void fan_cb(lv_event_t *e) {
    int was = (int)(intptr_t)lv_event_get_user_data(e);
    settings_t cfg = settings_get();
    uint16_t min = cfg.fan_min_rpm, max = cfg.fan_max_rpm;

    switch (was) {
        case 0: if (min >= FAN_RPM_MIN_ERLAUBT + 50) min -= 50; break;
        case 1: if (min + 50 < max)                  min += 50; break;
        case 2: if (max - 50 > min)                  max -= 50; break;
        case 3: if (max + 50 <= FAN_RPM_MAX_ERLAUBT) max += 50; break;
    }
    if (settings_set_fan(min, max) == ESP_OK)
        service_auffrischen();
}

// 1688-Auswahlwerte: 0 = U-12, 1 = U-24, 2 = SN-1, 3 = SN-2, 4..9 = PF-1..6
static void heizung_cb(lv_event_t *e) {
    int was = (int)(intptr_t)lv_event_get_user_data(e);
    settings_t cfg = settings_get();
    uint8_t volt = cfg.voltage_dV, sn = cfg.fan_sensor, pf = cfg.glow_power;

    if (was <= 1)      volt = was ? 240 : 120;
    else if (was <= 3) sn   = was - 1;          // 2 -> SN-1, 3 -> SN-2
    else               pf   = was - 3;          // 4 -> PF-1 ... 9 -> PF-6
    if (settings_set_heizung(volt, sn, pf) == ESP_OK)
        service_auffrischen();
}

// Priming laeuft nur, solange die Taste gehalten wird. Zwei Schutzstufen
// gegen versehentliches Auslösen beim Blättern: Die Pumpe startet erst nach
// kurzem Halten, und jede Fingerbewegung bricht ab. Beides ist nötig - beim
// Wischen über die Seite liegt der Finger sonst mitten auf dem Knopf, und
// gepumpter Diesel landet ungezündet in der Brennkammer.
#define PRIME_HALTEN_MS     500
#define PRIME_WISCH_PX      8

static const char *PRIME_RUHE = "Nur im Stillstand möglich. Stoppt selbst nach 30 s.";

static lv_timer_t *s_prime_timer;

static void priming_abbrechen(void) {
    if (s_prime_timer) {
        lv_timer_delete(s_prime_timer);
        s_prime_timer = NULL;
    }
    controller_set_priming(false);
    lv_label_set_text(s_lbl_priming, PRIME_RUHE);
}

static void prime_ausloesen_cb(lv_timer_t *t) {
    (void)t;
    s_prime_timer = NULL;           // einmaliger Timer, LVGL raeumt ihn selbst ab
    if (controller_set_priming(true))
        lv_label_set_text(s_lbl_priming, "Pumpe fördert …");
    else if (controller_bus_state() != CTRL_BUS_OK)
        // Abgelehnt, weil unbekannt ist, was die Heizung tut — nicht, weil
        // sie laeuft. Der Unterschied entscheidet, wo man suchen muss.
        lv_label_set_text(s_lbl_priming, "Geht nicht: keine Antwort der Heizung.");
    else
        lv_label_set_text(s_lbl_priming, "Geht nicht: Heizung läuft. Erst stoppen.");
}

static void priming_cb(lv_event_t *e) {
    switch (lv_event_get_code(e)) {
        case LV_EVENT_PRESSED:
            if (!s_prime_timer) {
                s_prime_timer = lv_timer_create(prime_ausloesen_cb, PRIME_HALTEN_MS, NULL);
                if (s_prime_timer) lv_timer_set_repeat_count(s_prime_timer, 1);
            }
            lv_label_set_text(s_lbl_priming, "Halten …");
            break;

        case LV_EVENT_PRESSING: {
            // Bewegt sich der Finger, war es ein Wisch und kein Tastendruck.
            lv_point_t v;
            lv_indev_get_vect(lv_indev_active(), &v);
            if (s_prime_timer && (LV_ABS(v.x) > PRIME_WISCH_PX || LV_ABS(v.y) > PRIME_WISCH_PX))
                priming_abbrechen();
            break;
        }

        default:
            priming_abbrechen();
            break;
    }
}

static void info_auffrischen(void);
static void plan_uebersicht_auffrischen(void);
static void automatik_auffrischen(void);
static void sperre_zeigen(void);

static void seite_zeigen(int idx, bool nach_links) {
    hilfe_schliessen();
    if (idx < 0)       idx = SEITEN - 1;
    if (idx >= SEITEN) idx = 0;
    s_seite_idx = idx;

    if (s_seiten[idx] == s_screen_setup)   setup_auffrischen();
    if (s_seiten[idx] == s_screen_plan)    plan_uebersicht_auffrischen();
    if (s_seiten[idx] == s_screen_automatik) automatik_auffrischen();
    if (s_seiten[idx] == s_screen_info)    info_auffrischen();
    if (s_seiten[idx] == s_screen_service) {
        service_auffrischen();
        if (!s_service_entsperrt) sperre_zeigen();
    } else {
        // Beim Verlassen rastet die Sperre wieder ein (wie das 1688-Menue
        // am Original, das man auch jedes Mal neu aufschliesst).
        s_service_entsperrt = false;
    }

    lv_screen_load_anim(s_seiten[idx],
                        nach_links ? LV_SCR_LOAD_ANIM_MOVE_LEFT
                                   : LV_SCR_LOAD_ANIM_MOVE_RIGHT,
                        250, 0, false);
}

// Quer wischen blaettert durch die Seiten. Senkrechtes Scrollen bleibt davon
// unberuehrt (die Einstellungsseite ist laenger als der Bildschirm).
static void wisch_cb(lv_event_t *e) {
    (void)e;
    if (s_hilfe_overlay) return; // Kein Seitenwechsel hinter einer offenen Hilfe.
    lv_dir_t dir = lv_indev_get_gesture_dir(lv_indev_active());
    if (dir == LV_DIR_LEFT)       seite_zeigen(s_seite_idx + 1, true);
    else if (dir == LV_DIR_RIGHT) seite_zeigen(s_seite_idx - 1, false);
}

static void neustart_cb(lv_event_t *e) {
    (void)e;
    if (c6_update_busy()) return;
    ESP_LOGW(TAG, "Neustart ueber die Einstellungen");
    tankstand_vor_neustart_sichern();
    esp_restart();
}

// Tankdialog existiert nur beim Oeffnen; keine zweite permanente Seite.
static lv_obj_t *s_tank_overlay, *s_tank_dialog, *s_tank_menge, *s_tank_tara, *s_tank_quelle, *s_tank_kapazitaet;
static lv_obj_t *s_tank_ist, *s_tank_status;
static lv_obj_t *s_tank_add, *s_tank_set;
static int64_t s_tank_aktion_us;
static uint32_t s_tank_menge_max;

static void tank_sprache_auffrischen(void) {
    if (!s_tank_dialog) return;
    const uint32_t auswahl = lv_dropdown_get_selected(s_tank_quelle);
    lv_dropdown_set_options(s_tank_quelle, ui_tr("Manuell\nHome Assistant / MQTT\nDirektwaage (Web-Auswahl)"));
    lv_dropdown_set_selected(s_tank_quelle, auswahl);
}

static void tank_zu_cb(lv_event_t *e) {
    (void)e;
    lv_obj_delete(s_tank_overlay);
    s_tank_overlay = s_tank_dialog = s_tank_ist = s_tank_status = NULL;
    s_tank_menge = s_tank_tara = s_tank_quelle = s_tank_kapazitaet = NULL;
    s_tank_add = s_tank_set = NULL;
}
// Dialog ueber allem: Die ganze Flaeche faengt Eingaben ab, kein Start/Wischen dahinter.
static lv_obj_t *dialog_bauen(lv_obj_t **overlay) {
    lv_obj_t *o = lv_obj_create(lv_layer_top());
    lv_obj_set_size(o, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(o, 0, 0);
    lv_obj_set_style_pad_all(o, 0, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    lv_obj_set_style_radius(o, 0, 0);
    lv_obj_set_style_bg_color(o, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_40, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t *d = lv_obj_create(o);
    lv_obj_set_size(d, 740, 440);
    lv_obj_center(d);
    lv_obj_set_style_bg_color(d, COL_CARD, 0);
    lv_obj_set_style_text_font(d, &font_de_20, 0);
    lv_obj_set_style_text_color(d, COL_TEXT, 0);      // sonst dunkel auf dunkel
    lv_obj_set_flex_flow(d, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(d, 10, 0);
    *overlay = o;
    return d;
}
static lv_obj_t *tank_button(lv_obj_t *parent, const char *text, lv_event_cb_t cb, intptr_t arg) {
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_height(b, 42);
    lv_obj_set_flex_grow(b, 1);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)arg);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_center(l);
    return b;
}
static lv_obj_t *tank_reihe(lv_obj_t *parent) {
    lv_obj_t *r = lv_obj_create(parent);
    lv_obj_remove_style_all(r);
    lv_obj_set_size(r, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(r, 8, 0);
    return r;
}
static void tank_plus_cb(lv_event_t *e) { lv_spinbox_increment(lv_event_get_user_data(e)); }
static void tank_minus_cb(lv_event_t *e) { lv_spinbox_decrement(lv_event_get_user_data(e)); }
static lv_obj_t *tank_eingabe(lv_obj_t *parent, const char *titel, int max, int wert) {
    lv_obj_t *r = tank_reihe(parent), *label = lv_label_create(r);
    lv_label_set_text(label, titel);
    lv_obj_set_width(label, 270);
    lv_obj_t *spin = lv_spinbox_create(r);
    lv_spinbox_set_range(spin, 0, max);
    lv_spinbox_set_digit_format(spin, max >= 100000 ? 6 : 5, max >= 100000 ? 3 : 2);
    lv_spinbox_set_value(spin, wert);
    lv_spinbox_set_step(spin, 100);
    lv_obj_set_size(spin, 150, 45);
    lv_obj_t *minus = tank_button(r, "-", tank_minus_cb, (intptr_t)spin);
    lv_obj_t *plus = tank_button(r, "+", tank_plus_cb, (intptr_t)spin);
    lv_obj_add_event_cb(minus, tank_minus_cb, LV_EVENT_LONG_PRESSED_REPEAT, spin);
    lv_obj_add_event_cb(plus, tank_plus_cb, LV_EVENT_LONG_PRESSED_REPEAT, spin);
    return spin;
}
static void tank_aktion_cb(lv_event_t *e) {
    const intptr_t aktion = (intptr_t)lv_event_get_user_data(e);
    const int64_t now = esp_timer_get_time();
    if (s_tank_aktion_us && now - s_tank_aktion_us < 1000000) return;
    esp_err_t err;
    if (aktion == 2) {
        const tank_quelle_t quelle = (tank_quelle_t)lv_dropdown_get_selected(s_tank_quelle);
        const settings_t cfg = settings_get();
        if (quelle == TANK_QUELLE_DIREKT && !tank_waage_id_lesen(cfg.tank_waage_id, NULL)) {
            lv_label_set_text(s_tank_status, "Direktwaage auf der Webseite auswählen.");
            return;
        }
        const uint16_t tara = (uint16_t)lv_spinbox_get_value(s_tank_tara);
        const uint32_t kapazitaet = (uint32_t)lv_spinbox_get_value(s_tank_kapazitaet);
        // Die 0 im Feld heisst hier "nie eingetragen", solange kein Leergewicht
        // bestaetigt ist. Echte 0 kg lassen sich im Browser bestaetigen.
        const bool tara_ok = cfg.tank_tara_gueltig || tara > 0;
        if (quelle != TANK_QUELLE_MANUELL && !tara_ok) {
            lv_label_set_text(s_tank_status, "Erst das Leergewicht des Behälters eintragen.");
            return;
        }
        err = tankstand_quelle_waehlen(quelle, cfg.tank_waage_id, tara, tara_ok, kapazitaet);
    } else {
        const tankstand_t t = tankstand_get();
        err = tankstand_manuell(lv_spinbox_get_value(s_tank_menge) / 1000.0, aktion == 0, t.revision);
        if (err == ESP_OK) lv_spinbox_set_value(s_tank_menge, 0);
    }
    if (err == ESP_OK) s_tank_aktion_us = now;
    lv_label_set_text(s_tank_status, err == ESP_OK ? "Tankstand gespeichert." :
        "Nicht gespeichert: Quelle, Menge oder Tankstand prüfen.");
}
static void tank_auf_cb(lv_event_t *e) {
    (void)e;
    if (s_tank_dialog) return;
    const settings_t cfg = settings_get();
    s_tank_dialog = dialog_bauen(&s_tank_overlay);
    lv_obj_t *kopf = tank_reihe(s_tank_dialog);
    lv_obj_t *titel = lv_label_create(kopf);
    lv_label_set_text(titel, "Tank / Nachfüllen");
    lv_obj_set_width(titel, 470);
    tank_button(kopf, "Schließen", tank_zu_cb, 0);
    s_tank_ist = lv_label_create(s_tank_dialog);
    s_tank_menge = tank_eingabe(s_tank_dialog, "Menge (l)", (int)cfg.tank_kapazitaet_ml, 0);
    s_tank_menge_max = cfg.tank_kapazitaet_ml;
    lv_obj_t *aktionen = tank_reihe(s_tank_dialog);
    s_tank_add = tank_button(aktionen, "Nachfüllen", tank_aktion_cb, 0);
    s_tank_set = tank_button(aktionen, "Stand setzen", tank_aktion_cb, 1);
    lv_obj_t *hinweis = lv_label_create(s_tank_dialog);
    lv_obj_set_width(hinweis, LV_PCT(100));
    lv_label_set_text(hinweis, "Nachfüllen addiert. Stand setzen ersetzt den Inhalt.");
    s_tank_quelle = lv_dropdown_create(s_tank_dialog);
    lv_dropdown_set_options(s_tank_quelle, ui_tr("Manuell\nHome Assistant / MQTT\nDirektwaage (Web-Auswahl)"));
    lv_dropdown_set_selected(s_tank_quelle, settings_tankquelle(&cfg));
    s_tank_tara = tank_eingabe(s_tank_dialog, "Leergewicht (kg)", 30000, cfg.tank_tara_g);
    s_tank_kapazitaet = tank_eingabe(s_tank_dialog, "Tankgröße (l)", 100000, (int)cfg.tank_kapazitaet_ml);
    lv_spinbox_set_range(s_tank_kapazitaet, 1000, 100000);
    tank_button(tank_reihe(s_tank_dialog), "Tankkonfiguration speichern", tank_aktion_cb, 2);
    s_tank_status = lv_label_create(s_tank_dialog);
    lv_obj_set_width(s_tank_status, LV_PCT(100));
    lv_label_set_text(s_tank_status, "Unter 5 %: kein Start/Vorfüllen. Heizbetrieb läuft weiter.");
}

// --- Fuehler koppeln ---------------------------------------------------------
// Der Dialog haengt allein an der Phase der Kopplung: Er geht auch auf, wenn
// sie auf der Webseite begonnen wurde, und zu, wenn dort jemand fertig ist.
static lv_obj_t *s_kop_overlay, *s_kop_text, *s_kop_rest, *s_kop_code, *s_kop_ziffern[2];
static lv_obj_t *s_kop_antwort, *s_kop_ende;
static kopplung_t s_kop_bild;           // was gerade dasteht
static language_t s_kop_sprache;

static void kopplung_start_cb(lv_event_t *e) { (void)e; kopplung_starten(); }
static void kopplung_ende_cb(lv_event_t *e) { (void)e; kopplung_beenden(); }
static void kopplung_antwort_cb(lv_event_t *e) {
    // Es gilt der angezeigte Code, nicht ein inzwischen neuer.
    kopplung_antworten(s_kop_bild.code, (intptr_t)lv_event_get_user_data(e) == 1);
}

static void kopplung_dialog_bauen(void) {
    lv_obj_t *d = dialog_bauen(&s_kop_overlay);
    lv_obj_set_style_pad_row(d, 18, 0);
    lv_obj_set_flex_align(d, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *titel = lv_label_create(d);
    lv_label_set_text(titel, "Fühler koppeln");
    lv_obj_set_style_text_font(titel, &font_de_28, 0);

    s_kop_text = lv_label_create(d);
    lv_obj_set_width(s_kop_text, LV_PCT(100));
    lv_obj_set_style_text_align(s_kop_text, LV_TEXT_ALIGN_CENTER, 0);

    // Zwei Dreiergruppen wie auf dem Fuehler; die grosse Schrift kennt kein Leerzeichen.
    s_kop_code = lv_obj_create(d);
    lv_obj_remove_style_all(s_kop_code);
    lv_obj_set_size(s_kop_code, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_kop_code, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(s_kop_code, 28, 0);
    for (int i = 0; i < 2; i++) {
        s_kop_ziffern[i] = lv_label_create(s_kop_code);
        lv_obj_set_style_text_font(s_kop_ziffern[i], &font_de_64, 0);
        lv_obj_set_style_text_color(s_kop_ziffern[i], COL_TEXT, 0);
    }

    s_kop_rest = lv_label_create(d);
    lv_obj_set_style_text_color(s_kop_rest, COL_TEXT_DIM, 0);

    s_kop_antwort = tank_reihe(d);
    lv_obj_t *ja = tank_button(s_kop_antwort, "Code stimmt", kopplung_antwort_cb, 1);
    lv_obj_t *nein = tank_button(s_kop_antwort, "Code stimmt nicht", kopplung_antwort_cb, 0);
    lv_obj_set_height(ja, 60);
    lv_obj_set_height(nein, 60);
    lv_obj_set_style_bg_color(ja, lv_color_hex(0x1F6B45), 0);
    lv_obj_set_style_bg_color(nein, lv_color_hex(0x7A2E2E), 0);

    lv_obj_t *unten = tank_reihe(d);
    s_kop_ende = lv_obj_get_child(tank_button(unten, "Abbrechen", kopplung_ende_cb, 0), 0);
}

static void zeigen(lv_obj_t *o, bool sichtbar) {
    if (sichtbar) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

static void kopplung_dialog_auffrischen(void) {
    static const char *const TEXT[] = {
        [KOPPLUNG_AUS]       = "",
        [KOPPLUNG_SUCHT]     = "Suche Fühler. Unten muss \"Heizung: Fühler koppeln\" stehen, er muss nahe liegen.",
        [KOPPLUNG_VERBINDET] = "Verbinde mit dem Fühler ...",
        [KOPPLUNG_CODE]      = "Zeigt der Fühler denselben Code?",
        [KOPPLUNG_PRUEFT]    = "Kopplung wird abgeschlossen ...",
    };
    const kopplung_t k = kopplung_stand();
    if (k.phase == KOPPLUNG_AUS) {
        if (s_kop_overlay) lv_obj_delete(s_kop_overlay);
        s_kop_overlay = NULL;
        return;
    }
    const bool neu = !s_kop_overlay;
    if (neu) kopplung_dialog_bauen();
    // Nur Aenderungen zeichnen, der Takt laeuft zweimal je Sekunde.
    if (!neu && k.phase == s_kop_bild.phase && k.code == s_kop_bild.code &&
        k.rest_s == s_kop_bild.rest_s && s_kop_sprache == s_ui_language) return;
    s_kop_bild = k;
    s_kop_sprache = s_ui_language;

    const bool laeuft = k.phase < KOPPLUNG_FERTIG;
    if (k.phase == KOPPLUNG_FERTIG) lv_label_set_text_fmt(s_kop_text, "Gekoppelt: %s", k.name);
    else lv_label_set_text(s_kop_text, laeuft ? TEXT[k.phase] : k.text ? k.text : "");
    lv_obj_set_style_text_color(s_kop_text, k.phase == KOPPLUNG_FERTIG ? COL_OK :
                                            k.phase == KOPPLUNG_FEHLER ? COL_WARN : COL_TEXT, 0);
    if (k.phase == KOPPLUNG_CODE) {
        char ziffern[8];
        snprintf(ziffern, sizeof(ziffern), "%06u", (unsigned)(k.code % 1000000));
        ui_label_raw(s_kop_ziffern[1], ziffern + 3);
        ziffern[3] = '\0';
        ui_label_raw(s_kop_ziffern[0], ziffern);
    }
    zeigen(s_kop_code, k.phase == KOPPLUNG_CODE);
    zeigen(s_kop_antwort, k.phase == KOPPLUNG_CODE);
    zeigen(s_kop_rest, k.phase == KOPPLUNG_CODE || k.phase == KOPPLUNG_SUCHT);
    lv_label_set_text_fmt(s_kop_rest, "noch %u s", (unsigned)k.rest_s);
    lv_label_set_text(s_kop_ende, laeuft ? "Abbrechen" : "Schließen");
}

// Eine Verstellzeile: Beschriftung, Minus, Wert, Plus.
static lv_obj_t *verstell_zeile(lv_obj_t *parent, const char *titel,
                                lv_event_cb_t cb,
                                int cmd_runter, int cmd_hoch) {
    lv_obj_t *z = lv_obj_create(parent);
    lv_obj_remove_style_all(z);
    lv_obj_set_width(z, LV_PCT(100));
    lv_obj_set_height(z, 54);
    lv_obj_set_flex_flow(z, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(z, 8, 0);
    lv_obj_set_flex_align(z, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    lv_obj_t *t = lv_label_create(z);
    lv_label_set_text(t, titel);
    lv_obj_set_style_text_color(t, COL_TEXT_DIM, 0);
    lv_obj_set_width(t, 60);

    lv_obj_t *minus = lv_button_create(z);
    lv_obj_set_size(minus, 56, LV_PCT(80));
    lv_obj_set_style_bg_color(minus, lv_color_hex(0x27365F), 0);
    lv_obj_set_style_radius(minus, 10, 0);
    lv_obj_add_event_cb(minus, cb, LV_EVENT_CLICKED, (void *)(intptr_t)cmd_runter);
    lv_obj_t *ml = lv_label_create(minus);
    lv_label_set_text(ml, "-");
    lv_obj_set_style_text_font(ml, &font_de_28, 0);
    lv_obj_center(ml);

    lv_obj_t *wert = lv_label_create(z);
    lv_label_set_text(wert, "--");
    lv_obj_set_style_text_color(wert, COL_TEXT, 0);
    lv_obj_set_style_text_font(wert, &font_de_28, 0);
    lv_obj_set_width(wert, 110);
    lv_obj_set_style_text_align(wert, LV_TEXT_ALIGN_CENTER, 0);

    lv_obj_t *plus = lv_button_create(z);
    lv_obj_set_size(plus, 56, LV_PCT(80));
    lv_obj_set_style_bg_color(plus, lv_color_hex(0x27365F), 0);
    lv_obj_set_style_radius(plus, 10, 0);
    lv_obj_add_event_cb(plus, cb, LV_EVENT_CLICKED, (void *)(intptr_t)cmd_hoch);
    lv_obj_t *pl = lv_label_create(plus);
    lv_label_set_text(pl, "+");
    lv_obj_set_style_text_font(pl, &font_de_28, 0);
    lv_obj_center(pl);

    return wert;
}

static void setup_bauen(void) {
    s_screen_setup = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s_screen_setup, COL_BG, 0);
    lv_obj_set_style_bg_grad_color(s_screen_setup, lv_color_hex(0x142046), 0);
    lv_obj_set_style_bg_grad_dir(s_screen_setup, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_pad_all(s_screen_setup, 12, 0);
    lv_obj_set_flex_flow(s_screen_setup, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_screen_setup, 8, 0);
    lv_obj_set_style_text_font(s_screen_setup, &font_de_20, 0);

    seiten_kopf(s_screen_setup, "Einstellungen", HILFE_SETUP);

    // Betriebsart der Heizung — steht bewusst ganz oben, das ist die
    // Einstellung, die man im Betrieb am ehesten umschaltet.
    lv_obj_t *ht = lv_label_create(s_screen_setup);
    lv_label_set_text(ht, "Betriebsart der Heizung");
    lv_obj_set_style_text_color(ht, COL_TEXT_DIM, 0);

    lv_obj_t *heiz = lv_obj_create(s_screen_setup);
    lv_obj_remove_style_all(heiz);
    lv_obj_set_width(heiz, LV_PCT(100));
    lv_obj_set_height(heiz, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(heiz, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(heiz, 8, 0);

    for (int i = 0; i < 2; i++) {
        lv_obj_t *b = lv_button_create(heiz);
        lv_obj_set_size(b, LV_PCT(48), 52);
        lv_obj_set_style_radius(b, 12, 0);
        lv_obj_add_event_cb(b, heiz_modus_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, settings_heiz_modus_name((heiz_modus_t)i));
        lv_obj_center(l);
        s_heiz_knopf[i] = b;
    }

    // Regelfuehler — nur sichtbar, wenn ueberhaupt jemand meldet. Ein Knopf
    // schaltet reihum durch die bekannten Melder; eine Namensliste zum
    // Antippen waere auf dem Display mehr Aufwand als Nutzen, weil hier
    // ohnehin selten mehr als zwei Fuehler zusammenkommen.
    lv_obj_t *rt = lv_label_create(s_screen_setup);
    lv_label_set_text(rt, "Regelfühler");
    lv_obj_set_style_text_color(rt, COL_TEXT_DIM, 0);

    lv_obj_t *regel = tank_reihe(s_screen_setup);
    s_btn_regel = lv_button_create(regel);
    lv_obj_set_height(s_btn_regel, 52);
    lv_obj_set_flex_grow(s_btn_regel, 2);
    lv_obj_set_style_radius(s_btn_regel, 12, 0);
    lv_obj_add_event_cb(s_btn_regel, regelfuehler_cb, LV_EVENT_CLICKED, NULL);
    s_lbl_regel = lv_label_create(s_btn_regel);
    lv_label_set_text(s_lbl_regel, "—");
    lv_obj_center(s_lbl_regel);
    lv_obj_t *koppeln = tank_button(regel, "Fühler koppeln", kopplung_start_cb, 0);
    lv_obj_set_height(koppeln, 52);
    lv_obj_set_style_radius(koppeln, 12, 0);

    s_lbl_regel_hint = lv_label_create(s_screen_setup);
    lv_obj_set_style_text_color(s_lbl_regel_hint, COL_TEXT_DIM, 0);
    lv_obj_set_width(s_lbl_regel_hint, LV_PCT(100));
    lv_label_set_long_mode(s_lbl_regel_hint, LV_LABEL_LONG_WRAP);
    lv_label_set_text(s_lbl_regel_hint, "");

    // Betriebsart
    lv_obj_t *bt = lv_label_create(s_screen_setup);
    lv_label_set_text(bt, "Verbindung");
    lv_obj_set_style_text_color(bt, COL_TEXT_DIM, 0);

    // Zwei mal zwei statt vier nebeneinander: breitere Flaechen treffen sich
    // mit dem Finger besser als vier schmale Streifen.
    lv_obj_t *modi = lv_obj_create(s_screen_setup);
    lv_obj_remove_style_all(modi);
    lv_obj_set_width(modi, LV_PCT(100));
    lv_obj_set_height(modi, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(modi, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(modi, 8, 0);
    lv_obj_set_style_pad_row(modi, 8, 0);

    for (int i = 0; i < NET_MODE_ANZAHL; i++) {
        lv_obj_t *b = lv_button_create(modi);
        lv_obj_set_size(b, LV_PCT(48), 52);
        lv_obj_set_style_radius(b, 12, 0);
        lv_obj_add_event_cb(b, modus_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);

        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, settings_net_mode_name((net_mode_t)i));
        lv_obj_center(l);
        s_modus_knopf[i] = b;
    }

    // Zwei Aktionen in derselben Zeile: kein zusaetzlicher Platz auf der Seite.
    lv_obj_t *aktionen = tank_reihe(s_screen_setup);
    tank_button(aktionen, "Tank / Nachfüllen", tank_auf_cb, 0);
    lv_obj_t *neu = lv_button_create(aktionen);
    lv_obj_set_size(neu, LV_PCT(48), 44);
    lv_obj_set_style_bg_color(neu, lv_color_hex(0x7A2E2E), 0);
    lv_obj_set_style_radius(neu, 12, 0);
    lv_obj_add_event_cb(neu, neustart_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *nl = lv_label_create(neu);
    lv_label_set_text(nl, LV_SYMBOL_REFRESH "  Neu starten");
    lv_obj_set_style_text_font(nl, &font_de_20, 0);
    lv_obj_center(nl);
}

// --- Service-Seite ---------------------------------------------------
// Die Gemisch- und Heizungswerte aus dem geschuetzten Menue (PIN 1688)
// des Originaldisplays plus Priming — bewusst eine eigene Wischseite,
// damit die Einstellungsseite ohne Scrollen auskommt und man hier nur
// bewusst landet. Wie am Original liegt sie hinter der Geraete-PIN
// (settings_pin_pruefen, gemeinsamer Fehlversuchszaehler mit dem Web);
// beim Verlassen der Seite rastet die Sperre wieder ein.

static void pin_punkte_zeigen(void) {
    char txt[16];
    const size_t n = strlen(s_pin_puffer);
    for (int i = 0; i < PIN_LAENGE; i++) {
        txt[i * 2]     = (i < (int)n) ? '*' : '-';
        txt[i * 2 + 1] = ' ';
    }
    txt[PIN_LAENGE * 2 - 1] = '\0';
    lv_label_set_text(s_lbl_pin_punkte, txt);
}

static void sperre_zeigen(void) {
    s_pin_puffer[0] = '\0';
    pin_punkte_zeigen();
    const uint32_t sperre = settings_pin_sperre_s();
    if (sperre > 0)
        lv_label_set_text_fmt(s_lbl_pin_info, "Gesperrt - noch %lu s",
                              (unsigned long)sperre);
    else
        lv_label_set_text(s_lbl_pin_info, "PIN eingeben");
    lv_obj_remove_flag(s_service_sperre, LV_OBJ_FLAG_HIDDEN);
}

static void pinpad_cb(lv_event_t *e) {
    lv_obj_t *bm = lv_event_get_target(e);
    const uint32_t idx = lv_buttonmatrix_get_selected_button(bm);
    const char *txt = lv_buttonmatrix_get_button_text(bm, idx);
    if (!txt) return;

    size_t n = strlen(s_pin_puffer);
    if (!strcmp(txt, LV_SYMBOL_BACKSPACE)) {
        if (n > 0) s_pin_puffer[n - 1] = '\0';
        pin_punkte_zeigen();
        return;
    }
    if (txt[0] < '0' || txt[0] > '9' || n >= PIN_LAENGE) return;

    s_pin_puffer[n] = txt[0];
    s_pin_puffer[n + 1] = '\0';
    pin_punkte_zeigen();
    if (n + 1 < PIN_LAENGE) return;

    // Vierte Ziffer: pruefen.
    switch (settings_pin_pruefen(s_pin_puffer)) {
        case PIN_OK:
            s_service_entsperrt = true;
            lv_obj_add_flag(s_service_sperre, LV_OBJ_FLAG_HIDDEN);
            break;
        case PIN_GESPERRT:
            lv_label_set_text_fmt(s_lbl_pin_info, "Zu oft falsch - %lu s gesperrt",
                                  (unsigned long)settings_pin_sperre_s());
            break;
        default:
            lv_label_set_text(s_lbl_pin_info, "Falsche PIN");
            break;
    }
    s_pin_puffer[0] = '\0';
    pin_punkte_zeigen();
}

static void sperre_bauen(void) {
    s_service_sperre = lv_obj_create(s_screen_service);
    lv_obj_remove_style_all(s_service_sperre);
    lv_obj_set_size(s_service_sperre, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(s_service_sperre, COL_BG, 0);
    lv_obj_set_style_bg_opa(s_service_sperre, LV_OPA_COVER, 0);
    // FLOATING: haengt nicht im Flex-Fluss und scrollt nicht mit —
    // liegt also immer deckend ueber der ganzen Seite.
    lv_obj_add_flag(s_service_sperre, LV_OBJ_FLAG_FLOATING);
    lv_obj_set_pos(s_service_sperre, 0, 0);
    lv_obj_set_flex_flow(s_service_sperre, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(s_service_sperre, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(s_service_sperre, 10, 0);
    lv_obj_t *tools = lv_obj_create(s_service_sperre);
    lv_obj_remove_style_all(tools);
    lv_obj_set_size(tools, 148, 32);
    lv_obj_add_flag(tools, LV_OBJ_FLAG_FLOATING);
    lv_obj_align(tools, LV_ALIGN_TOP_RIGHT, 0, 0);
    lv_obj_set_flex_flow(tools, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(tools, 8, 0);
    hilfe_knopf(tools, HILFE_SERVICE);
    language_button(tools);


    lv_obj_t *titel = lv_label_create(s_service_sperre);
    lv_label_set_text(titel, "Service - geschützter Bereich");
    lv_obj_set_style_text_color(titel, COL_TEXT, 0);
    lv_obj_set_style_text_font(titel, &font_de_28, 0);

    s_lbl_pin_punkte = lv_label_create(s_service_sperre);
    lv_obj_set_style_text_color(s_lbl_pin_punkte, COL_TEXT, 0);
    lv_obj_set_style_text_font(s_lbl_pin_punkte, &font_de_28, 0);

    s_lbl_pin_info = lv_label_create(s_service_sperre);
    lv_obj_set_style_text_color(s_lbl_pin_info, COL_TEXT_DIM, 0);

    static const char *KARTE[] = { "1", "2", "3", "\n", "4", "5", "6", "\n",
                                   "7", "8", "9", "\n",
                                   LV_SYMBOL_BACKSPACE, "0", "" };
    lv_obj_t *bm = lv_buttonmatrix_create(s_service_sperre);
    lv_buttonmatrix_set_map(bm, KARTE);
    lv_obj_set_size(bm, 300, 250);
    lv_obj_set_style_bg_opa(bm, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(bm, 0, 0);
    lv_obj_set_style_bg_color(bm, lv_color_hex(0x27365F), LV_PART_ITEMS);
    lv_obj_set_style_text_color(bm, COL_TEXT, LV_PART_ITEMS);
    lv_obj_set_style_radius(bm, 10, LV_PART_ITEMS);
    lv_obj_add_event_cb(bm, pinpad_cb, LV_EVENT_VALUE_CHANGED, NULL);
}

// Auswahlknopf-Reihe fuer heizung_cb (Kodierung siehe dort).
static void service_knoepfe(lv_obj_t *parent, lv_obj_t **ziel,
                            const char *const *namen, int n, int code0) {
    for (int i = 0; i < n; i++) {
        lv_obj_t *b = lv_button_create(parent);
        lv_obj_set_size(b, n > 2 ? 74 : 110, 46);
        lv_obj_set_style_radius(b, 12, 0);
        lv_obj_add_event_cb(b, heizung_cb, LV_EVENT_CLICKED,
                            (void *)(intptr_t)(code0 + i));
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, namen[i]);
        lv_obj_center(l);
        ziel[i] = b;
    }
}

static void service_bauen(void) {
    s_screen_service = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s_screen_service, COL_BG, 0);
    lv_obj_set_style_bg_grad_color(s_screen_service, lv_color_hex(0x142046), 0);
    lv_obj_set_style_bg_grad_dir(s_screen_service, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_pad_all(s_screen_service, 12, 0);
    lv_obj_set_flex_flow(s_screen_service, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_screen_service, 8, 0);
    lv_obj_set_style_text_font(s_screen_service, &font_de_20, 0);

    seiten_kopf(s_screen_service, "Service", HILFE_SERVICE);

    lv_obj_t *warn = lv_label_create(s_screen_service);
    lv_label_set_text(warn,
                      "Werte des geschützten Menüs (PIN 1688) - Pumpe und Gebläse "
                      "bestimmen das Gemisch. Nur bewusst ändern!");
    lv_obj_set_style_text_color(warn, COL_WARN, 0);
    lv_obj_set_width(warn, LV_PCT(100));
    lv_label_set_long_mode(warn, LV_LABEL_LONG_WRAP);

    // Pumpe und Geblaese nebeneinander — die Seite ist quer.
    lv_obj_t *reihe = lv_obj_create(s_screen_service);
    lv_obj_remove_style_all(reihe);
    lv_obj_set_width(reihe, LV_PCT(100));
    lv_obj_set_height(reihe, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(reihe, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(reihe, 8, 0);

    lv_obj_t *pumpe = karte_neu(reihe);
    lv_obj_set_flex_grow(pumpe, 1);
    lv_obj_set_height(pumpe, 165);
    lv_obj_set_flex_flow(pumpe, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(pumpe, 4, 0);
    lv_obj_t *pk = lv_label_create(pumpe);
    lv_label_set_text(pk, "Pumpe (Hz)");
    lv_obj_set_style_text_color(pk, COL_TEXT_DIM, 0);
    s_lbl_pumpe_min = verstell_zeile(pumpe, "Min", pumpe_cb, 0, 1);
    s_lbl_pumpe_max = verstell_zeile(pumpe, "Max", pumpe_cb, 2, 3);

    lv_obj_t *fan = karte_neu(reihe);
    lv_obj_set_flex_grow(fan, 1);
    lv_obj_set_height(fan, 165);
    lv_obj_set_flex_flow(fan, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(fan, 4, 0);
    lv_obj_t *fk = lv_label_create(fan);
    lv_label_set_text(fk, "Gebläse (U/min)");
    lv_obj_set_style_text_color(fk, COL_TEXT_DIM, 0);
    s_lbl_fan_min = verstell_zeile(fan, "Min", fan_cb, 0, 1);
    s_lbl_fan_max = verstell_zeile(fan, "Max", fan_cb, 2, 3);

    // Spannung / Drehzahlsensor / Gluehkerze in einer Karte,
    // jede Gruppe in ihrer eigenen Zeile.
    lv_obj_t *hz = karte_neu(s_screen_service);
    lv_obj_set_width(hz, LV_PCT(100));
    lv_obj_set_height(hz, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(hz, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(hz, 8, 0);

    static const char *const VOLT[]  = { "U-12", "U-24" };
    static const char *const SN[]    = { "SN-1", "SN-2" };
    static const char *const PF[]    = { "PF-1", "PF-2", "PF-3", "PF-4", "PF-5", "PF-6" };
    static const char *const GRUPPE[] = { "Spannung", "Drehzahlsensor", "Glühkerze" };
    lv_obj_t **ziele[]  = { s_volt_knopf, s_sn_knopf, s_pf_knopf };
    const char *const *namen[] = { VOLT, SN, PF };
    const int anzahl[]  = { 2, 2, 6 };
    const int code0[]   = { 0, 2, 4 };

    for (int g = 0; g < 3; g++) {
        lv_obj_t *zeile = lv_obj_create(hz);
        lv_obj_remove_style_all(zeile);
        lv_obj_set_width(zeile, LV_PCT(100));
        lv_obj_set_height(zeile, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(zeile, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(zeile, 8, 0);
        lv_obj_set_flex_align(zeile, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);

        lv_obj_t *l = lv_label_create(zeile);
        lv_label_set_text(l, GRUPPE[g]);
        lv_obj_set_style_text_color(l, COL_TEXT_DIM, 0);
        lv_obj_set_width(l, 180);
        service_knoepfe(zeile, ziele[g], namen[g], anzahl[g], code0[g]);
    }

    // Priming: Kraftstoffleitung vorfuellen. Bewusst schmal —
    // beim Blaettern liegt der Finger sonst mitten auf dem Knopf.
    lv_obj_t *prt = lv_label_create(s_screen_service);
    lv_label_set_text(prt, "Kraftstoffleitung vorfüllen (Priming)");
    lv_obj_set_style_text_color(prt, COL_TEXT_DIM, 0);

    lv_obj_t *prime = lv_button_create(s_screen_service);
    lv_obj_set_size(prime, LV_PCT(52), 46);
    lv_obj_set_style_bg_color(prime, lv_color_hex(0x6B4E1F), 0);
    lv_obj_set_style_radius(prime, 12, 0);
    lv_obj_add_event_cb(prime, priming_cb, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(prime, priming_cb, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(prime, priming_cb, LV_EVENT_RELEASED, NULL);
    lv_obj_add_event_cb(prime, priming_cb, LV_EVENT_PRESS_LOST, NULL);
    lv_obj_t *prl = lv_label_create(prime);
    lv_label_set_text(prl, "Pumpen (halten)");
    lv_obj_center(prl);

    s_lbl_priming = lv_label_create(s_screen_service);
    lv_label_set_text(s_lbl_priming, PRIME_RUHE);
    lv_obj_set_style_text_color(s_lbl_priming, COL_TEXT_DIM, 0);
    lv_obj_set_width(s_lbl_priming, LV_PCT(100));
    lv_label_set_long_mode(s_lbl_priming, LV_LABEL_LONG_WRAP);

    // Zum Schluss, damit es ueber allem liegt: die PIN-Sperre.
    sperre_bauen();
}

// --- Lokale Heizautomatik --------------------------------------------

static bool automatik_entwurf_veraltet(const settings_t *cfg) {
    return cfg->automatik_aktiv != s_auto_basis_aktiv ||
           cfg->automatik_ein_c != s_auto_basis_ein || cfg->automatik_aus_c != s_auto_basis_aus;
}

static void automatik_entwurf_laden(const settings_t *cfg) {
    s_auto_basis_aktiv = s_auto_edit_aktiv = cfg->automatik_aktiv;
    s_auto_basis_ein = s_auto_edit_ein = cfg->automatik_ein_c;
    s_auto_basis_aus = s_auto_edit_aus = cfg->automatik_aus_c;
    s_auto_edit_dirty = false;
}

static void automatik_auffrischen(void) {
    if (!s_screen_automatik) return;
    const settings_t cfg = settings_get();
    if (!s_auto_edit_dirty) automatik_entwurf_laden(&cfg);
    lv_label_set_text(s_auto_aktiv, s_auto_edit_aktiv ? "Lokale Automatik: ein" : "Lokale Automatik: aus");
    lv_obj_set_style_bg_color(lv_obj_get_parent(s_auto_aktiv),
                              s_auto_edit_aktiv ? lv_color_hex(0x2F6B3A) : lv_color_hex(0x27365F), 0);
    lv_label_set_text_fmt(s_auto_ein, "%u °C", s_auto_edit_ein);
    lv_label_set_text_fmt(s_auto_aus, "%u °C", s_auto_edit_aus);
    if (s_auto_edit_dirty) {
        lv_label_set_text(s_auto_hinweis, automatik_entwurf_veraltet(&cfg)
            ? "Einstellungen geändert - bitte verwerfen und neu bearbeiten."
            : "Nicht gespeichert - erst Sichern übernimmt die Änderungen.");
    }
    // Der Laufstatus wird unabhaengig vom ungespeicherten Entwurf angezeigt.
    const automatik_status_t status = controller_automatik_status();
    const char *text = "Automatik aus";
    switch (status.phase) {
        case AUTOMATIK_WARTE_DATEN: text = "Automatik: warte auf gültige Temperatur und Heizungsdaten"; break;
        case AUTOMATIK_BEREIT: text = "Automatik: bereit, Start an der Untergrenze"; break;
        case AUTOMATIK_HEIZT: text = "Automatik: heizt bis zur Obergrenze"; break;
        case AUTOMATIK_MIN_LAUF: text = "Automatik: Mindestlaufzeit, noch %lu s"; break;
        case AUTOMATIK_NACHLAUF: text = "Automatik: Nachlauf vollständig abwarten"; break;
        case AUTOMATIK_PAUSE: text = "Automatik: Mindestpause, noch %lu s"; break;
        case AUTOMATIK_TANK: text = "Automatik: Start wegen Tankvorrat gesperrt"; break;
        case AUTOMATIK_FEHLER: text = "Automatik: Fehler - prüfen, aus- und wieder einschalten"; break;
        case AUTOMATIK_WARTUNG: text = "Automatik: Wartung oder Vorfüllen aktiv"; break;
        case AUTOMATIK_AUS: default: break;
    }
    if (status.phase == AUTOMATIK_MIN_LAUF || status.phase == AUTOMATIK_PAUSE)
        lv_label_set_text_fmt(s_auto_status, text, (unsigned long)status.rest_s);
    else lv_label_set_text(s_auto_status, text);
}

static void automatik_aktiv_cb(lv_event_t *e) {
    (void)e;
    s_auto_edit_aktiv = !s_auto_edit_aktiv;
    s_auto_edit_dirty = true;
    automatik_auffrischen();
}

static void automatik_stellen_cb(lv_event_t *e) {
    const int code = (int)(intptr_t)lv_event_get_user_data(e);
    const int d = (code & 1) ? 1 : -1;
    const int t = (code < 2 ? s_auto_edit_ein : s_auto_edit_aus) + d;
    if (t < CTRL_SOLL_MIN || t > CTRL_SOLL_MAX ||
        (code < 2 ? t >= s_auto_edit_aus : t <= s_auto_edit_ein)) return;
    if (code < 2) s_auto_edit_ein = (uint8_t)t;
    else s_auto_edit_aus = (uint8_t)t;
    s_auto_edit_dirty = true;
    automatik_auffrischen();
}

static void automatik_sichern_cb(lv_event_t *e) {
    (void)e;
    const settings_t vorher = settings_get();
    // Z. B. manueller Stopp auf der Hauptseite oder eine zweite Websitzung:
    // Ein alter Editor darf diese bewusste Aenderung nicht still zuruecknehmen.
    if (automatik_entwurf_veraltet(&vorher)) {
        lv_label_set_text(s_auto_hinweis, "Einstellungen geändert - bitte verwerfen und neu bearbeiten.");
        return;
    }
    if (s_auto_edit_aktiv && vorher.heiz_modus != HEIZ_MODUS_THERMOSTAT) {
        lv_label_set_text(s_auto_hinweis, "Zum Aktivieren zuerst Thermostat in Einstellungen wählen.");
        return;
    }
    if (settings_set_automatik(s_auto_edit_aktiv, s_auto_edit_ein, s_auto_edit_aus) != ESP_OK) {
        lv_label_set_text(s_auto_hinweis, "Automatik konnte nicht gespeichert werden.");
        return;
    }
    const settings_t cfg = settings_get();
    automatik_entwurf_laden(&cfg);
    automatik_auffrischen();
    lv_label_set_text(s_auto_hinweis, "Automatik gespeichert.");
}

static void automatik_verwerfen_cb(lv_event_t *e) {
    (void)e;
    s_auto_edit_dirty = false;
    automatik_auffrischen();
    lv_label_set_text(s_auto_hinweis, "");
}

static lv_obj_t *automatik_knopf(lv_obj_t *parent, const char *text,
                                 lv_event_cb_t cb, int code, int breite) {
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, breite, 40);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x27365F), 0);
    lv_obj_set_style_radius(b, 10, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)(intptr_t)code);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_center(l);
    return b;
}

static lv_obj_t *automatik_zeile(lv_obj_t *parent, const char *titel, int feld) {
    lv_obj_t *z = lv_obj_create(parent);
    lv_obj_remove_style_all(z);
    lv_obj_set_size(z, LV_PCT(100), 48);
    lv_obj_set_flex_flow(z, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(z, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(z, 12, 0);
    lv_obj_t *l = lv_label_create(z);
    lv_label_set_text(l, titel);
    lv_obj_set_width(l, 300);
    lv_obj_set_style_text_color(l, COL_TEXT_DIM, 0);
    automatik_knopf(z, "-", automatik_stellen_cb, feld * 2, 52);
    lv_obj_t *wert = lv_label_create(z);
    lv_obj_set_width(wert, 100);
    lv_obj_set_style_text_font(wert, &font_de_28, 0);
    lv_obj_set_style_text_align(wert, LV_TEXT_ALIGN_CENTER, 0);
    automatik_knopf(z, "+", automatik_stellen_cb, feld * 2 + 1, 52);
    return wert;
}

static void automatik_bauen(void) {
    s_screen_automatik = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s_screen_automatik, COL_BG, 0);
    lv_obj_set_style_bg_grad_color(s_screen_automatik, lv_color_hex(0x142046), 0);
    lv_obj_set_style_bg_grad_dir(s_screen_automatik, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_pad_all(s_screen_automatik, 12, 0);
    lv_obj_set_style_text_color(s_screen_automatik, COL_TEXT, 0);
    lv_obj_set_style_text_font(s_screen_automatik, &font_de_20, 0);
    lv_obj_set_style_pad_row(s_screen_automatik, 6, 0);
    lv_obj_set_flex_flow(s_screen_automatik, LV_FLEX_FLOW_COLUMN);
    lv_obj_clear_flag(s_screen_automatik, LV_OBJ_FLAG_SCROLLABLE);

    seiten_kopf(s_screen_automatik, "Heizautomatik", HILFE_AUTOMATIK);

    s_auto_status = lv_label_create(s_screen_automatik);
    lv_obj_set_width(s_auto_status, LV_PCT(100));
    lv_obj_set_height(s_auto_status, 34);
    lv_obj_set_style_text_color(s_auto_status, COL_ACCENT, 0);
    lv_obj_set_style_text_font(s_auto_status, &font_de_14, 0);
    lv_label_set_long_mode(s_auto_status, LV_LABEL_LONG_WRAP);
    lv_obj_t *aktiv = automatik_knopf(s_screen_automatik, "", automatik_aktiv_cb, 0, 360);
    s_auto_aktiv = lv_obj_get_child(aktiv, 0);
    s_auto_ein = automatik_zeile(s_screen_automatik, "Start bei / unter", 0);
    s_auto_aus = automatik_zeile(s_screen_automatik, "Stopp bei / über", 1);

    lv_obj_t *aktionen = lv_obj_create(s_screen_automatik);
    lv_obj_remove_style_all(aktionen);
    lv_obj_set_size(aktionen, LV_PCT(100), 40);
    lv_obj_set_flex_flow(aktionen, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(aktionen, 12, 0);
    automatik_knopf(aktionen, "Sichern", automatik_sichern_cb, 0, 200);
    automatik_knopf(aktionen, "Verwerfen", automatik_verwerfen_cb, 0, 200);

    s_auto_hinweis = lv_label_create(s_screen_automatik);
    lv_obj_set_width(s_auto_hinweis, LV_PCT(100));
    lv_obj_set_height(s_auto_hinweis, 34);
    lv_obj_set_style_text_font(s_auto_hinweis, &font_de_14, 0);
    lv_obj_set_style_text_color(s_auto_hinweis, COL_ACCENT, 0);
    lv_label_set_long_mode(s_auto_hinweis, LV_LABEL_LONG_WRAP);
    lv_label_set_text(s_auto_hinweis, "");

    lv_obj_t *warn = lv_label_create(s_screen_automatik);
    lv_obj_set_width(warn, LV_PCT(100));
    lv_obj_set_style_text_font(warn, &font_de_14, 0);
    lv_obj_set_style_text_color(warn, COL_TEXT_DIM, 0);
    lv_label_set_long_mode(warn, LV_LABEL_LONG_WRAP);
    lv_label_set_text(warn, "10 min Mindestlaufzeit: Temperatur kann die obere Grenze überschreiten.");
    automatik_auffrischen();
}

// --- Zeitschaltuhr ---------------------------------------------------

static const char *EDIT_TAGE[7] = { "Mo", "Di", "Mi", "Do", "Fr", "Sa", "So" };
// Anzeigereihenfolge Mo..So -> tm_wday (So=0)
static const int EDIT_WDAY[7] = { 1, 2, 3, 4, 5, 6, 0 };

static void plan_uebersicht_auffrischen(void) {
    char buf[48];
    if (zeitplan_naechster_text_lang(buf, sizeof(buf), s_ui_language))
        lv_label_set_text_fmt(s_lbl_plan_naechster, "Nächster Schaltpunkt: %s", buf);
    else
        lv_label_set_text(s_lbl_plan_naechster,
                          zeit_gueltig() ? "Kein Eintrag aktiv"
                                         : "Uhrzeit unbekannt - es wird nicht geschaltet");

    for (int i = 0; i < ZEITPLAN_SLOTS; i++) {
        zeitplan_t z = zeitplan_get(i);
        char tage[32];
        zeitplan_tage_text_lang(z.tage, tage, sizeof(tage), s_ui_language);

        lv_label_set_text(s_lbl_plan_tage[i], tage);
        // Pfeil als LVGL-Symbol: die Schriften koennen Latin-1, aber kein
        // U+2192 — das gaebe ein leeres Kaestchen.
        lv_label_set_text_fmt(s_lbl_plan_zeit[i],
                              "%02u:%02u  " LV_SYMBOL_RIGHT "  %02u:%02u",
                              z.ein_std, z.ein_min, z.aus_std, z.aus_min);
        lv_label_set_text_fmt(s_lbl_plan_soll[i], "%u °C", z.soll_temp);

        // Inaktive Eintraege bleiben lesbar, treten aber zurueck.
        lv_obj_set_style_bg_opa(s_plan_zeile[i], z.aktiv ? LV_OPA_50 : LV_OPA_10, 0);
        lv_obj_set_style_text_color(s_lbl_plan_tage[i],
                                    z.aktiv ? COL_OK : COL_TEXT_DIM, 0);
        lv_obj_set_style_text_color(s_lbl_plan_zeit[i],
                                    z.aktiv ? COL_TEXT : COL_TEXT_DIM, 0);
    }
}

static void edit_auffrischen(void) {
    lv_label_set_text_fmt(s_edit_titel, "Zeitplan %d", s_edit_idx + 1);
    lv_label_set_text(s_edit_lbl_aktiv, s_edit.aktiv ? "aktiv" : "aus");
    lv_obj_set_style_bg_color(lv_obj_get_parent(s_edit_lbl_aktiv),
                              s_edit.aktiv ? lv_color_hex(0x2F6B3A)
                                           : lv_color_hex(0x27365F), 0);

    for (int i = 0; i < 7; i++) {
        bool an = s_edit.tage & ZEITPLAN_TAG(EDIT_WDAY[i]);
        lv_obj_set_style_bg_color(s_edit_tag_knopf[i],
                                  an ? COL_ACCENT : lv_color_hex(0x27365F), 0);
        lv_obj_set_style_text_color(lv_obj_get_child(s_edit_tag_knopf[i], 0),
                                    an ? lv_color_hex(0x071230) : COL_TEXT, 0);
    }

    lv_label_set_text_fmt(s_edit_lbl_ein, "%02u:%02u", s_edit.ein_std, s_edit.ein_min);
    lv_label_set_text_fmt(s_edit_lbl_aus, "%02u:%02u", s_edit.aus_std, s_edit.aus_min);
    lv_label_set_text_fmt(s_edit_lbl_soll, "%u °C", s_edit.soll_temp);
}

static void edit_oeffnen(int idx) {
    hilfe_schliessen();
    s_edit_idx = idx;
    s_edit = zeitplan_get(idx);
    edit_auffrischen();
    lv_screen_load_anim(s_screen_plan_edit, LV_SCR_LOAD_ANIM_MOVE_LEFT, 250, 0, false);
}

// Der Editor darf nur beim gezielten Tippen aufgehen. Beim Blaettern
// wandert der Finger sonst ueber einen der Knoepfe und LVGL meldet trotzdem
// einen Klick — die Bewegung zwischen Auflegen und Loslassen entscheidet.
#define PLAN_WISCH_PX   20

static lv_point_t s_plan_press;

static void plan_zeile_cb(lv_event_t *e) {
    const int idx = (int)(intptr_t)lv_event_get_user_data(e);
    lv_indev_t *indev = lv_indev_active();

    if (lv_event_get_code(e) == LV_EVENT_PRESSED) {
        if (indev) lv_indev_get_point(indev, &s_plan_press);
        return;
    }

    if (indev) {
        lv_point_t jetzt;
        lv_indev_get_point(indev, &jetzt);
        if (LV_ABS(jetzt.x - s_plan_press.x) > PLAN_WISCH_PX ||
            LV_ABS(jetzt.y - s_plan_press.y) > PLAN_WISCH_PX)
            return;                     // war ein Wisch, kein Tippen
    }
    edit_oeffnen(idx);
}

static void edit_zurueck_cb(lv_event_t *e) {
    (void)e;
    hilfe_schliessen();
    plan_uebersicht_auffrischen();
    lv_screen_load_anim(s_screen_plan, LV_SCR_LOAD_ANIM_MOVE_RIGHT, 250, 0, false);
}

static void edit_sichern_cb(lv_event_t *e) {
    if (zeitplan_set(s_edit_idx, &s_edit) != ESP_OK)
        ESP_LOGW(TAG, "Zeitplan %d abgelehnt", s_edit_idx + 1);
    edit_zurueck_cb(e);
}

static void edit_aktiv_cb(lv_event_t *e) {
    (void)e;
    s_edit.aktiv = !s_edit.aktiv;
    edit_auffrischen();
}

static void edit_tag_cb(lv_event_t *e) {
    int wday = EDIT_WDAY[(int)(intptr_t)lv_event_get_user_data(e)];
    s_edit.tage ^= ZEITPLAN_TAG(wday);
    edit_auffrischen();
}

// user_data: Feld * 2 + (1 = plus). Minuten gehen in 5er-Schritten, sonst
// dauert das Stellen am Touch zu lange.
enum { EF_EIN_STD, EF_EIN_MIN, EF_AUS_STD, EF_AUS_MIN, EF_SOLL };

static void edit_stellen_cb(lv_event_t *e) {
    int code = (int)(intptr_t)lv_event_get_user_data(e);
    int feld = code / 2;
    int d    = (code & 1) ? 1 : -1;

    switch (feld) {
        case EF_EIN_STD: s_edit.ein_std = (uint8_t)((s_edit.ein_std + d + 24) % 24); break;
        case EF_EIN_MIN: s_edit.ein_min = (uint8_t)((s_edit.ein_min + d * 5 + 60) % 60); break;
        case EF_AUS_STD: s_edit.aus_std = (uint8_t)((s_edit.aus_std + d + 24) % 24); break;
        case EF_AUS_MIN: s_edit.aus_min = (uint8_t)((s_edit.aus_min + d * 5 + 60) % 60); break;
        case EF_SOLL: {
            int t = s_edit.soll_temp + d;
            if (t >= CTRL_SOLL_MIN && t <= CTRL_SOLL_MAX) s_edit.soll_temp = (uint8_t)t;
            break;
        }
    }
    edit_auffrischen();
}

// Kleiner runder Stellknopf ("-" / "+").
static lv_obj_t *stellknopf(lv_obj_t *parent, const char *zeichen, int code) {
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, 44, 44);
    lv_obj_set_style_radius(b, 10, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(0x27365F), 0);
    lv_obj_add_event_cb(b, edit_stellen_cb, LV_EVENT_CLICKED, (void *)(intptr_t)code);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, zeichen);
    lv_obj_center(l);
    return b;
}

// Zeile "Beschriftung  [-] Wert [+]" — mit optionalem zweiten Wertepaar
// fuer Stunden:Minuten.
static lv_obj_t *edit_zeile(lv_obj_t *parent, const char *titel,
                            int feld_a, int feld_b) {
    lv_obj_t *zeile = lv_obj_create(parent);
    lv_obj_remove_style_all(zeile);
    lv_obj_set_size(zeile, LV_PCT(100), 52);
    lv_obj_set_flex_flow(zeile, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(zeile, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(zeile, 8, 0);

    lv_obj_t *t = lv_label_create(zeile);
    lv_label_set_text(t, titel);
    lv_obj_set_style_text_color(t, COL_TEXT_DIM, 0);
    lv_obj_set_width(t, 200);

    stellknopf(zeile, "-", feld_a * 2 + 0);

    lv_obj_t *wert = lv_label_create(zeile);
    lv_obj_set_style_text_color(wert, COL_TEXT, 0);
    lv_obj_set_style_text_font(wert, &font_de_28, 0);
    lv_obj_set_width(wert, 120);
    lv_obj_set_style_text_align(wert, LV_TEXT_ALIGN_CENTER, 0);

    stellknopf(zeile, "+", feld_a * 2 + 1);

    // Zweites Paar (Minuten) rechts daneben
    if (feld_b >= 0) {
        stellknopf(zeile, "-", feld_b * 2 + 0);
        lv_obj_t *m = lv_label_create(zeile);
        lv_label_set_text(m, "Min");
        lv_obj_set_style_text_color(m, COL_TEXT_DIM, 0);
        stellknopf(zeile, "+", feld_b * 2 + 1);
    }
    return wert;
}

static void plan_bauen(void) {
    // --- Uebersicht ---
    s_screen_plan = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s_screen_plan, COL_BG, 0);
    lv_obj_set_style_bg_grad_color(s_screen_plan, lv_color_hex(0x142046), 0);
    lv_obj_set_style_bg_grad_dir(s_screen_plan, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_pad_all(s_screen_plan, 12, 0);
    lv_obj_set_style_text_font(s_screen_plan, &font_de_20, 0);
    lv_obj_set_flex_flow(s_screen_plan, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_screen_plan, 8, 0);
    lv_obj_clear_flag(s_screen_plan, LV_OBJ_FLAG_SCROLLABLE);

    seiten_kopf(s_screen_plan, "Zeitschaltuhr", HILFE_PLAN);

    s_lbl_plan_naechster = lv_label_create(s_screen_plan);
    lv_label_set_text(s_lbl_plan_naechster, "");
    lv_obj_set_style_text_color(s_lbl_plan_naechster, COL_ACCENT, 0);

    for (int i = 0; i < ZEITPLAN_SLOTS; i++) {
        lv_obj_t *z = karte_neu(s_screen_plan);
        lv_obj_set_width(z, LV_PCT(100));
        lv_obj_set_flex_grow(z, 1);
        lv_obj_set_flex_flow(z, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(z, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        s_plan_zeile[i] = z;

        s_lbl_plan_tage[i] = lv_label_create(z);
        lv_obj_set_width(s_lbl_plan_tage[i], 190);

        s_lbl_plan_zeit[i] = lv_label_create(z);
        lv_obj_set_style_text_font(s_lbl_plan_zeit[i], &font_de_28, 0);

        s_lbl_plan_soll[i] = lv_label_create(z);
        lv_obj_set_style_text_color(s_lbl_plan_soll[i], COL_ACCENT, 0);

        // Nur dieser Knopf oeffnet den Editor — die Zeile selbst nicht mehr,
        // sonst blaettert man nicht an ihr vorbei.
        lv_obj_t *aend = lv_button_create(z);
        lv_obj_set_size(aend, 100, 40);
        lv_obj_set_style_radius(aend, 10, 0);
        lv_obj_set_style_bg_color(aend, lv_color_hex(0x27365F), 0);
        lv_obj_add_event_cb(aend, plan_zeile_cb, LV_EVENT_PRESSED, (void *)(intptr_t)i);
        lv_obj_add_event_cb(aend, plan_zeile_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *al = lv_label_create(aend);
        lv_label_set_text(al, "Ändern");
        lv_obj_center(al);
    }

    lv_obj_t *hinweis = lv_label_create(s_screen_plan);
    lv_label_set_text(hinweis, "Start ohne Aufsicht - freien Auspuff und Tankstand prüfen.");
    lv_obj_set_style_text_color(hinweis, COL_TEXT_DIM, 0);
    lv_obj_set_width(hinweis, LV_PCT(100));
    lv_label_set_long_mode(hinweis, LV_LABEL_LONG_WRAP);

    // --- Editor ---
    s_screen_plan_edit = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s_screen_plan_edit, COL_BG, 0);
    lv_obj_set_style_bg_grad_color(s_screen_plan_edit, lv_color_hex(0x142046), 0);
    lv_obj_set_style_bg_grad_dir(s_screen_plan_edit, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_pad_all(s_screen_plan_edit, 12, 0);
    lv_obj_set_style_text_font(s_screen_plan_edit, &font_de_20, 0);
    lv_obj_set_flex_flow(s_screen_plan_edit, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_screen_plan_edit, 6, 0);
    lv_obj_clear_flag(s_screen_plan_edit, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *kopf = lv_obj_create(s_screen_plan_edit);
    lv_obj_remove_style_all(kopf);
    lv_obj_set_size(kopf, LV_PCT(100), 46);
    lv_obj_set_flex_flow(kopf, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(kopf, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    s_edit_titel = lv_label_create(kopf);
    lv_obj_set_style_text_color(s_edit_titel, COL_TEXT, 0);
    lv_obj_set_style_text_font(s_edit_titel, &font_de_28, 0);
    lv_obj_set_flex_grow(s_edit_titel, 1);

    lv_obj_t *aktiv = lv_button_create(kopf);
    lv_obj_set_size(aktiv, 130, 42);
    lv_obj_set_style_radius(aktiv, 12, 0);
    lv_obj_add_event_cb(aktiv, edit_aktiv_cb, LV_EVENT_CLICKED, NULL);
    s_edit_lbl_aktiv = lv_label_create(aktiv);
    lv_obj_center(s_edit_lbl_aktiv);
    hilfe_knopf(kopf, HILFE_EDITOR);
    language_button(kopf);

    // Wochentage
    lv_obj_t *tage = lv_obj_create(s_screen_plan_edit);
    lv_obj_remove_style_all(tage);
    lv_obj_set_size(tage, LV_PCT(100), 52);
    lv_obj_set_flex_flow(tage, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(tage, 6, 0);

    for (int i = 0; i < 7; i++) {
        lv_obj_t *b = lv_button_create(tage);
        lv_obj_set_flex_grow(b, 1);
        lv_obj_set_height(b, LV_PCT(100));
        lv_obj_set_style_radius(b, 10, 0);
        lv_obj_add_event_cb(b, edit_tag_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, EDIT_TAGE[i]);
        lv_obj_center(l);
        s_edit_tag_knopf[i] = b;
    }

    s_edit_lbl_ein  = edit_zeile(s_screen_plan_edit, "Einschalten",    EF_EIN_STD, EF_EIN_MIN);
    s_edit_lbl_aus  = edit_zeile(s_screen_plan_edit, "Ausschalten",    EF_AUS_STD, EF_AUS_MIN);
    s_edit_lbl_soll = edit_zeile(s_screen_plan_edit, "Solltemperatur", EF_SOLL,    -1);

    lv_obj_t *fuss = lv_obj_create(s_screen_plan_edit);
    lv_obj_remove_style_all(fuss);
    lv_obj_set_size(fuss, LV_PCT(100), 50);
    lv_obj_set_flex_flow(fuss, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(fuss, 10, 0);

    lv_obj_t *ab = lv_button_create(fuss);
    lv_obj_set_size(ab, LV_PCT(48), LV_PCT(100));
    lv_obj_set_style_radius(ab, 12, 0);
    lv_obj_set_style_bg_color(ab, lv_color_hex(0x27365F), 0);
    lv_obj_add_event_cb(ab, edit_zurueck_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *abl = lv_label_create(ab);
    lv_label_set_text(abl, "Verwerfen");
    lv_obj_center(abl);

    lv_obj_t *si = lv_button_create(fuss);
    lv_obj_set_size(si, LV_PCT(48), LV_PCT(100));
    lv_obj_set_style_radius(si, 12, 0);
    lv_obj_set_style_bg_color(si, lv_color_hex(0x2F6B3A), 0);
    lv_obj_add_event_cb(si, edit_sichern_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *sil = lv_label_create(si);
    lv_label_set_text(sil, LV_SYMBOL_SAVE "  Sichern");
    lv_obj_center(sil);
}

// --- Info-Seite ------------------------------------------------------

// Eine Zeile "Bezeichnung: Wert" im Infoblock.
static lv_obj_t *info_zeile(lv_obj_t *parent, const char *text) {
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_color(l, COL_TEXT_DIM, 0);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    return l;
}

static void info_auffrischen(void) {
    const esp_app_desc_t *app = esp_app_get_description();
    lv_label_set_text_fmt(s_lbl_info_built, "Erstellt: %s  %s", app->date, app->time);
    // Netzadresse: im Hotspot-Betrieb die des Access Points
    char netz[80] = "kein Netz";
    esp_netif_t *nif = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
    if (!nif) nif = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
    esp_netif_ip_info_t ip;
    if (nif && esp_netif_get_ip_info(nif, &ip) == ESP_OK && ip.ip.addr)
        snprintf(netz, sizeof(netz), s_ui_language == LANG_EN ? "Address: " IPSTR : "Adresse: " IPSTR, IP2STR(&ip.ip));
    else snprintf(netz, sizeof(netz), "%s", ui_tr("kein Netz"));
    lv_label_set_text(s_lbl_info_netz, netz);

    // Zugang zum eigenen WLAN — und zwar HIER, am Geraet.
    //
    // Bis zum 10.08.2026 standen SSID und Passwort ausschliesslich auf der
    // Weboberflaeche. Das ist ein Ring: Um das Passwort zu lesen, muss man auf
    // die Seite; um auf die Seite zu kommen, braucht man das Passwort. Solange
    // die Vorgabe aus dem Quelltext gilt, faellt das niemandem auf — wer sie
    // aber in app_config.h aendert, sperrt sich in genau dem Fall aus, fuer
    // den der Rueckfall gebaut ist: Heimnetz weg, Hotspot da, Zugangsdaten
    // nur dort nachlesbar, wo man nicht hinkommt.
    const char *ap_ssid, *ap_pass;
    wifi_ap_zugang(&ap_ssid, &ap_pass);
    lv_label_set_text_fmt(s_lbl_info_ap, "%s: %s  ·  %s",
                          ui_tr(wifi_ist_hotspot() ? "Eigenes WLAN"
                                             : "Direkt (versteckt)"),
                          ap_ssid, ap_pass);

    lv_label_set_text_fmt(s_lbl_info_speicher, "Frei: %u kB intern, %u kB PSRAM",
                          (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                          (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));

    // Uhrzeit mit Herkunft — damit man am Geraet sieht, ob die
    // Zeitschaltuhr ueberhaupt eine verlaessliche Grundlage hat.
    char zeile[96];
    struct tm lokal;
    if (zeit_jetzt(&lokal)) {
        int n = snprintf(zeile, sizeof(zeile), ui_tr("Uhr: %s %02d.%02d.%04d %02d:%02d (%s)"),
                         ui_tr(zeit_wochentag_kurz(lokal.tm_wday)), lokal.tm_mday,
                         lokal.tm_mon + 1, lokal.tm_year + 1900,
                         lokal.tm_hour, lokal.tm_min, ui_tr(zeit_quelle_name(zeit_quelle())));
        float t;
        if (n > 0 && n < (int)sizeof(zeile) && zeit_rtc_temperatur(&t)) {
            int zehntel = (int)(t * 10.0f + (t >= 0 ? 0.5f : -0.5f));
            const char *vz = zehntel < 0 ? "-" : "";
            if (zehntel < 0) zehntel = -zehntel;
            snprintf(zeile + n, sizeof(zeile) - n, ui_tr(", Modul %s%d,%d °C"),
                     vz, zehntel / 10, zehntel % 10);
        }
    } else {
        snprintf(zeile, sizeof(zeile), "%s", ui_tr("Uhr: unbekannt - kein Uhrenmodul, kein Zeitserver"));
    }
    lv_label_set_text(s_lbl_info_zeit, zeile);
}

static void info_bauen(void) {
    s_screen_info = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s_screen_info, COL_BG, 0);
    lv_obj_set_style_bg_grad_color(s_screen_info, lv_color_hex(0x142046), 0);
    lv_obj_set_style_bg_grad_dir(s_screen_info, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_pad_all(s_screen_info, 12, 0);
    lv_obj_set_style_text_font(s_screen_info, &font_de_20, 0);
    lv_obj_set_flex_flow(s_screen_info, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(s_screen_info, 16, 0);
    lv_obj_clear_flag(s_screen_info, LV_OBJ_FLAG_SCROLLABLE);

    // Logo links
    lv_obj_t *bild = lv_image_create(s_screen_info);
    lv_image_set_src(bild, &logo_bastelix);
    lv_obj_set_size(bild, 300, 300);    // feste Groesse: sonst skaliert LVGL nach
    lv_image_set_inner_align(bild, LV_IMAGE_ALIGN_CENTER);
    lv_obj_set_style_radius(bild, 16, 0);
    lv_obj_set_style_clip_corner(bild, true, 0);

    // Angaben rechts
    lv_obj_t *spalte = lv_obj_create(s_screen_info);
    lv_obj_remove_style_all(spalte);
    lv_obj_set_flex_grow(spalte, 1);
    lv_obj_set_height(spalte, LV_PCT(100));
    lv_obj_set_flex_flow(spalte, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(spalte, 4, 0);
    lv_obj_clear_flag(spalte, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *marke = seiten_kopf(spalte, "Bastelix-Lab", HILFE_INFO);
    lv_obj_set_style_text_color(marke, COL_ACCENT, 0);

    lv_obj_t *was = lv_label_create(spalte);
    lv_label_set_text(was, "Dieselheizungs-Steuerung");
    lv_obj_set_style_text_color(was, COL_TEXT, 0);
    lv_obj_set_style_text_font(was, &font_de_28, 0);

    const esp_app_desc_t *app = esp_app_get_description();
    info_zeile(spalte, "");
    lv_label_set_text_fmt(info_zeile(spalte, ""), "Firmware: %s", app->version);
    s_lbl_info_built = info_zeile(spalte, "");
    lv_label_set_text_fmt(s_lbl_info_built, "Erstellt: %s  %s", app->date, app->time);
    lv_label_set_text_fmt(info_zeile(spalte, ""), "ESP-IDF: %s", app->idf_ver);
    info_zeile(spalte, "Board: Guition JC4880P443");
    info_zeile(spalte, "Chips: ESP32-P4 + ESP32-C6");

    s_lbl_info_netz     = info_zeile(spalte, "Adresse: -");
    s_lbl_info_ap       = info_zeile(spalte, "");
    s_lbl_info_speicher = info_zeile(spalte, "Frei: -");
    s_lbl_info_zeit     = info_zeile(spalte, "Uhr: -");
}

// --- Aktualisierung --------------------------------------------------

static void tick_cb(lv_timer_t *timer) {
    (void)timer;
    const settings_t ui_cfg = settings_get();
    const language_t language = ui_cfg.language;
    if (language != s_ui_language) {
        s_ui_language = language;
        language_static_refresh();
        tank_sprache_auffrischen(); // Dialog/Formular erhalten; nur Optionen neu uebersetzen.
        plan_uebersicht_auffrischen();
        edit_auffrischen(); // s_edit bleibt erhalten; kein Neuladen des Plans
        automatik_auffrischen(); // Entwurf behalten, Status und dynamische Texte uebersetzen.
        info_auffrischen();
        const uint32_t lock = settings_pin_sperre_s();
        if (lock && !s_service_entsperrt)
            lv_label_set_text_fmt(s_lbl_pin_info, "Gesperrt - noch %lu s", (unsigned long)lock);
    }
    heater_state_t s = heater_state_snapshot();
    int64_t now = esp_timer_get_time();
    bool bus_ok = (controller_bus_state() == CTRL_BUS_OK);

    lv_label_set_text(s_lbl_status, bus_ok ? bluewire_runstate_name(s.run_state) : "Keine Antwort");
    // Nicht jedes gesetzte Byte 17 ist ein Fehler: die echte Heizung meldet
    // im Betrieb 1 ("laeuft, kein Fehler"). Frueher stand der Zustand
    // deshalb ab dem Anspringen dauerhaft in Warnfarbe.
    const uint8_t fehler = bus_ok ? bluewire_fehler_code(s.error) : 0;
    lv_obj_set_style_text_color(s_lbl_status,
                                fehler ? COL_WARN : (bus_ok && s.on ? COL_OK : COL_TEXT_DIM), 0);

    // Fehlerzeile: Nummer wie am Original-Bedienteil, dahinter der Klartext.
    // Wer vor der Heizung steht, soll nicht erst nachschlagen muessen.
    if (fehler) {
        lv_label_set_text_fmt(s_lbl_fehler, "E-%02u  %s",
                              (unsigned)fehler, ui_tr(bluewire_fehler_text(s.error)));
        lv_obj_remove_flag(s_lbl_fehler, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_lbl_fehler, LV_OBJ_FLAG_HIDDEN);
    }

    // Der Sendepfad nimmt ein START nur im Stillstand an — waehrend Nachlauf
    // oder Betrieb verpufft es. Der Knopf muss das zeigen, sonst drueckt man
    // ins Leere und sucht den Fehler beim Geraet.
    if (s_btn_start) {
        if (controller_start_moeglich()) lv_obj_remove_state(s_btn_start, LV_STATE_DISABLED);
        else                             lv_obj_add_state(s_btn_start, LV_STATE_DISABLED);
    }
    if (ui_cfg.automatik_aktiv) {
        lv_obj_add_state(s_btn_soll_minus, LV_STATE_DISABLED);
        lv_obj_add_state(s_btn_soll_plus, LV_STATE_DISABLED);
    } else {
        lv_obj_remove_state(s_btn_soll_minus, LV_STATE_DISABLED);
        lv_obj_remove_state(s_btn_soll_plus, LV_STATE_DISABLED);
    }
    const tankstand_t tank = tankstand_get();
    if (!fehler && !tank.start_ok && bus_ok) {
        lv_label_set_text(s_lbl_fehler, tankstand_sperrtext(tank.sperre));
        lv_obj_remove_flag(s_lbl_fehler, LV_OBJ_FLAG_HIDDEN);
    }
    if (s_tank_ist) {
        if (tank.bekannt && tank.kapazitaet_ml >= 1000) {
            double prozent = tank.liter * 100000.0 / tank.kapazitaet_ml;
            // 4,98 % duerfen nicht als 5,0 % eine Freigabe vortaeuschen.
            if (!tank.start_ok && prozent >= 0 && prozent < 5) prozent = (uint32_t)(prozent * 10) / 10.0;
            lv_label_set_text_fmt(s_tank_ist, "Tank: %.3f l (%.1f %%)", tank.liter, prozent);
        }
        else lv_label_set_text(s_tank_ist, tankstand_sperrtext(tank.sperre));
        if (tank.kapazitaet_ml >= 1000 && s_tank_menge_max != tank.kapazitaet_ml) {
            // Nur das Eingabefeld anpassen; niemals den absoluten Vorrat fuellen.
            lv_spinbox_set_range(s_tank_menge, 0, (int32_t)tank.kapazitaet_ml);
            lv_spinbox_set_digit_format(s_tank_menge, tank.kapazitaet_ml >= 100000 ? 6 : 5,
                                        tank.kapazitaet_ml >= 100000 ? 3 : 2);
            lv_spinbox_set_value(s_tank_menge, 0);
            s_tank_menge_max = tank.kapazitaet_ml;
        }
        if (tank.waage) {
            lv_obj_add_state(s_tank_add, LV_STATE_DISABLED);
            lv_obj_add_state(s_tank_set, LV_STATE_DISABLED);
        } else {
            lv_obj_remove_state(s_tank_add, LV_STATE_DISABLED);
            lv_obj_remove_state(s_tank_set, LV_STATE_DISABLED);
        }
    }

    kopplung_dialog_auffrischen();

    // Regelfuehler auf der Einstellungsseite nachfuehren
    if (s_lbl_regel) {
        raumtemp_fuehler_t f[RAUMTEMP_FUEHLER_MAX];
        const size_t n = raumtemp_fuehler_liste(f, RAUMTEMP_FUEHLER_MAX);
        char regel[RAUMTEMP_ID_MAX];
        raumtemp_regelfuehler(regel, sizeof(regel));

        // Angezeigt wird der Name des Fuehlers, verglichen wird seine ID.
        const char *anzeige = regel;
        bool gehoert = false;
        for (size_t i = 0; i < n; i++)
            if (strcmp(f[i].id, regel) == 0) { gehoert = true; anzeige = f[i].name; }

        if (!n) {
            if (regel[0]) ui_label_raw(s_lbl_regel, anzeige);
            else lv_label_set_text(s_lbl_regel, "kein Fühler gemeldet");
            lv_obj_add_state(s_btn_regel, LV_STATE_DISABLED);
        } else {
            if (regel[0]) ui_label_raw(s_lbl_regel, anzeige);
            else lv_label_set_text(s_lbl_regel, "keiner festgelegt");
            lv_obj_remove_state(s_btn_regel, LV_STATE_DISABLED);
        }

        // Der eine Fall, den man erklaeren muss: eingestellt, aber still.
        if (regel[0] && !gehoert)
            lv_label_set_text(s_lbl_regel_hint,
                "Dieser Fühler meldet sich nicht. Solange nichts hereinkommt, "
                "regelt die Heizung nach dem eingebauten Fühler.");
        else if (n > 1)
            lv_label_set_text(s_lbl_regel_hint,
                "Es melden mehrere Fühler. Geregelt wird nur nach dem hier "
                "gewählten; Tippen schaltet weiter.");
        else
            lv_label_set_text(s_lbl_regel_hint, "");
    }

    struct tm lokal;
    if (zeit_jetzt(&lokal))
        lv_label_set_text_fmt(s_lbl_uhr, "%s %02d:%02d",
                              ui_tr(zeit_wochentag_kurz(lokal.tm_wday)),
                              lokal.tm_hour, lokal.tm_min);
    else
        lv_label_set_text(s_lbl_uhr, "--:--");

    // Im Fest-Hz-Betrieb waehlt man keine Temperatur, sondern die
    // Pumpenfrequenz. Oben steht dann, was die Heizung zurueckmeldet.
    if (s.fest_hz) {
        if (bus_ok) lv_label_set_text_fmt(s_lbl_ist, "%u.%u", s.fixed_dHz / 10, s.fixed_dHz % 10);
        else lv_label_set_text(s_lbl_ist, "--");
        // Fest-Hz ohne gueltige Temperatur ist der Notbetrieb, kein
        // gewaehlter Modus — das muss man am Geraet sehen koennen.
        if (!s.temp_gueltig) {
            lv_label_set_text(s_lbl_ist_txt, "Ohne Raumfühler - Ersatzfrequenz (Hz)");
            lv_obj_set_style_text_color(s_lbl_ist_txt, COL_WARN, 0);
        } else {
            lv_label_set_text(s_lbl_ist_txt, "Pumpe, gemeldet (Hz)");
            lv_obj_set_style_text_color(s_lbl_ist_txt, COL_TEXT_DIM, 0);
        }
        lv_label_set_text_fmt(s_lbl_soll, "Gewählt  %u.%u Hz",
                              s.soll_dHz / 10, s.soll_dHz % 10);
    } else {
        lv_label_set_text_fmt(s_lbl_ist, "%d", s.ist_temp);
        const char *source = raumtemp_stand().quelle == RAUMTEMP_QUELLE_LOKAL ? ui_tr("Sensor im Gerät") : s.temp_quelle;
        lv_label_set_text_fmt(s_lbl_ist_txt, "Ist-Temperatur - %s", source);
        lv_obj_set_style_text_color(s_lbl_ist_txt, COL_TEXT_DIM, 0);
        if (ui_cfg.automatik_aktiv)
            lv_label_set_text_fmt(s_lbl_soll, "Automatik %u-%u °C", ui_cfg.automatik_ein_c, ui_cfg.automatik_aus_c);
        else if (s.sanft_aktiv)
            lv_label_set_text_fmt(s_lbl_soll, "Soll %u °C - sanft", s.soll_temp);
        else lv_label_set_text_fmt(s_lbl_soll, "Soll  %u °C", s.soll_temp);
    }

    if (bus_ok) {
        lv_label_set_text_fmt(s_val_spannung, "%u.%u V", s.voltage_dV / 10, s.voltage_dV % 10);
        lv_label_set_text_fmt(s_val_luefter, "%u", s.fan_rpm);
        lv_label_set_text_fmt(s_val_hx, "%u °C", s.hx_temp_C);
        lv_label_set_text_fmt(s_val_pumpe, "%u.%u Hz", s.pump_dHz / 10, s.pump_dHz % 10);
        lv_label_set_text_fmt(s_val_gluehkerze, "%u.%02u A",
                              s.glow_current_cA / 100, s.glow_current_cA % 100);
    } else {
        // Historische Antwort bleibt fuer Diagnose/Controller erhalten, ist
        // aber keine aktuelle Messung. Null waere ein erfundener Messwert.
        lv_label_set_text(s_val_spannung, "--");
        lv_label_set_text(s_val_luefter, "--");
        lv_label_set_text(s_val_hx, "--");
        lv_label_set_text(s_val_pumpe, "--");
        lv_label_set_text(s_val_gluehkerze, "--");
    }

    if (s_seiten[s_seite_idx] == s_screen_automatik) automatik_auffrischen();
    if (s_seite_idx == SEITE_INFO) info_auffrischen();

    lv_label_set_text_fmt(s_lbl_fuss, "%s  %s  |  Bus %s  |  Laufzeit %llu:%02llu",
                          s.wifi_link ? LV_SYMBOL_WIFI : LV_SYMBOL_CLOSE,
                          ui_tr(s.wifi_link ? "verbunden" : "getrennt"),
                          ui_tr(bus_ok ? "OK" : "still"),
                          (unsigned long long)(now / 1000000 / 3600),
                          (unsigned long long)((now / 1000000 / 60) % 60));
    // Erst ganz am Ende: Ein teilweise haengender Tick ist kein Lebenszeichen.
    atomic_fetch_add_explicit(&s_ui_ticks, 1, memory_order_relaxed);
}

// --- Aufbau ----------------------------------------------------------

static void ui_bauen(void) {
    lv_obj_t *scr = lv_screen_active();
    s_screen_haupt = scr;
    // Erbschrift setzen, bevor irgendein Label entsteht: sonst faellt alles
    // ohne eigene Zuweisung auf LVGLs ASCII-Font zurueck (siehe font_de_14).
    lv_obj_set_style_text_font(scr, &font_de_14, 0);
    lv_obj_set_style_bg_color(scr, COL_BG, 0);
    lv_obj_set_style_bg_grad_color(scr, lv_color_hex(0x142046), 0);
    lv_obj_set_style_bg_grad_dir(scr, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_pad_all(scr, 12, 0);
    lv_obj_set_flex_flow(scr, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(scr, 10, 0);
    lv_obj_clear_flag(scr, LV_OBJ_FLAG_SCROLLABLE);

    // Kopfzeile: Titel + Betriebszustand
    lv_obj_t *kopf = lv_obj_create(scr);
    lv_obj_remove_style_all(kopf);
    lv_obj_set_size(kopf, LV_PCT(100), 34);
    lv_obj_set_flex_flow(kopf, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(kopf, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    lv_obj_t *titel = lv_label_create(kopf);
    lv_label_set_text(titel, "Dieselheizung");
    lv_obj_set_style_text_color(titel, COL_TEXT, 0);
    lv_obj_set_style_text_font(titel, &font_de_28, 0);

    // Uhrzeit mittig — Grundlage fuer die Zeitschaltuhr, deshalb sichtbar.
    s_lbl_uhr = lv_label_create(kopf);
    lv_label_set_text(s_lbl_uhr, "--:--");
    lv_obj_set_style_text_color(s_lbl_uhr, COL_TEXT_DIM, 0);
    lv_obj_set_style_text_font(s_lbl_uhr, &font_de_28, 0);

    // Betriebszustand rechts. Zu den anderen Seiten geht es per Wischen.
    s_lbl_status = lv_label_create(kopf);
    lv_label_set_text(s_lbl_status, "--");
    lv_obj_set_style_text_font(s_lbl_status, &font_de_20, 0);
    hilfe_knopf(kopf, HILFE_BETRIEB);
    language_button(kopf);

    // Mitte: grosse Ist-Temperatur links, Bedienknoepfe rechts
    // Hoehen ueber flex_grow verteilen statt fester Prozente: sonst summieren
    // sich Zeilen plus Abstaende ueber 100 % und die Knoepfe werden beschnitten.
    lv_obj_t *mitte = lv_obj_create(scr);
    lv_obj_remove_style_all(mitte);
    lv_obj_set_width(mitte, LV_PCT(100));
    lv_obj_set_flex_grow(mitte, 3);
    lv_obj_set_flex_flow(mitte, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(mitte, 10, 0);

    lv_obj_t *temp_karte = karte_neu(mitte);
    lv_obj_set_size(temp_karte, LV_PCT(48), LV_PCT(100));
    lv_obj_set_flex_flow(temp_karte, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(temp_karte, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    s_lbl_ist = lv_label_create(temp_karte);
    lv_label_set_text(s_lbl_ist, "--");
    lv_obj_set_style_text_color(s_lbl_ist, COL_TEXT, 0);
    lv_obj_set_style_text_font(s_lbl_ist, &font_de_64, 0);

    s_lbl_ist_txt = lv_label_create(temp_karte);
    lv_label_set_text(s_lbl_ist_txt, "Ist-Temperatur");
    lv_obj_set_style_text_color(s_lbl_ist_txt, COL_TEXT_DIM, 0);

    s_lbl_soll = lv_label_create(temp_karte);
    lv_label_set_text(s_lbl_soll, "Soll  -- C");
    lv_obj_set_style_text_color(s_lbl_soll, COL_ACCENT, 0);
    lv_obj_set_style_text_font(s_lbl_soll, &font_de_28, 0);

    // Bedienfeld: Start/Stopp oben, Soll-Verstellung darunter
    lv_obj_t *bedien = lv_obj_create(mitte);
    lv_obj_remove_style_all(bedien);
    lv_obj_set_flex_grow(bedien, 1);
    lv_obj_set_height(bedien, LV_PCT(100));
    lv_obj_set_flex_flow(bedien, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(bedien, 8, 0);

    lv_obj_t *reihe1 = lv_obj_create(bedien);
    lv_obj_remove_style_all(reihe1);
    lv_obj_set_width(reihe1, LV_PCT(100));
    lv_obj_set_flex_grow(reihe1, 1);
    lv_obj_set_flex_flow(reihe1, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(reihe1, 8, 0);
    s_btn_start = knopf_neu(reihe1, "Start", CTRL_CMD_START, lv_color_hex(0x2F6B3A));
    knopf_neu(reihe1, "Stopp", CTRL_CMD_STOP, lv_color_hex(0x7A2E2E));

    lv_obj_t *reihe2 = lv_obj_create(bedien);
    lv_obj_remove_style_all(reihe2);
    lv_obj_set_width(reihe2, LV_PCT(100));
    lv_obj_set_flex_grow(reihe2, 1);
    lv_obj_set_flex_flow(reihe2, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(reihe2, 8, 0);
    s_btn_soll_minus = knopf_neu(reihe2, "Soll -", CTRL_CMD_SOLL_DOWN, lv_color_hex(0x27365F));
    s_btn_soll_plus = knopf_neu(reihe2, "Soll +", CTRL_CMD_SOLL_UP, lv_color_hex(0x27365F));

    // Messwerte
    lv_obj_t *werte = lv_obj_create(scr);
    lv_obj_remove_style_all(werte);
    lv_obj_set_width(werte, LV_PCT(100));
    lv_obj_set_flex_grow(werte, 2);
    lv_obj_set_flex_flow(werte, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(werte, 8, 0);

    s_val_spannung   = kachel_neu(werte, "Spannung");
    s_val_luefter    = kachel_neu(werte, "Lüfter (rpm)");
    s_val_hx         = kachel_neu(werte, "Wärme-\ntauscher");
    s_val_pumpe      = kachel_neu(werte, "Pumpe");
    s_val_gluehkerze = kachel_neu(werte, "Glühkerze");

    // Fehlerzeile — normalerweise versteckt, damit sie nicht als leerer
    // Platzhalter herumsteht. Zwischen Messwerten und Fusszeile, weil dort
    // der Blick nach den Werten sowieso hinwandert.
    s_lbl_fehler = lv_label_create(scr);
    lv_label_set_text(s_lbl_fehler, "");
    lv_obj_set_style_text_color(s_lbl_fehler, COL_WARN, 0);
    lv_obj_set_style_text_font(s_lbl_fehler, &font_de_20, 0);
    lv_obj_add_flag(s_lbl_fehler, LV_OBJ_FLAG_HIDDEN);

    // Fusszeile
    s_lbl_fuss = lv_label_create(scr);
    lv_label_set_text(s_lbl_fuss, "");
    lv_obj_set_style_text_color(s_lbl_fuss, COL_TEXT_DIM, 0);
}

esp_err_t ui_start(void) {
    atomic_store_explicit(&s_ui_ticks, 0, memory_order_relaxed);
    s_ui_language = settings_get().language;
    const lvgl_port_cfg_t lvgl_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    ESP_RETURN_ON_ERROR(lvgl_port_init(&lvgl_cfg), TAG, "LVGL-Port");

    lvgl_port_display_cfg_t disp_cfg = {
        .io_handle     = display_io(),
        .panel_handle  = display_panel(),
        .buffer_size   = DISPLAY_H_RES * 80,
        .double_buffer = false,
        .hres          = DISPLAY_H_RES,
        .vres          = DISPLAY_V_RES,
        .monochrome    = false,
        .color_format  = LV_COLOR_FORMAT_RGB565,
        .flags = {
            .buff_dma    = false,
            .buff_spiram = true,
            .sw_rotate   = true,    // Panel haengt hochkant, Oberflaeche quer
        },
    };
    const lvgl_port_display_dsi_cfg_t dsi_cfg = {
        .flags.avoid_tearing = false,
    };

    lv_display_t *disp = lvgl_port_add_disp_dsi(&disp_cfg, &dsi_cfg);
    ESP_RETURN_ON_FALSE(disp, ESP_FAIL, TAG, "LVGL-Display anlegen fehlgeschlagen");

    esp_lcd_touch_handle_t touch = display_touch_init();
    if (touch) {
        const lvgl_port_touch_cfg_t touch_cfg = {
            .disp   = disp,
            .handle = touch,
        };
        if (lvgl_port_add_touch(&touch_cfg))
            ESP_LOGI(TAG, "Touch aktiv");
        else
            ESP_LOGE(TAG, "Touch konnte nicht an LVGL angebunden werden");
    } else {
        ESP_LOGW(TAG, "Kein Touch - Oberflaeche bleibt reine Anzeige");
    }

    // LVGL ist nicht thread-safe. Auch die Drehung gehoert unter die Sperre —
    // der Render-Task laeuft ab lvgl_port_add_disp_dsi() bereits, und ein
    // ungeschuetztes lv_display_set_rotation() blockiert den Aufrufer dauerhaft.
    if (lvgl_port_lock(0)) {
        lv_display_set_rotation(disp, LV_DISPLAY_ROTATION_90);
        ui_bauen();
        setup_bauen();
        service_bauen();
        automatik_bauen();
        plan_bauen();
        info_bauen();

        s_seiten[0] = s_screen_haupt;
        s_seiten[1] = s_screen_automatik;
        s_seiten[2] = s_screen_plan;
        s_seiten[3] = s_screen_setup;
        s_seiten[4] = s_screen_service;
        s_seiten[5] = s_screen_info;
        for (int i = 0; i < SEITEN; i++)
            lv_obj_add_event_cb(s_seiten[i], wisch_cb, LV_EVENT_GESTURE, NULL);

        lv_timer_t *ui_timer = lv_timer_create(tick_cb, 500, NULL);
        lvgl_port_unlock();
        ESP_RETURN_ON_FALSE(ui_timer, ESP_ERR_NO_MEM, TAG, "LVGL-Aktualisierungstimer fehlt");
    } else {
        ESP_LOGE(TAG, "LVGL-Sperre fuer UI-Aufbau nicht verfuegbar");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "Oberflaeche steht (%dx%d, quer)", DISPLAY_V_RES, DISPLAY_H_RES);
    return ESP_OK;
}
