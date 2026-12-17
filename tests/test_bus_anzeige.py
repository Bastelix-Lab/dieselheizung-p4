"""Execute the production P4 telemetry block with stale and fresh ECU data."""
from pathlib import Path
import subprocess,tempfile
repo=Path(__file__).resolve().parents[1]
ui=(repo/'firmware/main/ui.c').read_text()
a=ui.index('    if (bus_ok) {\n        lv_label_set_text_fmt(s_val_spannung')
# Only telemetry belongs to this fixture; automation refresh is tested separately.
b=ui.index('\n    if (s_seiten[s_seite_idx] == s_screen_automatik)',a)
code=r'''#include <assert.h>
#include <stdbool.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "heater_state.h"
typedef struct {char text[64];} label_t;
static label_t labels[5];
static label_t *s_val_spannung=&labels[0],*s_val_luefter=&labels[1],*s_val_hx=&labels[2],*s_val_pumpe=&labels[3],*s_val_gluehkerze=&labels[4];
static heater_state_t s;
static void lv_label_set_text(label_t*l,const char*t){snprintf(l->text,sizeof(l->text),"%s",t);}
static void lv_label_set_text_fmt(label_t*l,const char*f,...){va_list a;va_start(a,f);vsnprintf(l->text,sizeof(l->text),f,a);va_end(a);}
static void update(bool bus_ok){
'''+ui[a:b]+r'''
}
int main(void){
 s=(heater_state_t){.voltage_dV=90,.fan_rpm=2222,.hx_temp_C=59,.pump_dHz=16,.glow_current_cA=125};
 update(true);assert(!strcmp(labels[0].text,"9.0 V"));assert(!strcmp(labels[2].text,"59 °C"));
 update(false);for(unsigned i=0;i<5;i++)assert(!strcmp(labels[i].text,"--"));
 assert(s.voltage_dV==90&&s.fan_rpm==2222&&s.hx_temp_C==59); // Diagnosezustand bleibt erhalten.
 s=(heater_state_t){0};update(true);
 assert(!strcmp(labels[0].text,"0.0 V"));assert(!strcmp(labels[1].text,"0"));
 assert(!strcmp(labels[2].text,"0 °C"));assert(!strcmp(labels[3].text,"0.0 Hz"));assert(!strcmp(labels[4].text,"0.00 A"));
 puts("OK: Produktions-P4-Anzeige: alte Heizungswerte ausgeblendet, Diagnose erhalten, echte Nullwerte nach Bus-Rückkehr sichtbar");
}
'''
with tempfile.TemporaryDirectory() as tmp:
 p=Path(tmp);(p/'test.c').write_text(code)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-I'+str(repo/'firmware/main'),'-I'+str(repo/'firmware/components/bluewire/include'),str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
# Avoid missing-glyph boxes in the fixed-frequency hero as well as telemetry cards.
assert 'else lv_label_set_text(s_lbl_ist, "--");' in ui
assert 'bus_ok ? bluewire_runstate_name(s.run_state) : "Keine Antwort"' in ui
for size in [28,64]:
 assert '/* U+002D' in (repo/f'firmware/main/fonts/font_de_{size}.c').read_text()

# The actual dropdown-refresh helper must preserve the user's selected source.
a=ui.index('static void tank_sprache_auffrischen(void)')
b=ui.index('\n}',a)+2
helper=ui[a:b]
code=r'''#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
static int token;
static void *s_tank_dialog=&token,*s_tank_quelle=&token;
static unsigned selected=1,updates;
static bool english;
static const char *options;
static const char *ui_tr(const char*t){assert(!strcmp(t,"Manuell\nHome Assistant / MQTT\nDirektwaage (Web-Auswahl)"));return english?"Manual\nHome Assistant / MQTT\nDirect scale (Web selection)":t;}
static uint32_t lv_dropdown_get_selected(void*p){assert(p==s_tank_quelle);return selected;}
static void lv_dropdown_set_options(void*p,const char*t){assert(p==s_tank_quelle);options=t;selected=0;updates++;}
static void lv_dropdown_set_selected(void*p,uint32_t n){assert(p==s_tank_quelle);selected=n;}
'''+helper+r'''
int main(void){
 tank_sprache_auffrischen();assert(selected==1&&!strcmp(options,"Manuell\nHome Assistant / MQTT\nDirektwaage (Web-Auswahl)"));
 english=true;tank_sprache_auffrischen();assert(selected==1&&!strcmp(options,"Manual\nHome Assistant / MQTT\nDirect scale (Web selection)"));
 selected=2;english=false;tank_sprache_auffrischen();assert(selected==2);
 selected=0;english=false;tank_sprache_auffrischen();assert(selected==0&&!strcmp(options,"Manuell\nHome Assistant / MQTT\nDirektwaage (Web-Auswahl)"));
 s_tank_dialog=NULL;tank_sprache_auffrischen();assert(updates==4);
}
'''
with tempfile.TemporaryDirectory() as tmp:
 p=Path(tmp);(p/'test.c').write_text(code)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
print('OK: Produktions-Tankdialog: Sprachwechsel erhaelt Auswahl, geschlossener Dialog wird nicht angefasst')
