"""Production capacity parser and P4 percentage formatting, without a device."""
from pathlib import Path
import subprocess,tempfile

repo=Path(__file__).resolve().parents[1]
web=(repo/'firmware/main/webserver.c').read_text()
ui=(repo/'firmware/main/ui.c').read_text()

def balanced(text,mark):
    start=text.index(mark);brace=text.index('{',start);depth=0
    for i in range(brace,len(text)):
        if text[i]=='{':depth+=1
        elif text[i]=='}':
            depth-=1
            if not depth:return text[start:i+1]
    raise AssertionError(mark)

helper=balanced(web,'static bool query_hat_schluessel(')
block=balanced(web,'        if (query_hat_schluessel(query, "tank_waage")')
start=ui.index('        if (tank.bekannt && tank.kapazitaet_ml >= 1000)')
end=ui.index('        if (tank.kapazitaet_ml >= 1000 && s_tank_menge_max',start)
display=ui[start:end]
dialog=balanced(ui,'static void tank_aktion_cb(')
c=r'''#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "settings.h"
#include "tankstand.h"
static settings_t cfg={.tank_tara_g=1300,.tank_tara_gueltig=true,.tank_kapazitaet_ml=20000};
static unsigned calls;
static bool fail_save;
settings_t settings_get(void){return cfg;}
esp_err_t tankstand_quelle_setzen(bool w,uint16_t t,bool known,uint32_t cap){
 calls++;if(fail_save)return ESP_FAIL;
 cfg.tank_waage=w;cfg.tank_tara_g=t;cfg.tank_tara_gueltig=known;cfg.tank_kapazitaet_ml=cap;return ESP_OK;
}
esp_err_t tankstand_quelle_waehlen(tank_quelle_t q,const char*id,uint16_t t,bool known,uint32_t cap){
 if(q==TANK_QUELLE_DIREKT&&!tank_waage_id_lesen(id,NULL))return ESP_ERR_INVALID_ARG;
 esp_err_t e=tankstand_quelle_setzen(q!=TANK_QUELLE_MANUELL,t,known,cap);
 if(e==ESP_OK){cfg.tank_quelle=q;snprintf(cfg.tank_waage_id,sizeof(cfg.tank_waage_id),"%s",id);}
 return e;
}
static int httpd_query_key_value(const char*q,const char*k,char*b,size_t n){
 size_t kl=strlen(k);while(*q){const char*end=strchr(q,'&');if(!end)end=q+strlen(q);
 if((size_t)(end-q)>kl&&q[kl]=='='&&!strncmp(q,k,kl)){size_t len=(size_t)(end-q)-kl-1;if(len>=n)return ESP_FAIL;memcpy(b,q+kl+1,len);b[len]=0;return ESP_OK;}
 q=*end?end+1:end;}return ESP_FAIL;
}
'''+helper+r'''
static bool configure(const char*query){bool ok=true;
'''+block+r'''
 return ok;
}
static char label[80];
static void*s_tank_ist=label;
const char*tankstand_sperrtext(tank_sperre_t s){(void)s;return "unknown";}
static void lv_label_set_text(void*o,const char*t){assert(o==label);snprintf(label,sizeof(label),"%s",t);}
static void lv_label_set_text_fmt(void*o,const char*f,...){assert(o==label);va_list a;va_start(a,f);vsnprintf(label,sizeof(label),f,a);va_end(a);}
static void show(tankstand_t tank){
'''+display+r'''
}
// Tankdialog am Display: echter Speichern-Handler mit nachgebildeten LVGL-Feldern.
typedef struct {intptr_t aktion;} lv_event_t;
static int dd,sp_tara,sp_kap,sp_menge;
static void*s_tank_quelle=&dd,*s_tank_tara=&sp_tara,*s_tank_kapazitaet=&sp_kap,*s_tank_menge=&sp_menge,*s_tank_status=label;
static int64_t s_tank_aktion_us,uhr=5000000;
static int64_t esp_timer_get_time(void){return uhr+=2000000;}
static void*lv_event_get_user_data(lv_event_t*e){return (void*)e->aktion;}
static unsigned lv_dropdown_get_selected(void*o){return (unsigned)*(int*)o;}
static int lv_spinbox_get_value(void*o){return *(int*)o;}
static void lv_spinbox_set_value(void*o,int v){*(int*)o=v;}
tankstand_t tankstand_get(void){return (tankstand_t){0};}
esp_err_t tankstand_manuell(double l,bool add,uint32_t rev){(void)l;(void)add;(void)rev;return ESP_OK;}
'''+dialog+r'''
static void dialog_speichern(int quelle,int tara,int kap){dd=quelle;sp_tara=tara;sp_kap=kap;tank_aktion_cb(&(lv_event_t){2});}
int main(void){
 assert(configure("tank_kapazitaet_ml=5000"));assert(calls==1&&cfg.tank_kapazitaet_ml==5000&&!cfg.tank_waage&&cfg.tank_tara_g==1300);
 assert(configure("tank_tara_g=1500"));assert(calls==2&&cfg.tank_kapazitaet_ml==5000&&cfg.tank_tara_g==1500);
 assert(configure("tank_waage=1&tank_tara_g=1000&tank_kapazitaet_ml=100000"));
 assert(calls==3&&cfg.tank_waage&&cfg.tank_tara_g==1000&&cfg.tank_kapazitaet_ml==100000);
 const char *bad[]={"tank_kapazitaet_ml=999","tank_kapazitaet_ml=100001","tank_kapazitaet_ml=5000junk","tank_kapazitaet_ml=50000000000000000000","tank_kapazitaet_ml=","tank_waage=2&tank_kapazitaet_ml=5000","tank_tara_g=-1&tank_kapazitaet_ml=5000"};
 for(size_t i=0;i<sizeof(bad)/sizeof(*bad);i++)assert(!configure(bad[i]));
 assert(calls==3&&cfg.tank_kapazitaet_ml==100000&&cfg.tank_waage);
 assert(configure("other=tank_kapazitaet_ml=5000")&&calls==3);
 fail_save=true;assert(!configure("tank_kapazitaet_ml=5000"));assert(cfg.tank_kapazitaet_ml==100000);
 fail_save=false;
 assert(configure("tank_quelle=2&tank_waage_id=AABBCCDDEEFF&tank_kapazitaet_ml=20000"));
 assert(cfg.tank_quelle==TANK_QUELLE_DIREKT&&!strcmp(cfg.tank_waage_id,"AABBCCDDEEFF"));
 assert(configure("tank_kapazitaet_ml=5000"));assert(cfg.tank_quelle==TANK_QUELLE_DIREKT);
 assert(configure("tank_waage=1&tank_tara_g=1400"));assert(cfg.tank_quelle==TANK_QUELLE_DIREKT);
 unsigned old_calls=calls;
 const char *bad_source[]={"tank_quelle=3","tank_quelle=","tank_quelle=2&tank_waage_id=bad","tank_quelle=2&tank_waage=0","tank_quelle=2&tank_waage_id=aabbccddeeff00"};
 for(size_t i=0;i<sizeof(bad_source)/sizeof(*bad_source);i++)assert(!configure(bad_source[i]));
 assert(calls==old_calls&&cfg.tank_quelle==TANK_QUELLE_DIREKT);
 assert(configure("tank_quelle=1"));assert(cfg.tank_quelle==TANK_QUELLE_MQTT);
 show((tankstand_t){.bekannt=true,.liter=5,.kapazitaet_ml=5000});assert(!strcmp(label,"Tank: 5.000 l (100.0 %)"));
 show((tankstand_t){.bekannt=true,.liter=.25,.kapazitaet_ml=5000});assert(!strcmp(label,"Tank: 0.250 l (5.0 %)"));
 show((tankstand_t){.bekannt=true,.liter=.249,.kapazitaet_ml=5000});assert(!strcmp(label,"Tank: 0.249 l (4.9 %)"));
 show((tankstand_t){.bekannt=true,.liter=5,.kapazitaet_ml=20000});assert(!strcmp(label,"Tank: 5.000 l (25.0 %)"));
 show((tankstand_t){.bekannt=true,.liter=100,.kapazitaet_ml=100000});assert(!strcmp(label,"Tank: 100.000 l (100.0 %)"));
 // Nie eingetragenes Leergewicht: Das Display darf die 0 im Feld nicht bestaetigen.
 cfg=(settings_t){.tank_kapazitaet_ml=20000};old_calls=calls;
 dialog_speichern(TANK_QUELLE_MQTT,0,20000);assert(calls==old_calls&&!cfg.tank_waage&&strstr(label,"Leergewicht"));
 dialog_speichern(TANK_QUELLE_MANUELL,0,5000);assert(calls==old_calls+1&&cfg.tank_kapazitaet_ml==5000&&!cfg.tank_tara_gueltig);
 dialog_speichern(TANK_QUELLE_MQTT,2400,5000);assert(cfg.tank_waage&&cfg.tank_tara_gueltig&&cfg.tank_tara_g==2400);
 dialog_speichern(TANK_QUELLE_MQTT,0,5000);assert(cfg.tank_tara_gueltig&&cfg.tank_tara_g==0);
 puts("OK: Tankkapazität: echter Settings-Parser, reine/atomare Änderungen, Grenzen/Fehler; P4-Prozent bei 5/20/100 l");
}
'''
with tempfile.TemporaryDirectory() as tmp:
 p=Path(tmp);(p/'test.c').write_text(c)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
 '-I'+str(repo/'tests/stubs'),'-I'+str(repo/'firmware/main'),str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
assert 'max >= 100000 ? 6 : 5, max >= 100000 ? 3 : 2' in ui
assert 'lv_spinbox_set_range(s_tank_kapazitaet, 1000, 100000)' in ui
