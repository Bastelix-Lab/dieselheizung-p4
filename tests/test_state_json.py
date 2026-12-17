"""Produktions-JSON mit echtem cJSON, Grenzlaenge und veralteten Messwerten."""
from pathlib import Path
import tempfile, subprocess, os, re
repo=Path(__file__).resolve().parents[1]
idf=Path(os.environ.get('IDF_PATH',str(Path.home()/'esp/esp-idf-5.5')))
cjson=idf/'components/json/cJSON'
if not (cjson/'cJSON.c').exists():
 print('SKIP: JSON-Integration braucht das cJSON der installierten ESP-IDF.');raise SystemExit()
s=(repo/'firmware/main/webserver.c').read_text()
cap=int(re.search(r'#define STATE_JSON_MAX (\d+)',s)[1])
code=s[s.index('static int state_json_bauen('):s.index('static esp_err_t api_state_get(')]
source=r'''#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "cJSON.h"
#include "heater_state.h"
#include "settings.h"
#include "controller.h"
#include "automatik.h"
#include "zeit.h"
#include "raumtemp.h"
#include "tankstand.h"
static int64_t now=1000000;
static language_t lang;
static bool bus_available=true;
static uint32_t capacity=20000;
static double fuel_liter=7.62/.835;
raumtemp_stand_t raumtemp_stand(void){return (raumtemp_stand_t){.quelle=RAUMTEMP_QUELLE_LOKAL};}
static int64_t esp_timer_get_time(void){return now;}
raumtemp_lokalwerte_t raumtemp_lokalwerte(void){return (raumtemp_lokalwerte_t){.temperatur_ok=now<61000000,.temperatur_dC=183,.feuchte_ok=now<61000000,.feuchte=63};}
tankstand_t tankstand_get(void){return (tankstand_t){.bekannt=true,.quelle=TANK_QUELLE_MQTT,.waage=true,.start_ok=tank_reserve_frei(true,fuel_liter,capacity),.kapazitaet_ml=capacity,.waage_frisch=now<181000000,.gewicht_us=1000000,.brutto_kg=8.92,.netto_kg=7.62,.liter=fuel_liter,.revision=UINT32_MAX,.zyklus_bekannt=true,.zyklus_luecken_s=3};}
heater_state_t heater_state_snapshot(void){return (heater_state_t){.run_state=5,.on=true,.temp_gueltig=true,.ist_dC=211,.soll_temp=22,.voltage_dV=65535,.fan_rpm=65535,.hx_temp_C=65535,.glow_current_cA=65535,.glow_voltage_dV=65535,.fan_voltage_dV=65535,.pump_dHz=52,.error=255,.temp_alter_s=UINT32_MAX,.temp_quelle="Kueche mit langem Namen"};}
settings_t settings_get(void){return (settings_t){.language=lang,.language_revision=UINT32_MAX,.heiz_modus=0,.pumpe_ml1000_dml=220,.tank_dichte_g_l=835,.tank_kapazitaet_ml=capacity};}
verbrauch_t heater_state_verbrauch(void){return (verbrauch_t){.huebe=5760,.bekannt=true,.letzter_us=1000000,.letzte_dHz=16};}
tankgewicht_t heater_state_tank(void){return (tankgewicht_t){.netto_kg=8.92,.gueltig=true,.stand_us=1000000};}
const char *mqtt_tank_topic(void){return "dieselheizung/123abc/tank/gewicht_kg";}
bool zeit_jetzt(struct tm *t){*t=(struct tm){.tm_wday=6,.tm_mday=31,.tm_mon=9,.tm_hour=23,.tm_min=59};return true;}
const char *zeit_wochentag_kurz(int n){(void)n;return "Sa";}
zeit_quelle_t zeit_quelle(void){return ZEIT_QUELLE_NTP;}
const char *zeit_quelle_name(zeit_quelle_t n){(void)n;return "Zeitserver";}
bool zeit_rtc_vorhanden(void){return true;}
bool zeit_rtc_temperatur(float *t){*t=25;return true;}
controller_bus_t controller_bus_state(void){return bus_available?CTRL_BUS_OK:CTRL_BUS_STILL;}
bool controller_start_moeglich(void){return false;}
bool controller_priming_aktiv(void){return false;}
bool controller_wartung_aktiv(void){return false;}
automatik_status_t controller_automatik_status(void){return (automatik_status_t){.phase=9,.rest_s=UINT32_MAX};}
'''+code+r'''
int main(void){
 char json[CAP];int n=state_json_bauen(json,sizeof(json));assert(n>0 && n<CAP);
 cJSON *d=cJSON_Parse(json);assert(d);
 cJSON *v=cJSON_GetObjectItem(d,"verbrauch"),*t=cJSON_GetObjectItem(d,"tank");
 assert(fabs(cJSON_GetObjectItem(v,"l_h")->valuedouble-.12672)<1e-9);
 assert(cJSON_IsFalse(cJSON_GetObjectItem(d,"automatik_aktiv")));
 assert(cJSON_GetObjectItem(d,"automatik_status")->valueint==9);
 assert(cJSON_GetObjectItem(d,"automatik_rest_s")->valuedouble==UINT32_MAX);
 assert(fabs(cJSON_GetObjectItem(v,"liter")->valuedouble-.12672)<1e-9);
 assert(fabs(cJSON_GetObjectItem(t,"liter")->valuedouble-7.62/.835)<1e-8);
 assert(cJSON_IsTrue(cJSON_GetObjectItem(t,"gueltig")));
 assert(cJSON_GetObjectItem(t,"quelle")->valueint==1);
 assert(!cJSON_GetObjectItem(d,"waagen"));
 assert(cJSON_GetObjectItem(d,"intern_temp")->valuedouble==18.3);
 assert(cJSON_GetObjectItem(d,"intern_feuchte")->valueint==63);
 assert(!strcmp(cJSON_GetObjectItem(d,"language")->valuestring,"de"));
 assert(cJSON_GetObjectItem(d,"temp_source")->valueint==2);
 assert(!strcmp(cJSON_GetObjectItem(d,"run_text")->valuestring,"Läuft"));
 cJSON_Delete(d);
 lang=LANG_EN;assert(state_json_bauen(json,sizeof(json))>0);d=cJSON_Parse(json);assert(d);
 assert(!strcmp(cJSON_GetObjectItem(d,"language")->valuestring,"en"));
 assert(!strcmp(cJSON_GetObjectItem(d,"run_text")->valuestring,"Läuft")); // alter App-Kontrakt
 cJSON_Delete(d);
 capacity=5000;fuel_liter=5;assert(state_json_bauen(json,sizeof(json))>0);d=cJSON_Parse(json);assert(d);
 t=cJSON_GetObjectItem(d,"tank");assert(cJSON_GetObjectItem(t,"kapazitaet_l")->valuedouble==5);
 assert(cJSON_GetObjectItem(t,"prozent")->valuedouble==100);cJSON_Delete(d);
 fuel_liter=.25;assert(state_json_bauen(json,sizeof(json))>0);d=cJSON_Parse(json);assert(d);
 t=cJSON_GetObjectItem(d,"tank");assert(cJSON_GetObjectItem(t,"prozent")->valuedouble==5);
 assert(cJSON_IsTrue(cJSON_GetObjectItem(t,"start_ok")));cJSON_Delete(d);
 fuel_liter=.249;assert(state_json_bauen(json,sizeof(json))>0);d=cJSON_Parse(json);assert(d);
 assert(cJSON_IsFalse(cJSON_GetObjectItem(cJSON_GetObjectItem(d,"tank"),"start_ok")));cJSON_Delete(d);
 capacity=100000;fuel_liter=100;assert(state_json_bauen(json,sizeof(json))>0);d=cJSON_Parse(json);assert(d);
 t=cJSON_GetObjectItem(d,"tank");assert(cJSON_GetObjectItem(t,"kapazitaet_l")->valuedouble==100);
 assert(cJSON_GetObjectItem(t,"prozent")->valuedouble==100);cJSON_Delete(d);
 capacity=20000;fuel_liter=7.62/.835;
 bus_available=false;assert(state_json_bauen(json,sizeof(json))>0);d=cJSON_Parse(json);assert(d);
 assert(cJSON_IsFalse(cJSON_GetObjectItem(d,"bus_ok")));
 assert(cJSON_GetObjectItem(d,"voltage")->valuedouble==6553.5); // Legacy-App-Kontrakt bleibt numerisch.
 assert(cJSON_GetObjectItem(d,"fan_rpm")->valuedouble==65535);
 assert(cJSON_IsNull(cJSON_GetObjectItem(cJSON_GetObjectItem(d,"verbrauch"),"l_h")));
 assert(cJSON_GetObjectItem(d,"intern_temp")->valuedouble==18.3);cJSON_Delete(d);
 bus_available=true;
 now+=181000000;assert(state_json_bauen(json,sizeof(json))>0);d=cJSON_Parse(json);assert(d);
 v=cJSON_GetObjectItem(d,"verbrauch");t=cJSON_GetObjectItem(d,"tank");
 assert(cJSON_IsNull(cJSON_GetObjectItem(v,"l_h")));
 assert(cJSON_IsTrue(cJSON_GetObjectItem(t,"gueltig")));
 assert(cJSON_IsFalse(cJSON_GetObjectItem(t,"waage_frisch")));
 assert(cJSON_IsNull(cJSON_GetObjectItem(d,"intern_temp")));
 assert(cJSON_GetObjectItem(t,"liter"));cJSON_Delete(d);
 printf("OK: Produktions-JSON mit echtem cJSON: %d/%d Byte, Literformeln und veraltete Werte\n",n,CAP);
}
'''
source=source.replace('CAP',str(cap))
with tempfile.TemporaryDirectory() as d:
 path=Path(d);(path/'test.c').write_text(source)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-I'+str(cjson),'-I'+str(repo/'tests/stubs'),'-I'+str(repo/'firmware/main'),'-I'+str(repo/'firmware/components/bluewire/include'),str(path/'test.c'),str(cjson/'cJSON.c'),str(repo/'firmware/main/verbrauch.c'),str(repo/'firmware/components/bluewire/bluewire.c'),'-lm','-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)
