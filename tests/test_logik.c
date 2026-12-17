#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "betriebslogik.h"
#include "zeitplan_logik.h"
#include "bluewire.h"
#include "../emulator/regelung.h"

static time_t datum(int monat, int tag, int stunde, int minute) {
    struct tm t = { .tm_year=126, .tm_mon=monat-1, .tm_mday=tag,
                    .tm_hour=stunde, .tm_min=minute, .tm_isdst=-1 };
    return mktime(&t);
}
static void betrieb_tests(void) {
    betriebslogik_t b={0};
    betriebsstand_t s={.jetzt_us=1000000,.bus_ok=true,.run_state=BLUEWIRE_RS_OFF};
    assert(betrieb_start_moeglich(&b,s));
    assert(betrieb_priming(&b,s,true));
    assert(!betrieb_starten(&b,s));
    assert(!betrieb_wartung_beginnen(&b,s));
    s.jetzt_us=30000000;
    assert(betrieb_priming(&b,s,true));
    s.jetzt_us=31000000;
    betrieb_kommando(&b,s);
    assert(!b.priming); // Wiederholter Request hat die erste Frist nicht verlaengert.
    assert(!betrieb_priming(&b,s,true)); // Erst Loslassen erlaubt eine neue Sitzung.
    assert(betrieb_priming(&b,s,false));
    assert(betrieb_priming(&b,s,true));
    s.run_state=BLUEWIRE_RS_GLOW;s.an=true;
    betrieb_kommando(&b,s);assert(!b.priming);
    s.run_state=BLUEWIRE_RS_OFF;s.an=false;
    assert(betrieb_priming(&b,s,true));
    betrieb_stoppen(&b);assert(!b.priming);
    betrieb_kommando(&b,s);assert(b.befehl==BETRIEB_RUHE);
    assert(betrieb_starten(&b,s));
    assert(!betrieb_priming(&b,s,true));
    assert(!betrieb_wartung_beginnen(&b,s));
    assert(betrieb_kommando(&b,s)==BLUEWIRE_CMD_START);
    s.run_state=BLUEWIRE_RS_START;s.an=true;
    assert(betrieb_kommando(&b,s)==BLUEWIRE_CMD_IDLE);
    betrieb_stoppen(&b);s.bus_ok=false;s.jetzt_us+=120000000;
    assert(betrieb_kommando(&b,s)==BLUEWIRE_CMD_STOP); // Auch nach zwei Minuten.
    s.bus_ok=true;s.run_state=BLUEWIRE_RS_AFTERGLOW;
    assert(betrieb_kommando(&b,s)==BLUEWIRE_CMD_IDLE);
    assert(!betrieb_starten(&b,s));
    s.run_state=BLUEWIRE_RS_OFF;s.an=false;
    assert(betrieb_wartung_beginnen(&b,s));
    assert(!betrieb_starten(&b,s));assert(!betrieb_priming(&b,s,true));
    betrieb_wartung_beenden(&b);s.bus_ok=false;
    assert(!betrieb_wartung_beginnen(&b,s));assert(!betrieb_starten(&b,s));
    s.bus_ok=true;assert(betrieb_starten(&b,s));s.jetzt_us+=20000000;
    assert(betrieb_kommando(&b,s)==BLUEWIRE_CMD_IDLE);
    puts("OK: Priming, Start/Stop, Fristen, Busausfall und Wartung");
}
static void plan_tests(void) {
    zeitplan_t z[4]={{true,ZEITPLAN_TAG(1),6,0,8,0,22},
                    {true,ZEITPLAN_TAG(1),7,0,9,0,23}};
    zeitplan_lage_t l;
    zeitplan_berechnen(z,datum(10,19,6,0),&l);
    assert(l.start_slot==0);assert(l.aktiv_bis==datum(10,19,9,0));
    zeitplan_berechnen(z,datum(10,19,8,0),&l);assert(l.aktiv);assert(l.aktiv_bis==datum(10,19,9,0));
    zeitplan_berechnen(z,datum(10,19,9,0),&l);assert(!l.aktiv);
    assert(l.naechster==datum(10,26,6,0));
    z[0]=(zeitplan_t){true,ZEITPLAN_TAG(1),22,0,6,0,22};z[1].aktiv=false;
    zeitplan_berechnen(z,datum(10,20,1,0),&l);assert(l.aktiv);assert(l.aktiv_bis==datum(10,20,6,0));
    assert(l.naechster==datum(10,20,6,0));assert(!l.naechster_ein);
    // Zeitumstellung: die Nacht von Samstag auf Sonntag hat 9 statt 8 Stunden.
    z[0]=(zeitplan_t){true,ZEITPLAN_TAG(6),22,0,6,0,22};
    zeitplan_berechnen(z,datum(10,24,22,0),&l);
    assert(l.aktiv_bis-datum(10,24,22,0)==9*3600);
    zeitplan_berechnen(z,datum(3,28,22,0),&l);
    assert(l.aktiv_bis-datum(3,28,22,0)==7*3600);
    // Angrenzende Plaene bleiben eine einzige Heizphase.
    z[0]=(zeitplan_t){true,ZEITPLAN_TAG(1),6,0,8,0,22};
    z[1]=(zeitplan_t){true,ZEITPLAN_TAG(1),8,0,9,0,22};
    zeitplan_berechnen(z,datum(10,19,6,0),&l);assert(l.aktiv_bis==datum(10,19,9,0));
    puts("OK: Ueberlappung, Nachtplaene, Wochenwechsel und Sommerzeit");
}
static void emulator_tests(void) {
    emulator_regler_t r={11,54,1500,4300,true};
    uint8_t f[24]={0};f[0]=0x78;f[5]=16;f[6]=55;f[7]=6;f[8]=144;f[9]=17;f[10]=148;
    emulator_parameter(&r,f);assert(r.pump_min==11);assert(r.fan_max==4300);
    f[0]=0x76;emulator_parameter(&r,f);assert(r.pump_min==16);assert(r.fan_max==4500);
    f[13]=0x32;f[4]=22;f[3]=21;assert(emulator_anforderung(&r,f)==1);
    f[3]=22;assert(emulator_anforderung(&r,f)==1);
    f[3]=23;assert(emulator_anforderung(&r,f)==0);
    f[3]=22;assert(emulator_anforderung(&r,f)==0);
    f[3]=21;assert(emulator_anforderung(&r,f)==1);
    f[13]=0xCD;f[4]=8;assert(emulator_anforderung(&r,f)==0);
    f[4]=35;assert(emulator_anforderung(&r,f)==1);
    puts("OK: ECU-Parameterannahme und Thermostat-Hysterese");
}
int main(void) {
    setenv("TZ","CET-1CEST,M3.5.0,M10.5.0/3",1);tzset();
    betrieb_tests();plan_tests();emulator_tests();
}
