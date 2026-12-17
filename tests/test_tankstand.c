#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "tankstand.h"
#include "settings.h"
#include "bluewire.h"
#include "betriebslogik.h"
#include "freertos/semphr.h"
#include "nvs.h"

static settings_t cfg = {.tank_dichte_g_l=835,.tank_tara_g=1300,.tank_tara_gueltig=true,.pumpe_ml1000_dml=220,.tank_kapazitaet_ml=20000};
static int64_t now=1000000;
static unsigned char blob[128],pending[128];
static size_t len,pending_len;
static bool fail_commit, busy;
static unsigned commits, attempts;
static verbrauch_t total;
settings_t settings_get(void){return cfg;}
esp_err_t settings_set_tankquelle_id(tank_quelle_t q,const char*id,uint16_t g,bool ok,uint32_t cap){cfg.tank_waage=q!=TANK_QUELLE_MANUELL;cfg.tank_quelle=q;char normal[13]={0};if(id&&*id)tank_waage_id_lesen(id,normal);memcpy(cfg.tank_waage_id,normal,13);cfg.tank_tara_g=g;cfg.tank_tara_gueltig=ok;cfg.tank_kapazitaet_ml=cap;return ESP_OK;}
esp_err_t settings_set_tankquelle(bool w,uint16_t g,bool ok,uint32_t cap){return settings_set_tankquelle_id(w?(cfg.tank_waage?settings_tankquelle(&cfg):TANK_QUELLE_MQTT):TANK_QUELLE_MANUELL,cfg.tank_waage_id,g,ok,cap);}
int64_t esp_timer_get_time(void){return now;}
SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t*s){s->available=1;return s;}
int xSemaphoreTake(SemaphoreHandle_t s,unsigned ticks){(void)ticks;if(busy||!s->available)return pdFALSE;s->available=0;return pdTRUE;}
int xSemaphoreGive(SemaphoreHandle_t s){s->available=1;return pdTRUE;}
esp_err_t nvs_open(const char*n,int m,nvs_handle_t*h){(void)n;(void)m;*h=1;return ESP_OK;}
void nvs_close(nvs_handle_t h){(void)h;}
esp_err_t nvs_get_blob(nvs_handle_t h,const char*k,void*p,size_t*n){(void)h;assert(!strcmp(k,"stand"));if(!len||*n<len)return ESP_FAIL;memcpy(p,blob,len);*n=len;return ESP_OK;}
esp_err_t nvs_set_blob(nvs_handle_t h,const char*k,const void*p,size_t n){(void)h;assert(!strcmp(k,"stand")&&n<=sizeof(blob));memcpy(pending,p,n);pending_len=n;return ESP_OK;}
esp_err_t nvs_commit(nvs_handle_t h){(void)h;attempts++;if(fail_commit)return ESP_FAIL;memcpy(blob,pending,pending_len);len=pending_len;commits++;return ESP_OK;}
static void fresh(void){len=pending_len=0;now=1000000;total=(verbrauch_t){0};cfg=(settings_t){.tank_dichte_g_l=835,.tank_tara_g=1300,.tank_tara_gueltig=true,.pumpe_ml1000_dml=220,.tank_kapazitaet_ml=20000};fail_commit=busy=false;tankstand_init();}
static void antwort(uint8_t state,double strokes){now+=500000;total.huebe+=strokes;total.letzter_us=now;total.bekannt=true;total.letzte_dHz=state==BLUEWIRE_RS_OFF?0:20;tankstand_erfassen(&total,state);}
static bool near(double a,double b){return fabs(a-b)<1e-8;}

int main(void){
 assert(!tank_reserve_frei(false,10,20000)&&!tank_reserve_frei(true,.999999,20000));
 assert(tank_reserve_frei(true,1,20000)&&tank_reserve_frei(true,20,20000));
 assert(!tank_reserve_frei(true,NAN,20000)&&!tank_reserve_frei(true,INFINITY,20000));
 assert(!tank_ist_frisch(true,INT64_MIN,0));
 assert(near(tank_waage_liter(8.92,1300,835,20000),7.62/.835));
 assert(tank_waage_liter(1.2,1300,835,20000)==0&&tank_waage_liter(49,1300,835,20000)<0);
 fresh();assert(!tankstand_get().start_ok);
 fail_commit=true;assert(tankstand_manuell(10,true,0)==ESP_FAIL);assert(!tankstand_get().bekannt);fail_commit=false;
 assert(tankstand_manuell(10,true,0)==ESP_OK);assert(near(tankstand_get().liter,10));
 assert(tankstand_manuell(10,true,0)==ESP_ERR_INVALID_STATE); // Retry darf nicht doppelt auffuellen.
 assert(tankstand_manuell(11,true,1)==ESP_ERR_INVALID_ARG);
 assert(tankstand_manuell(NAN,false,1)==ESP_ERR_INVALID_ARG);
 assert(tankstand_manuell(1,false,1)==ESP_OK&&tankstand_get().start_ok);
 antwort(BLUEWIRE_RS_OFF,0);antwort(BLUEWIRE_RS_START,500);
 assert(!tankstand_get().start_ok&&near(tankstand_get().liter,.989));
 tankstand_sichern();tankstand_init();assert(!tankstand_get().start_ok); // Reserve ueber Neustart.

 fresh();assert(tankstand_manuell(10,true,0)==ESP_OK);
 antwort(BLUEWIRE_RS_OFF,100);assert(tankstand_verbrauch().huebe==0); // Vorfuellen separat vom Heizzyklus.
 antwort(BLUEWIRE_RS_START,100);antwort(BLUEWIRE_RS_RUN,500);
 assert(tankstand_verbrauch().huebe==600&&tankstand_get().zyklus_bekannt);
 assert(!tankstand_get().zyklus_teilweise);
 tankstand_sichern();tankstand_init();total=(verbrauch_t){0};
 assert(tankstand_verbrauch().huebe==600&&tankstand_get().zyklus_teilweise);
 antwort(BLUEWIRE_RS_RUN,0);antwort(BLUEWIRE_RS_RUN,100);
 assert(tankstand_verbrauch().huebe==700); // Display-Neustart loescht den Zyklus nicht.
 antwort(BLUEWIRE_RS_OFF,0);tankstand_sichern();antwort(BLUEWIRE_RS_OFF,200);
 assert(tankstand_verbrauch().huebe==700);
 assert(tankstand_manuell(8,false,tankstand_get().revision)==ESP_OK);
 assert(tankstand_verbrauch().huebe==700); // Vorrat korrigieren setzt den Heizzyklus nicht zurueck.
 antwort(BLUEWIRE_RS_START,100);assert(tankstand_verbrauch().huebe==100); // Erst bestaetigter Neustart setzt zurueck.
 unsigned vorher=commits;for(int i=0;i<100;i++)tankstand_sichern();assert(commits==vorher+1);
 busy=true;assert(!tankstand_get().start_ok);assert(tankstand_verbrauch().huebe==100);busy=false;

 // Fehlgeschlagene Ereignis-Sicherung wird nicht in jeder Bus-Runde wiederholt.
 fresh();assert(tankstand_manuell(10,true,0)==ESP_OK);
 antwort(BLUEWIRE_RS_OFF,0);antwort(BLUEWIRE_RS_START,100);
 unsigned versuche=attempts;fail_commit=true;
 for(int i=0;i<100;i++){tankstand_sichern();}
 assert(attempts==versuche+1);
 now+=5000000;tankstand_sichern();assert(attempts==versuche+2);
 fail_commit=false;now+=5000000;tankstand_sichern();assert(attempts==versuche+3);

 // Geplanter Neustart sichert auch Mengen deutlich unter dem normalen Checkpoint.
 antwort(BLUEWIRE_RS_RUN,200);tankstand_vor_neustart_sichern();tankstand_init();total=(verbrauch_t){0};
 assert(tankstand_verbrauch().huebe==300);
 antwort(BLUEWIRE_RS_OFF,0);tankstand_sichern();tankstand_init();total=(verbrauch_t){0};
 assert(tankstand_verbrauch().huebe==300); // Auch der abgeschlossene Zyklus bleibt erhalten.
 antwort(BLUEWIRE_RS_OFF,100);assert(tankstand_verbrauch().huebe==300);

 fresh();cfg.tank_waage=true;
 assert(!tankstand_get().start_ok&&tankstand_get().sperre==TANK_WAAGE_FEHLT);
 tankstand_gewicht(19.683,true);
 tankstand_t zu_voll=tankstand_get();
 assert(zu_voll.sperre==TANK_WAAGE_UEBER_KAPAZITAET&&!zu_voll.start_ok&&!zu_voll.bekannt);
 assert(near(zu_voll.brutto_kg,19.683));
 tankstand_gewicht(8.92,true);assert(tankstand_get().start_ok&&near(tankstand_get().liter,7.62/.835));
 assert(tankstand_manuell(10,true,0)==ESP_ERR_INVALID_ARG); // Quelle nicht stillschweigend uebergehen.
 now+=181000000;assert(!tankstand_get().waage_frisch&&tankstand_get().start_ok);
 tankstand_gewicht(2,true);assert(!tankstand_get().start_ok);
 tankstand_gewicht(0,false);assert(!tankstand_get().start_ok); // Datenverlust entsperrt keine Reserve.
 tankstand_sichern();tankstand_init();assert(!tankstand_get().start_ok); // Frischer Wert nach Boot erforderlich.
 cfg.tank_tara_gueltig=false;tankstand_gewicht(8.92,true);assert(tankstand_get().sperre==TANK_TARA_FEHLT);
 cfg.tank_tara_gueltig=true;assert(tankstand_get().start_ok);

 // Neue Kalibrierung plus alter Rohwert darf keinen alten hohen Stand freigeben.
 now+=181000000;cfg.tank_tara_g=2500;
 assert(!tankstand_get().bekannt&&!tankstand_get().start_ok);
 tankstand_gewicht(8.92,true);assert(near(tankstand_get().liter,6.42/.835));
 now+=181000000;cfg.tank_dichte_g_l=900;
 assert(!tankstand_get().start_ok);
 assert(tankstand_quelle_setzen(false,2500,true,20000)==ESP_OK);
 assert(!tankstand_get().bekannt&&!tankstand_get().start_ok);
 tankstand_init();assert(!tankstand_get().start_ok);

 // Unterschiedliche Behaelter: Die Reserve ist immer exakt 5 % der Kapazitaet.
 const uint32_t groessen[]={1000,5000,7300,20000,100000};
 for(size_t i=0;i<sizeof(groessen)/sizeof(groessen[0]);i++){
  uint32_t cap=groessen[i];double reserve=cap/20000.0,neu;
  assert(tank_reserve_frei(true,reserve,cap));
  assert(!tank_reserve_frei(true,reserve-1e-10,cap));
  assert(!tank_reserve_frei(true,NAN,cap)&&!tank_reserve_frei(true,INFINITY,cap));
  assert(tank_nachfuellen(false,0,cap/1000.0,cap,&neu)&&near(neu,cap/1000.0));
  assert(!tank_nachfuellen(true,cap/1000.0,.001,cap,&neu));
  assert(!tank_nachfuellen(false,0,NAN,cap,&neu)&&!tank_nachfuellen(false,0,INFINITY,cap,&neu));
  fresh();assert(tankstand_quelle_setzen(false,1300,true,cap)==ESP_OK);
  uint32_t rev=tankstand_get().revision;
  assert(tankstand_manuell(cap/1000.0,false,rev)==ESP_OK);
  assert(near(tankstand_get().liter*1000.0/tankstand_get().kapazitaet_ml,1.0));
  tankstand_init();assert(tankstand_get().bekannt&&near(tankstand_get().liter,cap/1000.0));
  assert(tankstand_manuell(reserve-1e-10,false,tankstand_get().revision)==ESP_OK);
  assert(!tankstand_get().start_ok);tankstand_init();assert(!tankstand_get().start_ok);
  assert(tankstand_manuell(reserve,false,tankstand_get().revision)==ESP_OK);
  assert(tankstand_get().start_ok);tankstand_init();assert(tankstand_get().start_ok);
 }
 assert(!tank_reserve_frei(true,1,0)&&!tank_reserve_frei(true,1,999)&&!tank_reserve_frei(true,1,100001));
 assert(tank_waage_liter(120,30000,900,100000)==100);
 assert(tank_waage_liter(120,30000,900,5000)<0); // Kein 100-l-Wert in einem 5-l-Tank.
 assert(tank_waage_liter(1.3+.835*1.03,1300,835,1000)<0); // Toleranz proportional, nicht +0,5 l.
 double kg;assert(tank_kg_lesen("120",&kg)&&kg==120);
 assert(tank_kg_lesen("200",&kg)&&!tank_kg_lesen("200.001",&kg));
 fresh();assert(tankstand_quelle_setzen(true,30000,true,100000)==ESP_OK);cfg.tank_dichte_g_l=900;
 tankstand_gewicht(120,true);assert(tankstand_get().bekannt&&near(tankstand_get().liter,100));

 // Aenderung der Kapazitaet ist keine Auffuellung und setzt den Zyklus nicht zurueck.
 fresh();assert(tankstand_manuell(5,false,0)==ESP_OK);
 antwort(BLUEWIRE_RS_OFF,0);antwort(BLUEWIRE_RS_START,0);antwort(BLUEWIRE_RS_RUN,100);
 const double rest=tankstand_get().liter,cycle=tankstand_verbrauch().huebe;
 uint32_t vorher_rev=tankstand_get().revision;
 assert(tankstand_quelle_setzen(false,1300,true,5000)==ESP_OK);
 assert(tankstand_get().kapazitaet_ml==5000&&near(tankstand_get().liter,rest));
 assert(tankstand_verbrauch().huebe==cycle);
 assert(tankstand_manuell(.1,true,vorher_rev)==ESP_ERR_INVALID_STATE); // Altes Formular nach Groessenwechsel.
 tankstand_init();assert(tankstand_get().bekannt&&tankstand_get().liter<=rest);

 // 20 l / 10 l -> 5 l ist unplausibel, nicht 100 %. Zurueck auf 20 l und Boot
 // darf den alten 10-l-Stand nicht wieder als bestaetigt laden.
 fresh();assert(tankstand_manuell(10,false,0)==ESP_OK);
 assert(tankstand_quelle_setzen(false,1300,true,5000)==ESP_OK);
 assert(!tankstand_get().bekannt&&!tankstand_get().start_ok&&tankstand_get().liter==10);
 assert(tankstand_quelle_setzen(false,1300,true,20000)==ESP_OK);
 tankstand_init();assert(!tankstand_get().bekannt&&!tankstand_get().start_ok);
 assert(tankstand_get().liter==10);

 // Eine reine Kapazitaetsaenderung wendet denselben frischen Waagenwert nicht
 // erneut an; bereits verbrauchter Diesel darf nicht wieder aufgefuellt werden.
 fresh();assert(tankstand_quelle_setzen(true,1300,true,20000)==ESP_OK);
 tankstand_gewicht(8.92,true);antwort(BLUEWIRE_RS_OFF,0);antwort(BLUEWIRE_RS_RUN,500);
 double vor_cap=tankstand_get().liter;
 assert(tankstand_quelle_setzen(true,1300,true,100000)==ESP_OK);
 assert(near(tankstand_get().liter,vor_cap));
 // Reserve-Crossing muss auch beim 5-l-Tank sofort gesichert werden.
 fresh();assert(tankstand_quelle_setzen(false,1300,true,5000)==ESP_OK);
 assert(tankstand_manuell(.251,false,tankstand_get().revision)==ESP_OK);
 antwort(BLUEWIRE_RS_OFF,0);antwort(BLUEWIRE_RS_START,100);tankstand_sichern();
 assert(tankstand_get().liter<.25&&!tankstand_get().start_ok);
 tankstand_init();assert(!tankstand_get().start_ok);

 // Fremde/manuell ignorierte Rohwerte werden beim Quellenwechsel nie recycelt.
 fresh();assert(tankstand_manuell(10,true,0)==ESP_OK);tankstand_gewicht(2,true);
 assert(tankstand_get().start_ok); // Manueller Vorrat ignoriert die Waage bis zur Auswahl.
 assert(tankstand_quelle_setzen(true,1300,true,20000)==ESP_OK);assert(!tankstand_get().start_ok);
 tankstand_gewicht(2,true);assert(!tankstand_get().start_ok); // Erst nach Auswahl frisch messen.
 assert(tankstand_quelle_setzen(false,1300,true,20000)==ESP_OK);tankstand_init();
 assert(tankstand_get().bekannt&&!tankstand_get().start_ok&&near(tankstand_get().liter,.838));
 tankstand_erfassen(NULL,BLUEWIRE_RS_RUN);

 // Dichte direkt vor Manuell-Wechsel muss noch unter neuer Kalibrierung
 // ausgewertet werden: 0,85 kg sind bei 835 g/l knapp ueber, bei 900 g/l unter 1 l.
 fresh();assert(tankstand_quelle_setzen(true,1300,true,20000)==ESP_OK);
 tankstand_gewicht(2.15,true);assert(tankstand_get().start_ok);
 cfg.tank_dichte_g_l=900;
 assert(tankstand_quelle_setzen(false,1300,true,20000)==ESP_OK);
 assert(!tankstand_get().start_ok&&near(tankstand_get().liter,.85/.9));
 tankstand_init();assert(!tankstand_get().start_ok);

 // Ungueltige NVS-Metadaten werden nicht als Tankinhalt uebernommen.
 uint32_t falsch=UINT32_MAX;memcpy(blob,&falsch,sizeof(falsch));tankstand_init();assert(!tankstand_get().bekannt);

 betriebslogik_t b={0};betriebsstand_t s={.bus_ok=true,.run_state=BLUEWIRE_RS_OFF};
 assert(betrieb_starten(&b,s));s.tank_gesperrt=true;
 assert(betrieb_kommando(&b,s)==BLUEWIRE_CMD_IDLE); // Reserve faellt zwischen Queue und TX.
 assert(!betrieb_starten(&b,s)&&!betrieb_priming(&b,s,true));
 s.tank_gesperrt=false;assert(betrieb_priming(&b,s,true));s.tank_gesperrt=true;
 betrieb_kommando(&b,s);assert(!b.priming);
 s.run_state=BLUEWIRE_RS_RUN;s.an=true;assert(betrieb_kommando(&b,s)==BLUEWIRE_CMD_IDLE); // Kein Auto-STOP.
 betrieb_stoppen(&b);assert(betrieb_kommando(&b,s)==BLUEWIRE_CMD_STOP);
 puts("OK: Tank: Brutto/Tara, 5-%-Grenze, NVS/Fehler/Neustart, Retry/Überfüllung, Waagenlücken; Heizzyklus und zentrale Start-/Primingsperre");
 puts("OK: 1/5/7,3/20/100-l-Tanks, proportionale Reserve, große Waage, Kapazitätswechsel und konservative Boot-Rundung");
 return 0;
}
