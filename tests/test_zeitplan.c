#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static time_t uhr;
static time_t test_time(time_t *out) { if(out)*out=uhr;return uhr; }
#define time test_time
#include "../firmware/main/zeitplan.c"
#undef time

static int64_t gespeichert;
static bool speicher_defekt;
static bool lokale_automatik;
settings_t settings_get(void){return (settings_t){.automatik_aktiv=lokale_automatik};}
static int starts, stops;
static heater_state_t hz;
static zeitplan_t konfiguration[4];
size_t strlcpy(char *d,const char*s,size_t n){size_t l=strlen(s);if(n){size_t k=l<n-1?l:n-1;memcpy(d,s,k);d[k]=0;}return l;}
esp_err_t nvs_open(const char*n,int m,nvs_handle_t*h){(void)n;(void)m;*h=1;return ESP_OK;}
esp_err_t nvs_get_blob(nvs_handle_t h,const char*k,void*b,size_t*n){(void)h;(void)k;memcpy(b,konfiguration,*n);return ESP_OK;}
esp_err_t nvs_set_blob(nvs_handle_t h,const char*k,const void*b,size_t n){(void)h;(void)k;memcpy(konfiguration,b,n);return ESP_OK;}
esp_err_t nvs_get_i64(nvs_handle_t h,const char*k,int64_t*v){(void)h;(void)k;*v=gespeichert;return ESP_OK;}
esp_err_t nvs_set_i64(nvs_handle_t h,const char*k,int64_t v){(void)h;(void)k;if(speicher_defekt)return ESP_FAIL;gespeichert=v;return ESP_OK;}
esp_err_t nvs_commit(nvs_handle_t h){(void)h;return speicher_defekt?ESP_FAIL:ESP_OK;}
void nvs_close(nvs_handle_t h){(void)h;}
bool zeit_gueltig(void){return true;}
bool controller_post_start_plan(uint8_t soll){(void)soll;assert(gespeichert>uhr);starts++;hz.run_state=BLUEWIRE_RS_RUN;hz.on=true;return true;}
bool controller_post_cmd(controller_cmd_t cmd){assert(cmd==CTRL_CMD_STOP_PLAN);stops++;return true;}
controller_bus_t controller_bus_state(void){return CTRL_BUS_OK;}
heater_state_t heater_state_snapshot(void){return hz;}
static time_t um(int h,int m){struct tm t={.tm_year=126,.tm_mon=9,.tm_mday=19,.tm_hour=h,.tm_min=m,.tm_isdst=-1};return mktime(&t);}
static void tick(int h,int m){uhr=um(h,m);pruefen();}
static void reset(void){
 lokale_automatik=false;
 starts=stops=0;gespeichert=0;s_plan_bis=0;s_erster=true;s_letzter_start=0;s_manuell=false;
 speicher_defekt=false;hz=(heater_state_t){0};memset(konfiguration,0,sizeof(konfiguration));
 konfiguration[0]=(zeitplan_t){true,ZEITPLAN_TAG(1),6,0,7,30,22};zeitplan_init();
}
int main(void){
 setenv("TZ","CET-1CEST,M3.5.0,M10.5.0/3",1);tzset();
 reset();tick(5,59);tick(6,0);assert(starts==1);tick(7,30);assert(stops==1);
 reset();tick(5,59);tick(6,0);s_plan_bis=0;s_erster=true;zeitplan_init();tick(7,30);assert(stops==1);
 puts("OK: Gespeicherte Abschaltfrist ueberlebt Neustart in Ausschaltminute");
 reset();tick(5,59);tick(6,0);tick(7,31);assert(stops==1);
 puts("OK: Uebersprungene Ausschaltminute wird nachgeholt");
 reset();konfiguration[0].aus_std=8;konfiguration[0].aus_min=0;
 konfiguration[1]=(zeitplan_t){true,ZEITPLAN_TAG(1),7,0,9,0,23};zeitplan_init();
 tick(5,59);tick(6,0);tick(7,0);tick(8,0);assert(starts==2);assert(stops==0);tick(9,0);assert(stops==1);
 puts("OK: Ueberlappende Plaene stoppen erst am gemeinsamen Ende");
 reset();tick(5,59);tick(6,0);zeitplan_manuell_uebersteuern();tick(6,30);tick(7,30);assert(stops==0);assert(gespeichert==0);
 puts("OK: Manuelle Uebersteuerung hebt Plan-Abschaltfrist auf");
 reset();tick(6,0);tick(6,0);assert(starts==0);
 reset();tick(5,59);speicher_defekt=true;tick(6,0);assert(starts==0);
 puts("OK: Kein nachtraeglicher Boot-Start, kein Plan-Start ohne speicherbare Abschaltfrist");
 reset();tick(5,59);tick(6,0);assert(starts==1&&gespeichert>0);
 lokale_automatik=true;tick(6,10);assert(gespeichert==0&&s_plan_bis==0);
 tick(7,30);assert(stops==0);lokale_automatik=false;tick(7,31);assert(stops==0);
 reset();tick(5,59);lokale_automatik=true;tick(6,0);assert(starts==0);
 lokale_automatik=false;tick(6,1);tick(6,2);assert(starts==0);
 puts("OK: Lokale Automatik pausiert Plaene, verwirft alte Stopfrist und holt keinen Start nach");
 char text[48];
 assert(!strcmp(zeitplan_tage_text_lang(ZEITPLAN_ALLE,text,sizeof(text),LANG_EN),"daily"));
 assert(!strcmp(zeitplan_tage_text_lang(ZEITPLAN_WERKTAGS,text,sizeof(text),LANG_EN),"Mon-Fri"));
 assert(!strcmp(zeitplan_tage_text_lang(ZEITPLAN_TAG(0)|ZEITPLAN_TAG(1),text,sizeof(text),LANG_EN),"Mon Sun"));
 assert(!strcmp(zeitplan_tage_text(ZEITPLAN_TAG(0)|ZEITPLAN_TAG(1),text,sizeof(text)),"Mo So"));
 char canary='X';zeitplan_tage_text_lang(2,&canary,0,LANG_EN);assert(canary=='X');
 reset();tick(5,59);int old_starts=starts,old_stops=stops;
 assert(zeitplan_naechster_text_lang(text,sizeof(text),LANG_EN)&&!strcmp(text,"Mon 06:00 on"));
 assert(zeitplan_naechster_text(text,sizeof(text))&&!strcmp(text,"Mo 06:00 ein"));
 assert(starts==old_starts&&stops==old_stops);
 puts("OK: Englische Zeitplananzeige, kleine Puffer, deutsche API und Schaltlogik unverändert");
}
