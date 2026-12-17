// =====================================================================
// Raumfuehler fuer die Dieselheizung — Schritt 3: messen, melden, zeigen.
//
// Der Fuehler misst die Raumtemperatur und schickt sie der Heizung, die
// damit im Thermostatbetrieb regelt. Am Akku schlaeft er dazwischen
// (MIT_TIEFSCHLAF), am USB-Kabel kann er durchlaufen.
//
// Anschluss (siehe pins.h):
//   SHT40  VIN -> 3V3     SDA -> GPIO6
//          GND -> GND     SCL -> GPIO7
//
//   E-Paper VCC -> 3V3    DIN -> GPIO10   CS -> GPIO5   RST  -> GPIO0
//           GND -> GND    CLK -> GPIO4    DC -> GPIO1   BUSY -> GPIO20
//
// Ins Netz kommt der Fuehler ohne jede Eingabe: Die Heizung laesst ihren
// Hotspot dauerhaft laufen (im Heimnetz-Betrieb mit versteckter SSID),
// und dort meldet er sich an. Er kennt das Heimnetz gar nicht — er
// braucht es auch nicht, weil die Heizung selbst das Gateway zu Home
// Assistant ist. Einzelheiten in wlan.h.
// =====================================================================
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/i2c_master.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "nvs_flash.h"
#include "sht_sensor.h"
#include "wlan.h"
#include "heizung.h"
#include "epaper.h"
#include "anzeige.h"
#include "ble_melder.h"
#include "meldetakt.h"
#include "pins.h"

static const char *TAG = "fuehler";

// --- Schlafen oder durchlaufen ---------------------------------------
//
// Am Akku schlaeft der Fuehler zwischen zwei Meldungen; am USB-Kabel
// laeuft er durch. Beides muss gehen, und zwar ohne Umbau: Wer eine
// Aenderung pruefen will, will das Log mitlesen — und ein Geraet, das
// sich alle zwei Minuten schlafen legt, reisst dabei staendig die
// serielle Verbindung ab.
//
// Auf 0 gesetzt bleibt alles beim Dauerbetrieb von Schritt 3.
#define MIT_TIEFSCHLAF   1

// Zwei Takte, und sie haben verschiedene Gruende:
//
//   Gemessen wird oft, damit man am Tisch zuschauen kann und die Meldung
//   einen frischen Wert erwischt. Im Schlafbetrieb gibt es diesen Takt
//   nicht — dort wird einmal je Aufwachen gemessen.
//
//   Gemeldet wird selten, weil jede Meldung Funkzeit kostet. Die Heizung
//   verwirft externe Werte nach 600 s — 60 s lassen also reichlich Luft
//   fuer ausgefallene Meldungen, ohne dass sie auf ihren eigenen Fuehler
//   zurueckfaellt.
#define MESSTAKT_MS      5000
#define MELDETAKT_MS    60000

// Am Akku gibt es zwei Arten aufzuwachen, und sie kosten grundverschieden
// viel:
//
//   Kurz: messen und per BLE senden, kein WLAN. Rund eine halbe Sekunde
//   bei 20 mA — wenig.
//
//   Voll: WLAN, Meldung, Zustand holen, Display. Einige Sekunden bei
//   80 mA und mehr — das ist, was die Zelle leert.
//
// Wann voll aufgewacht wird, entscheidet meldetakt (siehe meldetakt.h):
// Empfaengt die Heizung unsere BLE-Pakete, regelt sie danach, und WLAN
// braucht es nur noch alle 15 Minuten fuer die Anzeige. Sonst meldet
// er per WLAN bei Aenderung, spaetestens nach 240 s.
//
// Der ganze Zustand des Takts ueberlebt den Tiefschlaf im RTC-Speicher.
// esp_timer beginnt nach jedem Aufwachen bei null und taugt dafuer nicht.
// Auch der Sparbetrieb steckt darin: Findet der Fuehler die Heizung
// mehrmals hintereinander nicht, schlaeft er 600 s und misst nicht kurz
// zwischendurch (Sommer, Heizung aus).
static RTC_DATA_ATTR meldetakt_t s_takt = MELDETAKT_ANFANG;

// Was die Heizung beim letzten vollen Aufwachen gesagt hat. Zwischen zwei
// WLAN-Kontakten baut der Fuehler sein Bild daraus — Soll und Zustand
// stammen dann vom letzten Kontakt, die eigene Messung ist frisch.
typedef struct {
    bool              verbunden;
    bool              regelt_uns;
    heizung_zustand_t zustand;
} kontakt_t;

static RTC_DATA_ATTR kontakt_t s_kontakt;

// --- BLE -------------------------------------------------------------------
// Jede Messung geht als verschluesseltes BLE-Paket raus, auch beim kurzen
// Aufwachen. Die Heizung regelt danach, sobald sie den Empfang bestaetigt
// hat.
#define MIT_BLE  1

static bool s_ble_gesendet;          // in diesem Wachlauf schon versucht

static void per_ble_melden(esp_err_t messung, float grad, float feuchte) {
    if (!MIT_BLE || s_ble_gesendet || messung != ESP_OK || isnan(grad)) return;
    s_ble_gesendet = true;           // auch bei Fehler nicht im selben Lauf wiederholen

    // Der Controller braucht das NVS (Funkkalibrierung), der Melder seinen
    // Schluessel und die Zaehlerreserve. Beim kurzen Aufwachen ist es hier
    // noch nicht eingerichtet; ein zweiter Aufruf spaeter schadet nicht.
    bool ok = nvs_flash_init() == ESP_OK;
    if (ok) {
        bthome_werte_t w = { .temp_ok = true, .temp_cC = (int16_t)lroundf(grad * 100.0f) };
        if (!isnan(feuchte) && feuchte >= 0.0f && feuchte <= 100.0f) {
            w.feuchte_ok = true;
            w.feuchte_cP = (uint16_t)lroundf(feuchte * 100.0f);
        }
        ok = ble_melder_senden(&w) == ESP_OK;
    }
    if (meldetakt_ble_ergebnis(&s_takt, ok))
        ESP_LOGW(TAG, "BLE-Senden scheitert %d-mal in Folge — es wird wieder per WLAN gemeldet",
                 MELDETAKT_BLE_FEHLER_MAX);
    if (!ok) return;

    // Anmeldedaten fuer die naechste WLAN-Meldung; die Heizung speichert sie
    // nur bei einer Aenderung.
    char adr[13], schluessel[33];
    if (ble_melder_anmeldedaten(adr, sizeof(adr), schluessel, sizeof(schluessel)))
        heizung_ble_anmeldung(adr, schluessel);
    memset(schluessel, 0, sizeof(schluessel));
}

// Wach- und Schlafzeit dem Takt gutschreiben, unmittelbar vor dem Schlafen.
static void zeit_gutschreiben(uint32_t schlaf_s) {
    meldetakt_gutschreiben(&s_takt, (uint64_t)(esp_timer_get_time() / 1000), schlaf_s);
}

// Notbremse. Nach dieser Zeit wird geschlafen, egal wo der Ablauf gerade
// steht. Sie ist der wichtigste Schutz des ganzen Akkubetriebs: Bleibt
// irgendetwas haengen — der Verbindungsaufbau, eine HTTP-Antwort, das
// BUSY des Panels —, dann bleibt der Fuehler sonst wach und leert die
// Zelle in ein paar Tagen, ohne dass irgendwo etwas davon steht.
//
// 45 s sind reichlich: Ein vollstaendiger Durchlauf braucht mit
// Verbindungsaufbau und vollem Bildaufbau rund 8 s.
#define WACHZEIT_MAX_MS  45000

// Nach so vielen erfolglosen Meldungen in Folge wird das Netz neu
// gesucht. Fuenf mal 60 s sind fuenf Minuten — deutlich unter den 600 s,
// nach denen die Heizung den Wert ohnehin verwirft, und lang genug, dass
// ein kurzer Aussetzer nicht gleich einen Netzwechsel ausloest.
#define FEHLMELDUNGEN_BIS_NEUSUCHE   5

// Zahl mit einer Nachkommastelle, ohne %f. Ob die kleine printf-Variante
// Fliesskomma beherrscht, haengt an einer sdkconfig-Option; steht sie
// falsch, erscheint im Log nur ein nacktes "f" und man sucht den Fehler
// beim Sensor. Diese paar Zeilen ersparen das ein fuer alle Mal.
static void zahl_text(float wert, char *puffer, size_t len) {
    if (isnan(wert)) { snprintf(puffer, len, "---"); return; }
    long zehntel = lroundf(wert * 10.0f);
    const char *vz = (zehntel < 0) ? "-" : "";
    long betrag = labs(zehntel);
    snprintf(puffer, len, "%s%ld,%ld", vz, betrag / 10, betrag % 10);
}

static i2c_master_bus_handle_t bus_anlegen(void) {
    i2c_master_bus_handle_t bus = NULL;
    const i2c_master_bus_config_t cfg = {
        .i2c_port          = I2C_NUM_0,
        .sda_io_num        = PIN_I2C_SDA,
        .scl_io_num        = PIN_I2C_SCL,
        .clk_source        = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        // Rueckfallebene fuer Sensoren ohne eigene Pull-ups. Die internen
        // sind mit ~45 kOhm recht schwach — fuer einen Teilnehmer an
        // kurzer Leitung reicht das, fuer laengere Strippen gehoeren
        // 4,7-kOhm-Widerstaende ans Board.
        .flags.enable_internal_pullup = true,
    };
    if (i2c_new_master_bus(&cfg, &bus) != ESP_OK) {
        ESP_LOGE(TAG, "I2C-Bus liess sich nicht anlegen (SDA=%d, SCL=%d)",
                 PIN_I2C_SDA, PIN_I2C_SCL);
        return NULL;
    }
    ESP_LOGI(TAG, "I2C bereit (SDA=GPIO%d, SCL=GPIO%d)", PIN_I2C_SDA, PIN_I2C_SCL);
    return bus;
}

// Wenn der Fuehler nicht antwortet, ist die Frage immer dieselbe: falsch
// verdrahtet oder defekt? Der Durchlauf ueber alle Adressen beantwortet
// sie in einer Zeile — meldet sich gar niemand, liegt es an der
// Verdrahtung; meldet sich jemand anderes, steckt ein anderer Baustein.
static void bus_absuchen(i2c_master_bus_handle_t bus) {
    ESP_LOGI(TAG, "Bus wird abgesucht ...");
    int gefunden = 0;
    for (uint8_t addr = 0x08; addr <= 0x77; addr++) {
        if (i2c_master_probe(bus, addr, 50) == ESP_OK) {
            ESP_LOGI(TAG, "  Antwort auf 0x%02X", addr);
            gefunden++;
        }
    }
    if (gefunden == 0)
        ESP_LOGW(TAG, "  niemand am Bus — SDA/SCL vertauscht, Kabel lose "
                      "oder der Sensor haengt nicht an 3V3?");
}

// Eine Meldung samt Auswertung dessen, was zurueckkommt. Ein "ok" der
// Heizung heisst nur, dass sie den Wert angenommen hat — nicht, dass sie
// danach regelt. Wer regelt, entscheidet der Mensch an Heizung oder App;
// der Fuehler stellt das nicht selbst um, macht den Unterschied aber
// sichtbar (spaeter auf dem Display, hier im Log).
// Rueckgabe true = die Heizung hat geantwortet; *a enthaelt dann ihre
// Antwort (auch ob sie unsere BLE-Pakete empfaengt).
static bool melden(float grad, float feuchte, heizung_antwort_t *antwort) {
    heizung_antwort_t a = { 0 };
    if (antwort) *antwort = a;
    if (!wlan_verbunden()) {
        ESP_LOGW(TAG, "keine Verbindung — Meldung faellt aus");
        return false;
    }

    if (heizung_melden(grad, feuchte, &a) != ESP_OK) return false;
    if (antwort) *antwort = a;

    if (!a.angenommen) {
        ESP_LOGW(TAG, "Heizung hat den Wert NICHT angenommen");
    } else if (a.regelt_uns) {
        ESP_LOGI(TAG, "gemeldet — die Heizung regelt nach uns (fuehrt %d C)", a.grad);
    } else {
        // Angenommen, aber ein anderer Melder ist als Regelfuehler
        // eingetragen. Der Fuehler stellt das NICHT selbst um: Wer regelt,
        // entscheidet der Mensch an Heizung oder App. Sichtbar machen
        // gehoert trotzdem dazu — sonst steht man vor einem Geraet, das
        // eine Temperatur zeigt, auf die die Heizung gar nicht hoert.
        ESP_LOGW(TAG, "gemeldet, aber wir regeln nicht — an der Heizung ist "
                      "ein anderer Fuehler eingestellt");
    }
    return true;
}

// ---------------------------------------------------------------------
// Anzeige
// ---------------------------------------------------------------------
// Das Panel wird erst gestartet, wenn wirklich ein neues Bild darauf
// muss. Der Start ist nicht umsonst — Reset, Initialisierung, 4 kB
// Vergleichsbild ueber SPI —, und bei unveraendertem Bild ist er ganz
// ueberfluessig.
static bool s_display_gestartet = false;
static bool s_display_fehlt     = false;

// Das zuletzt gezeigte Bild, im RTC-Speicher. Es hat zwei Aufgaben, und
// beide sparen Strom:
//
//   1. Vergleich. Ist das neue Bild gleich, wird gar nicht aufgebaut.
//      Ein Aufbau kostet Strom, und jeder Teilaufbau hinterlaesst
//      ausserdem etwas mehr Schatten.
//
//   2. Vergleichsgrundlage fuers Panel. Im Tiefschlaf verliert der
//      SSD1680 seinen Speicher — das E-Paper zeigt sein Bild aber
//      weiter. Beim Aufwachen wird dieses Bild zurueckgereicht, und der
//      naechste Wechsel darf wieder still ablaufen statt zu blinken.
//
// 4 kB von den 8 kB des RTC-Speichers. Der Rest reicht fuer die paar
// Merker, die sonst noch ueber den Schlaf muessen.
static RTC_DATA_ATTR zeichenflaeche_t s_gezeigtes_bild;
static RTC_DATA_ATTR bool             s_bild_gueltig;

static bool display_bereit(void) {
    if (s_display_gestartet) return true;
    if (s_display_fehlt)     return false;

    // Das zuletzt gezeigte Bild wandert wieder ins Panel. Es wird nicht
    // aufgebaut — es steht ja noch auf dem Papier —, sondern dient dem
    // naechsten Teilaufbau als Vergleich. Ohne diese Uebergabe muesste
    // jedes Aufwachen voll aufbauen, und der Fuehler blinkte jedes Mal.
    if (epaper_start(s_bild_gueltig ? &s_gezeigtes_bild : NULL) == ESP_OK) {
        s_display_gestartet = true;
    } else {
        // Ein fehlendes Display haelt das Geraet NICHT auf. Der Fuehler
        // ist ein Melder; die Anzeige ist die Zugabe.
        s_display_fehlt = true;
        ESP_LOGW(TAG, "kein E-Paper — es wird nur gemessen und gemeldet");
    }
    return s_display_gestartet;
}

// Holt beim vollen Aufwachen, was die Heizung fuers Bild sagt, und merkt es
// im RTC-Speicher. Was angezeigt wird, kommt aus /api/state — nie aus einer
// eigenen Annahme. Klappt die Abfrage nicht, bleibt zustand.gueltig false,
// und die Anzeige sagt das, statt einen Sollwert zu erfinden.
static void kontakt_auffrischen(void) {
    s_kontakt.verbunden = wlan_verbunden();
    memset(&s_kontakt.zustand, 0, sizeof(s_kontakt.zustand));
    if (s_kontakt.verbunden) heizung_zustand_lesen(&s_kontakt.zustand);
    // Ohne Verbindung gar nicht erst fragen: heizung_regelt_uns() faellt
    // sonst in eine Namensaufloesung, die ohne Netz erst nach ihrer Frist
    // aufgibt — und solange steht das Bild still.
    s_kontakt.regelt_uns = s_kontakt.verbunden && heizung_regelt_uns();
}

// Baut das Bild aus der eigenen Messung und dem letzten Kontakt zur
// Heizung (s_kontakt). Funkt selbst nicht — am Akku ist das WLAN zu diesem
// Zeitpunkt schon aus, denn der Bildaufbau dauert bis zu 2 s.
static void bild_auffrischen(float grad, float feuchte) {
    // Auch wenn gar kein Aufbau zustande kommt: Der Takt soll nicht jede
    // Minute erneut ein Bild versuchen, sondern erst bei der naechsten
    // Aenderung oder beim naechsten WLAN-Kontakt.
    meldetakt_bild_gezeigt(&s_takt, grad);
    if (s_display_fehlt) return;

    // Das Bild gehoert ins BSS, nicht auf den Stack: 4 kB als lokale
    // Variable reissen den Task-Stack ein, und zwar erst dann, wenn
    // gerade etwas Interessantes passiert.
    static zeichenflaeche_t bild;

    const heizung_zustand_t *z = &s_kontakt.zustand;
    const anzeige_daten_t daten = {
        .grad            = grad,
        .feuchte         = feuchte,
        .name            = heizung_anzeigename(),
        .id              = wlan_id(),
        .verbunden       = s_kontakt.verbunden,
        .regelt_uns      = s_kontakt.regelt_uns,
        .per_ble         = s_takt.ble_regelt,
        .zustand_gueltig = z->gueltig,
        .soll            = z->soll,
        .heizung_an      = z->an,
        .fest_hz         = z->fest_hz,
        .fehler          = z->fehler,
        .lauftext        = z->lauftext,
    };
    anzeige_bauen(&bild, &daten);

    if (s_bild_gueltig &&
        memcmp(bild.punkte, s_gezeigtes_bild.punkte, sizeof(bild.punkte)) == 0) {
        ESP_LOGI(TAG, "Bild unveraendert — kein Aufbau");
        return;
    }

    // Das allererste Bild nach einem Kaltstart einmal als Textgrafik ins
    // Log. Es beantwortet die Frage, die man sich vor einem leeren
    // Display als Erstes stellt: Ist gar nichts gezeichnet worden, oder
    // kommt das Gezeichnete nur nicht auf dem Papier an? Danach schweigt
    // es — auch nach jedem Aufwachen, denn dann steht das Bild schon.
    if (!s_bild_gueltig) epaper_bild_ins_log(&bild);

    if (!display_bereit()) return;
    const esp_err_t err = epaper_zeigen(&bild);
    if (err == ESP_OK) {
        // Erst merken, wenn es wirklich auf dem Papier steht. Andernfalls
        // hielte der Fuehler ein Bild fuer gezeigt, das nie ankam — und
        // baute es beim naechsten Mal nicht mehr auf, weil sich ja
        // "nichts geaendert" hat.
        memcpy(s_gezeigtes_bild.punkte, bild.punkte, sizeof(bild.punkte));
        s_bild_gueltig = true;
    } else {
        ESP_LOGW(TAG, "Bildaufbau fehlgeschlagen (%s)", esp_err_to_name(err));
    }
}

// Schlafen legen — kehrt nicht zurueck. Das Panel geht zuerst schlafen:
// wach gezogen haelt der SSD1680 mehr Strom als der schlafende Rechner
// und der Sensor zusammen, und dann waere das ganze Sparen umsonst.
static void schlafen_gehen(void) {
    epaper_schlafen();

    const uint32_t dauer = meldetakt_schlaf_s(&s_takt);
    ESP_LOGI(TAG, "schlafen fuer %lu s (wach waren %lld ms)%s",
             (unsigned long)dauer, esp_timer_get_time() / 1000,
             meldetakt_sparbetrieb(&s_takt) ? " — Sparbetrieb, Heizung nicht erreichbar" : "");

    zeit_gutschreiben(dauer);
    esp_deep_sleep((uint64_t)dauer * 1000000ULL);
}

// Die Notbremse. Sie laeuft ab dem Start mit und schickt den Fuehler
// schlafen, wo immer er gerade steht.
//
// Ohne sie haengt der Akkubetrieb an der Zuverlaessigkeit jedes
// einzelnen Schritts: wlan_start() kehrt erst mit einer IP zurueck, eine
// HTTP-Antwort kann ausbleiben, das BUSY des Panels kann haengen. Jeder
// dieser Faelle hiesse "wach bleiben, bis die Zelle leer ist" — und zwar
// stumm, denn am Akku liest niemand ein Log mit.
static void notbremse_ausloesen(void *unbenutzt) {
    (void)unbenutzt;
    ESP_LOGE(TAG, "nach %d ms immer noch wach — es wird trotzdem geschlafen",
             WACHZEIT_MAX_MS);

    // Hier wird das Panel bewusst NICHT schlafen gelegt, obwohl es Strom
    // zieht. Der Weg dorthin fuehrt ueber SPI — und wenn der Ablauf
    // haengt, haengt womoeglich genau dieser Bus. Dann bliebe die
    // Notbremse daran stehen und richtete genau den Schaden an, den sie
    // verhindern soll. Ein wach gebliebenes Panel kostet eine
    // Schlafperiode Strom; ein wach gebliebenes Geraet die ganze Zelle.
    const uint32_t dauer = meldetakt_schlaf_s(&s_takt);
    zeit_gutschreiben(dauer);
    esp_deep_sleep((uint64_t)dauer * 1000000ULL);
}

static void notbremse_spannen(void) {
    const esp_timer_create_args_t cfg = {
        .callback = notbremse_ausloesen,
        .name     = "notbremse",
        // Aus dem Timer-Task heraus, nicht aus dem Interrupt: Schlafen
        // legen darf man aus einer ISR nicht, und das Panel will vorher
        // noch ein Kommando ueber SPI bekommen.
        .dispatch_method = ESP_TIMER_TASK,
    };
    esp_timer_handle_t t;
    if (esp_timer_create(&cfg, &t) == ESP_OK)
        esp_timer_start_once(t, (uint64_t)WACHZEIT_MAX_MS * 1000);
}

void app_main(void) {
    // Kaltstart oder aus dem Schlaf? Der Unterschied entscheidet, ob
    // schon ein Bild auf dem Papier steht — und damit, ob der Fuehler
    // eines aufbauen muss, bevor er ins Netz geht.
    const bool kaltstart =
        (esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_UNDEFINED);

    if (MIT_TIEFSCHLAF) notbremse_spannen();

    i2c_master_bus_handle_t bus = bus_anlegen();
    if (!bus) {
        if (MIT_TIEFSCHLAF) schlafen_gehen();
        return;
    }

    // --- Kurzes Aufwachen: messen und gleich wieder schlafen ------------
    // Nur aus dem Schlaf und nicht im Sparbetrieb. Ein Versuch, kein
    // Wiederholen: Ein fehlender Sensor darf hier keine Sekunden kosten,
    // er faellt beim naechsten vollen Aufwachen ohnehin auf.
    bool sensor_da = false;
    if (MIT_TIEFSCHLAF && !kaltstart && !meldetakt_sparbetrieb(&s_takt)) {
        float grad = NAN, feuchte = NAN;
        esp_err_t messung = ESP_FAIL;
        if (sht_sensor_init(bus) == ESP_OK) {
            sensor_da = true;
            messung = sht_sensor_messen(&grad, &feuchte);
        } else {
            sht_sensor_vergessen();
        }
        per_ble_melden(messung, grad, feuchte);

        const bool ok = (messung == ESP_OK);
        if (!meldetakt_wlan_noetig(&s_takt, ok, grad)) {
            char t[16];
            zahl_text(grad, t, sizeof(t));
            ESP_LOGI(TAG, "kurz gemessen: %s C — %s (%lu s seit dem letzten WLAN-Kontakt)",
                     t, s_takt.ble_regelt ? "per BLE gemeldet" : "nichts zu melden",
                     (unsigned long)(s_takt.seit_wlan_ms / 1000));
            // Im BLE-Betrieb kommt das naechste volle Aufwachen erst in bis
            // zu 15 min. Die eigene Messung soll trotzdem nicht so lange
            // alt auf dem Papier stehen — Soll und Zustand stammen dann vom
            // letzten Kontakt.
            if (meldetakt_bild_noetig(&s_takt, ok, grad)) {
                nvs_flash_init();       // fuer den Namen; meist schon eingerichtet
                bild_auffrischen(grad, feuchte);
            }
            schlafen_gehen();           // kehrt nicht zurueck
        }
    }

    // NVS gehoert vor alles andere. Dort liegt der Name, den die Heizung
    // vergeben hat — und das erste Bild entsteht, bevor das WLAN startet.
    // Solange nvs_flash_init() erst in wlan_start() lief, las die Anzeige
    // aus einem noch nicht eingerichteten NVS: Sie fiel auf den Werksnamen
    // zurueck und merkte sich das auch noch als "nachgesehen". Bei
    // laufender Heizung fiel das nicht auf, weil die erste Meldung es
    // richtigstellte; bei ausgeschalteter stand dauerhaft der falsche
    // Name auf dem Papier.
    esp_err_t nvs = nvs_flash_init();
    if (nvs == ESP_ERR_NVS_NO_FREE_PAGES || nvs == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        nvs = nvs_flash_init();
    }
    if (nvs != ESP_OK)
        ESP_LOGW(TAG, "NVS nicht verfuegbar (%s) — der vergebene Name fehlt",
                 esp_err_to_name(nvs));

    ESP_LOGI(TAG, "Raumfuehler Dieselheizung — messen, melden, zeigen%s",
             kaltstart ? "" : " (aus dem Schlaf)");

    // Begrenzt, nicht endlos — und das ist am Akku keine Feinheit: Ein
    // fehlender Sensor darf das Geraet nicht wachhalten. Nach drei
    // Versuchen laeuft es weiter und zeigt "Sensor antwortet nicht"; der
    // naechste Anlauf kommt beim naechsten Aufwachen von selbst. Das ist
    // auch die bessere Auskunft: Ein Fuehler, der stumm in einer Schleife
    // haengt, sieht von aussen aus wie einer, der laeuft.
    for (int versuch = 1; versuch <= 3 && !sensor_da; versuch++) {
        if (sht_sensor_init(bus) == ESP_OK) {
            sensor_da = true;
            break;
        }
        bus_absuchen(bus);
        // Nach einem Fehlversuch ein sauberer Anfang: sonst haengt noch
        // das halb angelegte Geraet vom letzten Mal im Treiber.
        sht_sensor_vergessen();
        if (versuch < 3) vTaskDelay(pdMS_TO_TICKS(1000));
    }

    if (sensor_da) ESP_LOGI(TAG, "%s gefunden", sht_sensor_typ_name());
    else           ESP_LOGE(TAG, "kein Fuehler am Bus — es wird nichts gemeldet");

    // Das Display wird erst gestartet, wenn ein neues Bild darauf muss
    // (display_bereit). Wer im Winter feststellt, dass sein Display kaputt
    // ist, soll eine dunkle Scheibe haben und eine Heizung, die weiter
    // nach ihm regelt.

    // Beim Kaltstart kommt sofort ein Bild, VOR der Netzsuche — und das
    // ist kein Detail: wlan_start() kehrt erst zurueck, wenn eine IP
    // steht. Laeuft die Heizung gerade nicht, wartet es beliebig lange,
    // und genau dann bliebe das Display leer, waehrend man davorsteht
    // und wissen will, ob das Geraet ueberhaupt lebt.
    //
    // Nach dem Aufwachen entfaellt das: Dort steht schon ein Bild, und
    // ein zweiter Aufbau je Aufwachen waere nur Strom und ein zusaetz-
    // licher Schatten.
    if (kaltstart) {
        // Nach einem Kaltstart weiss niemand, wie lange das alte Bild
        // stand — womoeglich tagelang ohne Strom. Ein einzelner voller
        // Aufbau laesst dann Reste der alten Schrift stehen. Der
        // Reinigungslauf vorweg kostet einmalig rund 4 s.
        if (display_bereit() && epaper_reinigen() != ESP_OK)
            ESP_LOGW(TAG, "Reinigungslauf des Displays fehlgeschlagen");

        float erste_grad = NAN, erste_feuchte = NAN;
        sht_sensor_messen(&erste_grad, &erste_feuchte);
        bild_auffrischen(erste_grad, erste_feuchte);
    }

    // Am Kabel darf der Verbindungsaufbau unbegrenzt auf die Heizung
    // warten, den Scan mitloggen und die Konsole anbieten — dort sitzt
    // jemand. Am Akku sitzt niemand, und jede Sekunde Warten geht auf die
    // Zelle: Dort wird nach den beiden Netzwegen aufgegeben,
    // weitergemessen und beim naechsten Aufwachen neu versucht.
    // BLE vor dem WLAN: Das Paket ist in Bruchteilen einer Sekunde draussen,
    // und die Anmeldedaten stehen dann fuer die WLAN-Meldung bereit.
    if (MIT_TIEFSCHLAF && sensor_da && !s_ble_gesendet) {
        float g = NAN, f = NAN;
        const esp_err_t m = sht_sensor_messen(&g, &f);
        per_ble_melden(m, g, f);
    }

    const esp_err_t netz = wlan_start(!MIT_TIEFSCHLAF);
    const bool netz_da = wlan_verbunden();

    if (netz_da) {
        heizung_suchen();
    } else {
        const unsigned anlaeufe = (unsigned)s_takt.ohne_netz + 1;
        ESP_LOGW(TAG, "keine Verbindung (%s) — %u Anlauf%s in Folge ohne Netz",
                 esp_err_to_name(netz), anlaeufe, anlaeufe == 1 ? "" : "e");
    }

    // Beide Namen ins Log, und zwar in JEDER Betriebsart: Gemeldet wird
    // der Werksname, angezeigt der an der Heizung hinterlegte. Wer nur
    // einen von beiden sieht, sucht beim naechsten Umbenennen an der
    // falschen Stelle — und ob der vergebene Name aus dem NVS
    // zurueckkommt, laesst sich sonst nur am Display ablesen.
    ESP_LOGI(TAG, "meldet als \"%s\", heisst zur Anzeige \"%s\"",
             heizung_geraetename(), heizung_anzeigename());

    // --- Am Akku: einmal alles erledigen und wieder schlafen ----------
    if (MIT_TIEFSCHLAF) {
        float grad = NAN, feuchte = NAN;
        heizung_antwort_t antwort = { 0 };
        bool erreicht = false;
        const bool gemessen = (sht_sensor_messen(&grad, &feuchte) == ESP_OK);
        if (gemessen) {
            char t[16], rh[16];
            zahl_text(grad,    t,  sizeof(t));
            zahl_text(feuchte, rh, sizeof(rh));
            ESP_LOGI(TAG, "%s C   %s %%rF", t, rh);
            erreicht = melden(grad, feuchte, &antwort);
        } else {
            ESP_LOGW(TAG, "keine gueltige Messung — es wird nichts gemeldet");
        }

        // Die Antwort der Heizung entscheidet, ob ab jetzt BLE regelt. Ist
        // sie nicht erreichbar, bleibt die Betriebsart, wie sie war.
        const meldetakt_kontakt_t kontakt = {
            .netz        = netz_da,
            .erreicht    = erreicht,
            .ble_bekannt = antwort.ble_bekannt,
            .ble_empfang = antwort.ble_empfang,
            .wlan_takt_s = antwort.wlan_takt_s,
            .gemeldet    = gemessen ? grad : NAN,   // auch bei gescheiterter Meldung
        };
        if (meldetakt_kontakt(&s_takt, &kontakt)) {
            if (s_takt.ble_regelt)
                ESP_LOGI(TAG, "die Heizung empfaengt unsere BLE-Pakete — sie regelt ab "
                              "jetzt danach, WLAN nur noch alle %lu s",
                         (unsigned long)meldetakt_wlan_abstand_s(&s_takt));
            else
                ESP_LOGW(TAG, "die Heizung empfaengt unsere BLE-Pakete nicht (mehr) — "
                              "es wird wieder per WLAN gemeldet");
        } else if (erreicht && !antwort.ble_bekannt) {
            ESP_LOGI(TAG, "die Heizung kennt keinen BLE-Empfang (aeltere Firmware) — Meldung per WLAN");
        }

        // Ein einzelner WLAN-Aussetzer im BLE-Betrieb aendert am Bild nichts:
        // Die Heizung regelt weiter nach den BLE-Paketen, und "keine
        // Verbindung" fuer 15 min waere schlicht falsch.
        if (meldetakt_alter_kontakt_gilt(&s_takt))
            ESP_LOGW(TAG, "WLAN-Kontakt gescheitert — BLE regelt weiter, das Bild "
                          "behaelt den letzten Stand der Heizung");
        else
            kontakt_auffrischen();
        wlan_stoppen();                 // VOR dem Bildaufbau, der bis zu 2 s dauert
        bild_auffrischen(grad, feuchte);
        schlafen_gehen();               // kehrt nicht zurueck
    }

    ESP_LOGI(TAG, "Dauerbetrieb — gemeldet wird alle %d s", MELDETAKT_MS / 1000);

    // Die Ausreisser der ersten Sekunden interessieren niemanden, die
    // Spanne ueber die Zeit dagegen schon: sie zeigt, ob der Sensor ruhig
    // liegt oder ob jede Handbewegung ihn umwirft.
    float min_grad = NAN, max_grad = NAN;
    uint32_t messungen = 0, fehler = 0;
    uint32_t seit_meldung_ms = MELDETAKT_MS;   // gleich zu Beginn melden
    int      fehlmeldungen   = 0;

    while (1) {
        // Vorbelegt, weil sht_sensor_messen bei einem Fehler NICHTS
        // schreibt: Ein liegengebliebener Wert von vorhin waere schlimmer
        // als gar keiner — er saehe aus wie eine frische Messung.
        float grad = NAN, feuchte = NAN;
        esp_err_t err = sht_sensor_messen(&grad, &feuchte);

        if (err == ESP_OK) {
            messungen++;
            if (isnan(min_grad) || grad < min_grad) min_grad = grad;
            if (isnan(max_grad) || grad > max_grad) max_grad = grad;

            char t[16], rh[16], lo[16], hi[16];
            zahl_text(grad,     t,  sizeof(t));
            zahl_text(feuchte,  rh, sizeof(rh));
            zahl_text(min_grad, lo, sizeof(lo));
            zahl_text(max_grad, hi, sizeof(hi));

            ESP_LOGI(TAG, "%s C   %s %%rF   (Spanne %s..%s C, %lu Messungen, "
                          "%lu Fehler)", t, rh, lo, hi,
                     (unsigned long)messungen, (unsigned long)fehler);

        } else {
            fehler++;
            // Nicht jeden Aussetzer zum Drama machen: ein verworfener Wert
            // ist besser als ein falscher. Gemeldet wird er nicht — die
            // Heizung faellt lieber auf ihren eigenen Fuehler zurueck, als
            // mit einer Fantasiezahl zu regeln.
            ESP_LOGW(TAG, "Messung fehlgeschlagen (%s), %lu insgesamt",
                     esp_err_to_name(err), (unsigned long)fehler);
        }

        // Melden und Anzeigen haengen am selben Takt, aber NICHT am
        // Messerfolg. Der Unterschied ist wichtig: Bei stummem Sensor
        // wird zwar nichts gemeldet (die Heizung soll in ihren
        // Notbetrieb fallen, nicht mit einer Fantasiezahl regeln) — aber
        // das Bild muss trotzdem neu gebaut werden. Sonst stuende auf
        // dem Display weiter die letzte gute Temperatur, waehrend der
        // Fuehler laengst nichts mehr misst.
        if (seit_meldung_ms >= MELDETAKT_MS) {
            if (err == ESP_OK) {
                if (melden(grad, feuchte, NULL)) {
                    fehlmeldungen = 0;
                } else if (++fehlmeldungen >= FEHLMELDUNGEN_BIS_NEUSUCHE) {
                    // Der Fuehler haengt am Hotspot der Heizung, und der
                    // ist im Heimnetz-Betrieb versteckt: Faellt er weg
                    // (Heizung neu gestartet, Kanalwechsel des Routers,
                    // Fuehler umgestellt), findet ihn kein Wiederverbinden
                    // von selbst. Also von vorn suchen, statt still
                    // aufzuhoeren zu melden.
                    ESP_LOGW(TAG, "%d Meldungen in Folge gescheitert — "
                                  "Netz wird neu gesucht", fehlmeldungen);
                    if (wlan_zum_heizungs_ap()) heizung_adresse_vergessen();
                    fehlmeldungen = 0;
                }
            }

            kontakt_auffrischen();
            bild_auffrischen(grad, feuchte);
            seit_meldung_ms = 0;
        }

        vTaskDelay(pdMS_TO_TICKS(MESSTAKT_MS));
        seit_meldung_ms += MESSTAKT_MS;
    }
}
