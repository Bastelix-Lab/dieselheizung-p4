#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "automatik.h"
#include "betriebslogik.h"
#include "bluewire.h"
#define US(s) ((int64_t)(s)*1000000)
static automatik_eingang_t standard(void) {
 return (automatik_eingang_t){.aktiv=true,.bus_ok=true,.temp_gueltig=true,
  .ein_c=12,.aus_c=15,.temp_dC=120,.start_erlaubt=true,.generation=1};
}
static automatik_aktion_t tick(automatik_t *a, automatik_eingang_t *e,int64_t s) {
 e->jetzt_us=US(s);return automatik_schritt(a,*e);
}
static void zyklus(void) {
 automatik_t a={0};automatik_eingang_t e=standard();
 assert(tick(&a,&e,0)==AUTOMATIK_KEINE);assert(a.status.phase==AUTOMATIK_PAUSE&&a.status.rest_s==600);
 assert(tick(&a,&e,599)==AUTOMATIK_KEINE&&a.status.rest_s==1);
 e.temp_dC=121;assert(tick(&a,&e,600)==AUTOMATIK_KEINE&&a.status.phase==AUTOMATIK_BEREIT);
 e.temp_dC=120;assert(tick(&a,&e,601)==AUTOMATIK_START);
 assert(tick(&a,&e,602)==AUTOMATIK_KEINE); // kein neuer Start pro Frame
 e.run_state=BLUEWIRE_RS_START;e.an=true;assert(tick(&a,&e,603)==AUTOMATIK_KEINE);
 e.temp_dC=180;e.run_state=BLUEWIRE_RS_GLOW;assert(tick(&a,&e,604)==AUTOMATIK_KEINE); // Startablauf nicht abschneiden
 e.run_state=BLUEWIRE_RS_RUN;assert(tick(&a,&e,700)==AUTOMATIK_KEINE);
 assert(tick(&a,&e,1299)==AUTOMATIK_KEINE&&a.status.phase==AUTOMATIK_MIN_LAUF);
 e.temp_dC=149;assert(tick(&a,&e,1300)==AUTOMATIK_KEINE);
 e.temp_dC=150;assert(tick(&a,&e,1301)==AUTOMATIK_STOP);
 assert(tick(&a,&e,1302)==AUTOMATIK_KEINE&&a.status.phase==AUTOMATIK_NACHLAUF);
 for(int state=6;state<=8;state++){e.run_state=state;e.temp_dC=-50;assert(tick(&a,&e,1303+state)==AUTOMATIK_KEINE);}
 e.run_state=0;e.an=false;assert(tick(&a,&e,1500)==AUTOMATIK_KEINE&&a.status.rest_s==600);
 assert(tick(&a,&e,2099)==AUTOMATIK_KEINE);assert(tick(&a,&e,2100)==AUTOMATIK_START);
 puts("OK: Automatik Hysterese, zehn Minuten Lauf/Pause, Nachlauf und neuer Zyklus");
}
static void sperren(void) {
 for(int fall=0;fall<7;fall++) {
  automatik_t a={0};automatik_eingang_t e=standard();
  switch(fall){case 0:e.bus_ok=false;break;case 1:e.temp_gueltig=false;break;
  case 2:e.tank_gesperrt=true;break;case 3:e.wartung=true;break;case 4:e.error=2;break;
  case 5:e.start_erlaubt=false;break;case 6:e.aktiv=false;break;}
  for(int s=0;s<=3600;s+=10)assert(tick(&a,&e,s)==AUTOMATIK_KEINE);
 }
 automatik_t a={0};automatik_eingang_t e=standard();e.run_state=255;
 assert(tick(&a,&e,0)==AUTOMATIK_KEINE&&a.status.phase==AUTOMATIK_WARTE_DATEN);
 e.run_state=0;e.ein_c=15;e.aus_c=15;assert(tick(&a,&e,1000)==AUTOMATIK_KEINE&&a.status.phase==AUTOMATIK_FEHLER);
 puts("OK: Keine Starts ohne Bus/Temperatur/Vorrat/Freigabe oder bei Fehler/Wartung");
}
static void ausfaelle(void) {
 automatik_t a={0};automatik_eingang_t e=standard();
 tick(&a,&e,0);assert(tick(&a,&e,600)==AUTOMATIK_START);
 assert(tick(&a,&e,619)==AUTOMATIK_KEINE);assert(tick(&a,&e,620)==AUTOMATIK_KEINE&&a.status.phase==AUTOMATIK_FEHLER);
 assert(tick(&a,&e,3600)==AUTOMATIK_KEINE); // kein unendlicher Startretry
 e.generation++;assert(tick(&a,&e,3601)==AUTOMATIK_KEINE&&a.status.phase==AUTOMATIK_PAUSE);
 assert(tick(&a,&e,4201)==AUTOMATIK_START);
 e.bus_ok=false;assert(tick(&a,&e,4202)==AUTOMATIK_KEINE);
 e.bus_ok=true;assert(tick(&a,&e,4203)==AUTOMATIK_KEINE&&a.status.phase==AUTOMATIK_FEHLER);
 assert(tick(&a,&e,4803)==AUTOMATIK_KEINE); // unbekannter Start trotz Busunterbrechung nicht neu starten
 e.aktiv=false;tick(&a,&e,4804);e.aktiv=true;tick(&a,&e,4805);
 assert(tick(&a,&e,5405)==AUTOMATIK_START);automatik_start_abgelehnt(&a);
 assert(tick(&a,&e,6005)==AUTOMATIK_KEINE&&a.status.phase==AUTOMATIK_FEHLER);
 puts("OK: Starttimeout, Busverlust, abgelehnter Start und bewusstes erneutes Scharfschalten");
}
static void lauf_uebernehmen(void) {
 automatik_t a={0};automatik_eingang_t e=standard();e.run_state=BLUEWIRE_RS_RUN;e.an=true;e.temp_dC=170;
 assert(tick(&a,&e,0)==AUTOMATIK_KEINE&&a.status.phase==AUTOMATIK_MIN_LAUF);
 e.tank_gesperrt=true;e.temp_gueltig=false;
 assert(tick(&a,&e,1200)==AUTOMATIK_KEINE&&a.status.phase==AUTOMATIK_WARTE_DATEN); // Ersatzfrequenz, kein Tank-Stopp
 e.temp_gueltig=true;assert(tick(&a,&e,1201)==AUTOMATIK_STOP);
 e.bus_ok=false;assert(tick(&a,&e,1202)==AUTOMATIK_KEINE);
 e.bus_ok=true;e.run_state=8;assert(tick(&a,&e,1400)==AUTOMATIK_KEINE);
 e.run_state=0;e.an=false;tick(&a,&e,1500);assert(a.status.phase==AUTOMATIK_TANK&&!a.fehler);
 e.tank_gesperrt=false;e.temp_dC=120;assert(tick(&a,&e,2100)==AUTOMATIK_START);
 // Beobachteter Fehler sperrt neue Starts, verhindert aber nicht Temperatur-STOP im RUN.
 e.run_state=5;e.an=true;e.error=2;tick(&a,&e,2200);e.error=1;e.temp_dC=151;
 assert(tick(&a,&e,2800)==AUTOMATIK_STOP);
 e.run_state=0;e.an=false;tick(&a,&e,2900);assert(a.status.phase==AUTOMATIK_FEHLER);
 puts("OK: Boot bei laufender Heizung, Fühler-/Tankausfall und Temperaturstopp trotz Fehlersperre");
}
static void unerwarteter_stopp(void) {
 automatik_t a={0};automatik_eingang_t e=standard();e.run_state=5;e.an=true;
 tick(&a,&e,100);e.run_state=8;assert(tick(&a,&e,1000)==AUTOMATIK_KEINE);
 e.run_state=0;e.an=false;tick(&a,&e,1100);assert(a.status.phase==AUTOMATIK_FEHLER);
 assert(tick(&a,&e,90000)==AUTOMATIK_KEINE);
 // Fehlerhaeufigkeit nicht durch Speichern derselben Aktivierung loeschen.
 e.aus_c=16;assert(tick(&a,&e,90001)==AUTOMATIK_KEINE&&a.fehler);
 e.generation++;tick(&a,&e,90002);assert(!a.fehler&&a.status.phase==AUTOMATIK_PAUSE);
 puts("OK: Unerwarteter Brennerstopp bleibt bis bewusster Freigabe gesperrt");
}
static void echte_startlogik(void) {
 automatik_t a={0};automatik_eingang_t e=standard();betriebslogik_t b={0};
 betriebsstand_t h={.bus_ok=true};
 tick(&a,&e,0);e.jetzt_us=US(600);h.jetzt_us=e.jetzt_us;
 e.start_erlaubt=betrieb_start_moeglich(&b,h);
 assert(automatik_schritt(&a,e)==AUTOMATIK_START);assert(betrieb_starten(&b,h));
 assert(betrieb_kommando(&b,h)==BLUEWIRE_CMD_START);
 h.run_state=BLUEWIRE_RS_GLOW;h.an=true;assert(betrieb_kommando(&b,h)==BLUEWIRE_CMD_IDLE);
 e.run_state=BLUEWIRE_RS_RUN;e.an=true;e.jetzt_us=US(700);automatik_schritt(&a,e);
 e.temp_dC=150;e.jetzt_us=US(1300);assert(automatik_schritt(&a,e)==AUTOMATIK_STOP);
 betrieb_stoppen(&b);h.run_state=5;assert(betrieb_kommando(&b,h)==BLUEWIRE_CMD_STOP);
 h.run_state=8;assert(betrieb_kommando(&b,h)==BLUEWIRE_CMD_IDLE);assert(!betrieb_start_moeglich(&b,h));
 h.run_state=0;h.an=false;h.tank_gesperrt=true;assert(!betrieb_start_moeglich(&b,h));
 puts("OK: Automatik mit echter Start/Stop-/Nachlauf-/Tankfreigabe verbunden");
}
int main(void){zyklus();sperren();ausfaelle();lauf_uebernehmen();unerwarteter_stopp();echte_startlogik();return 0;}
