// Raumfuehler mit nRF52840: messen, per Bluetooth melden, Zustand der Heizung
// empfangen und anzeigen. Kein WLAN.
//
// Reihenfolge je Minute: erst messen und senden, dann das Display. Faellt das
// Panel aus, bekommt die Heizung trotzdem jede Minute ihre Temperatur.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <zephyr/kernel.h>
#include "anzeige.h"
#include "funk.h"
#include "hardware.h"

#define TAKT_MS          60000
#define BILD_AB_CC       20             // 0,2 Grad, wie beim C3-Fuehler
#define BILD_SPAETESTENS (10 * 60 * 1000)

static zeichenflaeche_t s_bild;
static char s_werksname[FF_TEXT_MAX + 4];

// Nur im Diagnoseabbild: Fehler des Panels sind sonst am Aufbau nicht zu sehen.
static int zeigen(const zeichenflaeche_t *bild) {
    const int err = hw_zeigen(bild);
    if (IS_ENABLED(CONFIG_RAUM_DIAGNOSE) && err) printk("Display: Fehler %d\n", err);
    return err;
}

static int hinweis(const char *gross, const char *zeile, const char *fuss) {
    anzeige_hinweis(&s_bild, s_werksname, gross, zeile, fuss);
    return zeigen(&s_bild);
}

static int code_zeigen(uint32_t code) {
    char text[8];
    snprintf(text, sizeof(text), "%03u %03u", (unsigned)(code / 1000 % 1000), (unsigned)(code % 1000));
    printk("Kopplungscode %s\n", text);
    return hinweis(text, "Code vergleichen", "An der Heizung bestätigen");
}

// Kleine Schwankungen loesen kein neues Bild aus. Ein neuer Zustand, ein
// Sensorausfall oder zehn Minuten Alter schon.
static bool s_akku_schwach;
static bool s_am_akku;
static unsigned s_akku_balken = 3;

static void betriebsbild(const bthome_werte_t *w) {
    static int16_t  temp;
    static uint16_t feuchte;
    static bool     gueltig;
    static int64_t  stand = -BILD_SPAETESTENS;
    const int64_t jetzt = k_uptime_get();
    if (w->temp_ok != gueltig || jetzt - stand >= BILD_SPAETESTENS ||
        (w->temp_ok && abs(w->temp_cC - temp) >= BILD_AB_CC)) {
        gueltig = w->temp_ok;
        temp = w->temp_cC;
        feuchte = w->feuchte_cP;
        stand = jetzt;
    }

    ff_status_t s = { 0 };
    const bool frisch = funk_status(&s);
    anzeige_bauen(&s_bild, &(anzeige_daten_t){
        .grad = gueltig ? temp / 100.0f : NAN,
        .feuchte = gueltig ? feuchte / 100.0f : NAN,
        .name = s.name[0] ? s.name : s_werksname,
        .id = funk_kennung(),
        .verbunden = frisch, .regelt_uns = s.regelt, .per_ble = true, .nur_ble = true,
        .akku_schwach = s_akku_schwach, .ungekoppelt = !funk_gekoppelt(),
        .akku_zeigen = s_am_akku, .akku_balken = s_akku_balken,
        .zustand_gueltig = s.zustand_gueltig, .soll = s.soll_cC / 100.0f,
        .heizung_an = s.an, .fest_hz = s.fest_hz, .fehler = s.fehler, .lauftext = s.lauftext,
    });
    (void)zeigen(&s_bild);
}

// Liefert, ob die Akkuspannung gilt. Ohne gueltige Spannung haengt der Fuehler am USB.
static bool messen(bthome_werte_t *w) {
    const int err = hw_messen(&w->temp_cC, &w->feuchte_cP);
    if (!err) w->temp_ok = w->feuchte_ok = true;
    const bool akku_ok = hw_akku(&w->spannung_mV);
    if (IS_ENABLED(CONFIG_RAUM_DIAGNOSE)) {
        printk("Messung: SHT40 %d, Temperatur %d/100 °C, Feuchte %u/100 %%, Akku %u mV%s, gekoppelt %d\n",
               err, w->temp_cC, w->feuchte_cP, w->spannung_mV, akku_ok ? "" : " (USB)",
               funk_gekoppelt());
    }
    return akku_ok;
}

// Balken des Akkusymbols. LiFePO4 bleibt fast die ganze Ladung ueber bei rund
// 3,3 V und faellt erst am Ende: Das Symbol ist lange voll und leert sich dann
// schnell. Zurueck nach oben erst mit 30 mV Abstand, sonst zeichnet ein Wert an
// der Schwelle das Bild jede Minute neu.
static unsigned akku_balken(uint16_t mV) {
    static const uint16_t AB[] = { 3100, 3200, 3300 };
    while (s_akku_balken < 3 && mV >= AB[s_akku_balken] + 30) s_akku_balken++;
    while (s_akku_balken > 0 && mV < AB[s_akku_balken - 1]) s_akku_balken--;
    return s_akku_balken;
}

// Misst und merkt sich, ob der Akku schwach ist (mit 0,1 V Abstand zurueck).
static void messen_und_bewerten(bthome_werte_t *w) {
    s_am_akku = messen(w);
    if (s_am_akku) {
        w->spannung_ok = true;
        if (w->spannung_mV < FF_AKKU_WARN_MV) s_akku_schwach = true;
        else if (w->spannung_mV > FF_AKKU_WARN_MV + 100) s_akku_schwach = false;
        (void)akku_balken(w->spannung_mV);
    } else {
        s_akku_schwach = false;         // haengt am USB-Kabel
    }
}

// Ungekoppelt: messen und anzeigen, aber nichts senden. Ohne Schluessel gibt
// es keine Meldung, und der Hinweis zum Koppeln steht in der Fusszeile.
static void ungekoppelt_zeigen(void) {
    bthome_werte_t w = { 0 };
    messen_und_bewerten(&w);
    betriebsbild(&w);
}

static void messrunde(void) {
    bthome_werte_t w = { 0 };
    messen_und_bewerten(&w);
    // Ohne Temperatur geht wenigstens die Spannung hinaus. Das P4 regelt damit
    // nicht, kann sich aber verbinden.
    if (w.temp_ok || w.spannung_ok) {
        const int err = funk_senden(&w);
        if (err) printk("Senden fehlgeschlagen (%d)\n", err);
    }
    if (funk_gekoppelt()) betriebsbild(&w);
}

#if CONFIG_RAUM_LEITUNGSTEST
void diagnose_leitungstest(void);
#endif

int main(void) {
#if CONFIG_RAUM_LEITUNGSTEST
    diagnose_leitungstest();            // kehrt nicht zurueck
#endif
    const int hw_err = hw_start();      // ohne Sensor oder Panel trotzdem weiter
    if (IS_ENABLED(CONFIG_RAUM_DIAGNOSE)) printk("Start: Hardware %d\n", hw_err);
    ff_werksname("", s_werksname, sizeof(s_werksname));
    if (funk_start()) {
        (void)hinweis(NULL, "Bluetooth-Fehler", "Startet in 3 Minuten neu");
        return -1;                      // der Watchdog startet neu
    }
    ff_werksname(funk_kennung(), s_werksname, sizeof(s_werksname));
    if (IS_ENABLED(CONFIG_RAUM_DIAGNOSE)) {
        printk("Start: Bluetooth ok, %s\n", s_werksname);
        bthome_werte_t w = { 0 };       // ungekoppelt misst er sonst nicht
        (void)messen(&w);
    }
#ifdef RAUM_USB_ENTKOPPELN
    const bool ok = !funk_entkoppeln();
    (void)hinweis(NULL, ok ? "Bindung entfernt" : "Nicht entkoppelt",
                  ok ? "Normale UF2 aufspielen" : "Nochmals versuchen");
    for (;;) { hw_lebt(); k_sleep(K_SECONDS(60)); }
#endif
    int64_t naechste = k_uptime_get();
    for (;;) {
        hw_lebt();
        if (!funk_gekoppelt()) {
            funk_koppeln(code_zeigen, ungekoppelt_zeigen);
            k_sleep(K_SECONDS(2));          // das P4 schaltet erst wieder auf Empfang
            naechste = k_uptime_get();
        }
        messrunde();
        if (!funk_gekoppelt()) continue;    // eben abgemeldet: gleich neu koppelbar
        naechste = MAX(naechste + TAKT_MS, k_uptime_get());
        k_sleep(K_TIMEOUT_ABS_MS(naechste));
    }
}
