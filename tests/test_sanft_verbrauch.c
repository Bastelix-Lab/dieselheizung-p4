#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "sanftregelung.h"
#include "verbrauch.h"

static uint8_t einschwingen(int16_t ist, uint8_t soll) {
    sanftregler_t r = {0};
    uint8_t hz = 0;
    for (int i = 0; i <= 100; i++)
        hz = sanftregler_schritt(&r, i * 10000000LL, ist, soll, 13, 54, 54, true);
    return hz;
}
int main(void) {
    // Verhaltensanforderungen: nahe Soll Zwischenleistung, kein Vollgas;
    // negative Frostwerte, Begrenzung und kein sofortiger Leistungssprung.
    assert(einschwingen(210, 22) == 23);
    assert(einschwingen(200, 22) == 34);
    assert(einschwingen(180, 22) == 54);
    assert(einschwingen(220, 22) == 13);
    assert(einschwingen(300, 22) == 13);
    assert(einschwingen(-350, 8) == 54);
    sanftregler_t r = {0};
    assert(sanftregler_schritt(&r, 0, 210, 22, 13, 54, 40, true) == 40);
    assert(sanftregler_schritt(&r, 9999999, 210, 22, 13, 54, 40, true) == 40);
    assert(sanftregler_schritt(&r, 10000000, 210, 22, 13, 54, 40, true) == 39);
    assert(sanftregler_schritt(&r, 900000000, 210, 22, 13, 54, 40, true) == 38);
    assert(sanftregler_schritt(&r, 910000000, 300, 22, 13, 54, 40, false) == 38);
    assert(sanftregler_schritt(&r, 915000000, 300, 22, 13, 54, 40, true) == 38);
    // Geaenderte Grenzen gelten sofort; Neustart setzt am Rueckmeldewert an.
    assert(sanftregler_schritt(&r, 916000000, 210, 22, 13, 25, 40, true) == 25);
    r.bereit = false;
    assert(sanftregler_schritt(&r, 917000000, 210, 22, 13, 54, 17, true) == 17);
    assert(sanftregler_schritt(&r, 1, 210, 22, 13, 54, 28, true) == 28);
    assert(sanftregler_schritt(&r, 2, 210, 22, 54, 13, 28, true) == 54);

    assert(fabs(tank_liter(8.92,835) - 10.68263473) < 1e-7);
    assert(tank_liter(0,835) == 0);
    assert(tank_liter(-1,835) == -1);
    assert(tank_liter(NAN,835) == -1);
    assert(tank_liter(8.92,0) == -1);
    double kg = 0;
    assert(tank_kg_lesen("8.92", &kg) && kg == 8.92);
    assert(tank_kg_lesen(" 0 ", &kg) && kg == 0);
    assert(!tank_kg_lesen("unavailable", &kg));
    assert(!tank_kg_lesen("nan", &kg));
    assert(!tank_kg_lesen("inf", &kg));
    assert(!tank_kg_lesen("", &kg));
    assert(!tank_kg_lesen("8.92 kg", &kg));
    assert(!tank_kg_lesen("8920", &kg));
    assert(!tank_kg_lesen("-1", &kg));
    assert(tank_ist_frisch(true,100,180000100));
    assert(!tank_ist_frisch(true,100,180000101));
    assert(!tank_ist_frisch(true,100,99));
    assert(!tank_ist_frisch(false,100,100));
    // Eine Stunde 1,6 Hz = 5760 Hub-Aequivalente = 0,12672 l bei 22 ml/1000.
    verbrauch_t v = {0};
    verbrauch_erfassen(&v, 0, 16);
    for (int i = 1; i <= 3600; i++) verbrauch_erfassen(&v, i * 1000000LL, 16);
    assert(fabs(v.huebe - 5760) < 1e-6);
    assert(fabs(verbrauch_rate_l_h(&v, 3600000000LL, 220) - .12672) < 1e-9);
    assert(fabs(verbrauch_liter(&v, 220) - .12672) < 1e-9);
    assert(isnan(verbrauch_rate_l_h(&v, 3603000000LL, 220)));
    assert(fabs(v.huebe * 220 / 10000000 - .12672) < 1e-9);
    assert(verbrauch_luecken_us(&v, 3600000000LL) == 0);
    // Abgeschaltete Pumpe und Glow/Nachlauf addieren keinen Diesel.
    verbrauch_erfassen(&v, 3601000000LL, 0);
    double nach_stopp = v.huebe;
    for (int i = 3602; i < 3610; i++) verbrauch_erfassen(&v, i * 1000000LL, 0);
    assert(v.huebe == nach_stopp);
    // Keine Hochrechnung in langen Busluecken oder bei ungueltiger Zeit.
    verbrauch_erfassen(&v, 3620000000LL, 52);
    assert(v.huebe == nach_stopp);
    assert(verbrauch_luecken_us(&v, 3620000000LL) == 11000000);
    assert(verbrauch_luecken_us(&v, 3625000000LL) == 16000000);
    verbrauch_erfassen(&v, 1, 52);
    verbrauch_erfassen(&v, 3621000000LL, 255);
    assert(v.huebe == nach_stopp);
    // Frequenzwechsel: trapezfoermige Integration, kein Browser erforderlich.
    verbrauch_t w = {0};
    verbrauch_erfassen(&w, 3000000, 20);
    verbrauch_erfassen(&w, 4000000, 40);
    assert(w.huebe == 3);
    assert(verbrauch_luecken_us(&w, 4000000) == 3000000);
    puts("OK: Sanfte P-Regelung, Rampe, Grenzen, Neustart; Verbrauch, Nullfoerderung und Busluecken");
}
