"""Run the real LVGL editor callbacks with tiny UI/NVS stubs on the host."""
from pathlib import Path
import re
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
source = (repo / 'firmware/main/ui.c').read_text()


def function(name):
    m = re.search(r'^static [^\n]+\b' + name + r'\([^\n]*\) \{', source, re.M)
    assert m, name
    pos = m.end()
    depth = 1
    while depth:
        if source[pos] == '{':
            depth += 1
        elif source[pos] == '}':
            depth -= 1
        pos += 1
    return source[m.start():pos]


names = ['automatik_entwurf_veraltet', 'automatik_entwurf_laden', 'automatik_auffrischen',
         'automatik_aktiv_cb', 'automatik_stellen_cb', 'automatik_sichern_cb', 'automatik_verwerfen_cb']
code = r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#define CTRL_SOLL_MIN 8
#define CTRL_SOLL_MAX 35
#define ESP_OK 0
#define HEIZ_MODUS_THERMOSTAT 0
typedef struct {char text[256];} lv_obj_t;
typedef struct {intptr_t code;} lv_event_t;
typedef struct {bool automatik_aktiv;uint8_t automatik_ein_c,automatik_aus_c;int heiz_modus;} settings_t;
typedef enum { AUTOMATIK_AUS,AUTOMATIK_WARTE_DATEN,AUTOMATIK_BEREIT,AUTOMATIK_HEIZT,
 AUTOMATIK_MIN_LAUF,AUTOMATIK_NACHLAUF,AUTOMATIK_PAUSE,AUTOMATIK_TANK,AUTOMATIK_FEHLER,AUTOMATIK_WARTUNG } phase_t;
typedef struct {phase_t phase;uint32_t rest_s;} automatik_status_t;
static lv_obj_t screen,aktiv,ein,aus,status,hinweis;
static lv_obj_t *s_screen_automatik=&screen,*s_auto_aktiv=&aktiv,*s_auto_ein=&ein,
 *s_auto_aus=&aus,*s_auto_status=&status,*s_auto_hinweis=&hinweis;
static bool s_auto_edit_aktiv,s_auto_edit_dirty,s_auto_basis_aktiv;
static uint8_t s_auto_edit_ein,s_auto_edit_aus,s_auto_basis_ein,s_auto_basis_aus;
static settings_t cfg={false,12,15,0};
static automatik_status_t runtime;
static int writes,save_error;
static settings_t settings_get(void){return cfg;}
static int settings_set_automatik(bool aktiv,uint8_t ein,uint8_t aus){
 writes++;if(save_error)return -1;
 assert(ein>=8&&ein<aus&&aus<=35);
 cfg.automatik_aktiv=aktiv;cfg.automatik_ein_c=ein;cfg.automatik_aus_c=aus;return ESP_OK;
}
static automatik_status_t controller_automatik_status(void){return runtime;}
static void *lv_event_get_user_data(lv_event_t *e){return (void*)e->code;}
static void lv_label_set_text(lv_obj_t *o,const char *t){snprintf(o->text,sizeof(o->text),"%s",t);}
static void lv_label_set_text_fmt(lv_obj_t *o,const char *fmt,...){va_list a;va_start(a,fmt);vsnprintf(o->text,sizeof(o->text),fmt,a);va_end(a);}
static int lv_color_hex(int x){return x;}
static lv_obj_t *lv_obj_get_parent(lv_obj_t *o){return o;}
static void lv_obj_set_style_bg_color(lv_obj_t *o,int c,int s){(void)o;(void)c;(void)s;}
'''
code += '\n'.join(function(n) for n in names)
code += r'''
static void step(int n){lv_event_t e={n};automatik_stellen_cb(&e);}
int main(void){
 automatik_auffrischen();assert(!s_auto_edit_dirty&&s_auto_edit_ein==12&&s_auto_edit_aus==15);
 // Editing/painting never writes flash, and never changes active settings.
 automatik_aktiv_cb(NULL);step(1);assert(writes==0&&!cfg.automatik_aktiv&&s_auto_edit_aktiv&&s_auto_edit_ein==13);
 for(int i=0;i<100;i++)automatik_auffrischen();assert(s_auto_edit_dirty&&writes==0&&s_auto_edit_ein==13);
 automatik_sichern_cb(NULL);assert(writes==1&&cfg.automatik_aktiv&&cfg.automatik_ein_c==13&&!s_auto_edit_dirty);
 // Strict ordered thresholds and supported endpoints.
 for(int i=0;i<100;i++)step(1);assert(s_auto_edit_ein==14);
 for(int i=0;i<100;i++)step(2);assert(s_auto_edit_aus==15);
 for(int i=0;i<100;i++)step(0);assert(s_auto_edit_ein==8);
 for(int i=0;i<100;i++)step(3);assert(s_auto_edit_aus==35);
 assert(writes==1);automatik_verwerfen_cb(NULL);assert(s_auto_edit_ein==13&&s_auto_edit_aus==15&&!s_auto_edit_dirty);
 // External manual stop cannot be overwritten by a stale draft.
 step(0);cfg.automatik_aktiv=false;automatik_auffrischen();assert(strstr(hinweis.text,"Einstellungen geändert"));
 automatik_sichern_cb(NULL);assert(writes==1&&!cfg.automatik_aktiv);
 automatik_verwerfen_cb(NULL);assert(!s_auto_edit_aktiv&&!s_auto_edit_dirty);
 // Explicit enable in Fixed-Hz must explain rejection and not write NVS.
 cfg.heiz_modus=1;automatik_aktiv_cb(NULL);automatik_sichern_cb(NULL);
 assert(writes==1&&strstr(hinweis.text,"Thermostat"));
 cfg.heiz_modus=0;save_error=1;automatik_sichern_cb(NULL);
 assert(writes==2&&s_auto_edit_dirty&&!cfg.automatik_aktiv&&strstr(hinweis.text,"nicht gespeichert"));
 save_error=0;automatik_sichern_cb(NULL);assert(writes==3&&cfg.automatik_aktiv&&!s_auto_edit_dirty);
 // Status is live state, not the edited enable switch; timer stays readable.
 runtime=(automatik_status_t){AUTOMATIK_PAUSE,123};automatik_auffrischen();assert(strstr(status.text,"123 s"));
 runtime.phase=AUTOMATIK_TANK;automatik_auffrischen();assert(strstr(status.text,"Tankvorrat"));
 runtime.phase=AUTOMATIK_FEHLER;automatik_auffrischen();assert(strstr(status.text,"Fehler"));
 puts("OK: echte Automatik-Displaycallbacks, Grenzwerte, persistentes Speichern, verworfene Entwuerfe, manueller Stoppkonflikt, Modussperre, Speicherfehler und Laufstatus");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp)
    (path / 'ui.c').write_text(code)
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-Wno-misleading-indentation',
                    '-fsanitize=address,undefined', '-g', str(path / 'ui.c'), '-o', str(path / 'ui')], check=True)
    subprocess.run([str(path / 'ui')], check=True)
