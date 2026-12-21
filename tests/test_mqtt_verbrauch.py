"""Tatsaechliche MQTT-Discovery und State-Payload mit echtem cJSON pruefen."""
from pathlib import Path
import os,subprocess,tempfile
repo=Path(__file__).resolve().parents[1]
idf=Path(os.environ.get('IDF_PATH',str(Path.home()/'esp/esp-idf-5.5')))
cjson=idf/'components/json/cJSON'
if not (cjson/'cJSON.c').exists():
 print('SKIP: MQTT-Integration braucht cJSON der installierten ESP-IDF.');raise SystemExit()
s=(repo/'firmware/main/mqtt.c').read_text()
a=s[s.index('static void disc_climate_senden('):s.index('static void discovery_publizieren(')]
b=s[s.index('static void state_publizieren('):s.index('// Discovery-Neuaufbau')]
source=r'''#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "cJSON.h"
#include "settings.h"
#include "heater_state.h"
#include "controller.h"
#include "tankstand.h"
#include "raumtemp.h"
static char s_id[]="dieselheizung-123abc",s_base[]="dieselheizung/123abc";
static void *s_client;
static int64_t now=1000000;
static cJSON *gesendet;
static unsigned entdeckt, climate_entdeckt;
static bool bus_available=true, zero_telemetry;
static uint32_t capacity=20000;
static double fuel_liter=.8;
static int64_t esp_timer_get_time(void){return now;}
raumtemp_lokalwerte_t raumtemp_lokalwerte(void){return (raumtemp_lokalwerte_t){.temperatur_ok=now<61000000,.temperatur_dC=183,.feuchte_ok=now<61000000,.feuchte=63};}
tankstand_t tankstand_get(void){return (tankstand_t){.bekannt=true,.start_ok=tank_reserve_frei(true,fuel_liter,capacity),.kapazitaet_ml=capacity,.liter=fuel_liter,.zyklus_teilweise=true};}
bool controller_start_moeglich(void){return false;}
static struct {char version[32];} app={"2026.10.31-test5"};
#define esp_app_get_description() (&app)
static void disc_senden(const char *typ,const char *objekt,const char *json){
 cJSON *o=cJSON_Parse(json);assert(o);
 if(!strcmp(typ,"climate")){
  assert(!strcmp(objekt,"climate")&&!cJSON_GetObjectItem(o,"avty_t"));
  assert(!strcmp(cJSON_GetObjectItem(o,"availability_mode")->valuestring,"all"));
  cJSON *av=cJSON_GetObjectItem(o,"availability");assert(cJSON_GetArraySize(av)==2);
  assert(!strcmp(cJSON_GetObjectItem(cJSON_GetArrayItem(av,0),"topic")->valuestring,"dieselheizung/123abc/status"));
  assert(strstr(cJSON_GetObjectItem(cJSON_GetArrayItem(av,1),"value_template")->valuestring,"value_json.bus_ok"));
  cJSON_Delete(o);climate_entdeckt++;return;
 }
 assert(!strcmp(typ,"sensor"));
 assert(cJSON_GetObjectItem(o,"expire_after")->valueint==15);
 if(!strncmp(objekt,"intern_",7)){
  assert(!strcmp(cJSON_GetObjectItem(o,"availability_mode")->valuestring,"all"));
  cJSON *av=cJSON_GetObjectItem(o,"availability");assert(cJSON_GetArraySize(av)==2);
  assert(strstr(cJSON_GetObjectItem(cJSON_GetArrayItem(av,1),"value_template")->valuestring,"is number"));
 }else assert(!strcmp(cJSON_GetObjectItem(o,"availability_topic")->valuestring,"dieselheizung/123abc/status"));
 cJSON *dev=cJSON_GetObjectItem(o,"device");assert(dev);
 assert(!strcmp(cJSON_GetObjectItem(dev,"manufacturer")->valuestring,"Bastelix-Lab"));
 assert(!strcmp(cJSON_GetArrayItem(cJSON_GetObjectItem(dev,"identifiers"),0)->valuestring,s_id));
 if(!strcmp(objekt,"diesel_aktuell")){
  assert(!strcmp(cJSON_GetObjectItem(o,"unit_of_measurement")->valuestring,"L/h"));
  assert(!strcmp(cJSON_GetObjectItem(o,"device_class")->valuestring,"volume_flow_rate"));
  assert(!strcmp(cJSON_GetObjectItem(o,"state_class")->valuestring,"measurement"));
 }else if(!strncmp(objekt,"intern_",7)){
  assert(!strcmp(cJSON_GetObjectItem(o,"state_class")->valuestring,"measurement"));
 }else{
  assert(!strcmp(objekt,"diesel_seit_start"));
  assert(!strcmp(cJSON_GetObjectItem(o,"unit_of_measurement")->valuestring,"L"));
  assert(!cJSON_GetObjectItem(o,"state_class"));
 }
 cJSON_Delete(o);entdeckt++;
}
static int esp_mqtt_client_publish(void *client,const char *topic,const char *json,int len,int qos,int retain){
 (void)client;(void)len;(void)qos;assert(!retain);
 assert(!strcmp(topic,"dieselheizung/123abc/state"));
 cJSON_Delete(gesendet);gesendet=cJSON_Parse(json);assert(gesendet);return 1;
}
heater_state_t heater_state_snapshot(void){return (heater_state_t){.run_state=zero_telemetry?0:5,.on=!zero_telemetry,.temp_gueltig=true,.ist_temp=21,.soll_temp=22,.voltage_dV=zero_telemetry?0:117,.fan_rpm=zero_telemetry?0:1900,.hx_temp_C=zero_telemetry?0:155,.pump_dHz=zero_telemetry?0:16,.error=zero_telemetry?0:3};}
settings_t settings_get(void){return (settings_t){.heiz_modus=0,.pumpe_ml1000_dml=220,.tank_kapazitaet_ml=capacity};}
verbrauch_t heater_state_verbrauch(void){return (verbrauch_t){.bekannt=true,.huebe=5760,.letzte_dHz=16,.letzter_us=1000000};}
const char *settings_heiz_modus_name(heiz_modus_t m){(void)m;return "Thermostat";}
bool raumtemp_feuchte(uint8_t *n){(void)n;return false;}
#define FF_AKKU_WARN_MV 3000
static bool s_akku_bekannt, s_disc_neu, akku_da;
static uint16_t akku_wert=3340;
void raumtemp_regelfuehler(char *id,size_t len){snprintf(id,len,"%s","f2b64d6ec170");}
bool ble_empfang_akku(const char *id,uint16_t *mV){assert(!strcmp(id,"f2b64d6ec170"));if(!akku_da)return false;*mV=akku_wert;return true;}
controller_bus_t controller_bus_state(void){return bus_available?CTRL_BUS_OK:CTRL_BUS_STILL;}
'''+a+b+r'''
int main(void){
 disc_climate_senden("{\"avty_t\":\"old-status\",\"dev\":{\"ids\":[\"dieselheizung-123abc\"]}}");assert(climate_entdeckt==1);
 disc_verbrauch_sensor(false);disc_verbrauch_sensor(true);disc_interner_sensor(false);disc_interner_sensor(true);assert(entdeckt==4);
 state_publizieren();
 assert(fabs(cJSON_GetObjectItem(gesendet,"verbrauch_l_h")->valuedouble-.12672)<1e-9);
 assert(fabs(cJSON_GetObjectItem(gesendet,"verbrauch_liter")->valuedouble-.12672)<1e-9);
 assert(cJSON_GetObjectItem(gesendet,"pumpenmenge_ml_1000")->valuedouble==22);
 assert(cJSON_GetObjectItem(gesendet,"soll")->valueint==22);
 assert(cJSON_GetObjectItem(gesendet,"intern_temp")->valuedouble==18.3);
 assert(cJSON_GetObjectItem(gesendet,"intern_feuchte")->valueint==63);
 assert(cJSON_IsFalse(cJSON_GetObjectItem(gesendet,"tank_start_ok")));
 assert(cJSON_IsFalse(cJSON_GetObjectItem(gesendet,"start_ok")));
 // Ohne Akkuspannung des Regelfuehlers (am USB, WLAN-Fuehler) keine Akku-Werte.
 assert(!cJSON_GetObjectItem(gesendet,"raum_akku_v")&&!cJSON_GetObjectItem(gesendet,"raum_akku_schwach"));
 assert(!s_akku_bekannt&&!s_disc_neu);
 akku_da=true;state_publizieren();
 assert(fabs(cJSON_GetObjectItem(gesendet,"raum_akku_v")->valuedouble-3.34)<1e-9);
 assert(cJSON_IsFalse(cJSON_GetObjectItem(gesendet,"raum_akku_schwach")));
 assert(s_akku_bekannt&&s_disc_neu);
 akku_wert=2999;state_publizieren();assert(cJSON_IsTrue(cJSON_GetObjectItem(gesendet,"raum_akku_schwach")));
 akku_wert=3000;state_publizieren();assert(cJSON_IsFalse(cJSON_GetObjectItem(gesendet,"raum_akku_schwach")));
 akku_da=false;
 capacity=5000;fuel_liter=5;state_publizieren();
 assert(cJSON_GetObjectItem(gesendet,"tank_prozent")->valuedouble==100);
 fuel_liter=.25;state_publizieren();assert(cJSON_GetObjectItem(gesendet,"tank_prozent")->valuedouble==5);
 assert(cJSON_IsTrue(cJSON_GetObjectItem(gesendet,"tank_start_ok")));
 fuel_liter=.249;state_publizieren();assert(cJSON_IsFalse(cJSON_GetObjectItem(gesendet,"tank_start_ok")));
 capacity=100000;fuel_liter=5;state_publizieren();
 assert(cJSON_GetObjectItem(gesendet,"tank_kapazitaet_l")->valuedouble==100);
 assert(cJSON_GetObjectItem(gesendet,"tank_prozent")->valuedouble==5);
 assert(cJSON_IsTrue(cJSON_GetObjectItem(gesendet,"tank_start_ok")));
 capacity=20000;fuel_liter=.8;
 bus_available=false;state_publizieren();
 for(size_t i=0;i<8;i++){
  const char *key[]={"pump_hz","hx_temp","fan_rpm","voltage","error","fehler_text","mode","action"};
  assert(cJSON_IsNull(cJSON_GetObjectItem(gesendet,key[i])));
 }
 assert(!strcmp(cJSON_GetObjectItem(gesendet,"run_text")->valuestring,"Status unbekannt"));
 assert(cJSON_IsNull(cJSON_GetObjectItem(gesendet,"verbrauch_l_h")));
 assert(cJSON_GetObjectItem(gesendet,"intern_temp")->valuedouble==18.3);
 assert(cJSON_GetObjectItem(gesendet,"ist")->valueint==21&&cJSON_GetObjectItem(gesendet,"soll")->valueint==22);
 bus_available=true;zero_telemetry=true;state_publizieren();
 assert(cJSON_IsNumber(cJSON_GetObjectItem(gesendet,"voltage"))&&cJSON_GetObjectItem(gesendet,"voltage")->valuedouble==0);
 assert(cJSON_IsNumber(cJSON_GetObjectItem(gesendet,"pump_hz"))&&cJSON_GetObjectItem(gesendet,"pump_hz")->valuedouble==0);
 assert(cJSON_GetObjectItem(gesendet,"hx_temp")->valuedouble==0);
 assert(!strcmp(cJSON_GetObjectItem(gesendet,"mode")->valuestring,"off"));
 now+=3000000;state_publizieren();
 assert(cJSON_IsNull(cJSON_GetObjectItem(gesendet,"verbrauch_l_h")));
 assert(cJSON_IsNumber(cJSON_GetObjectItem(gesendet,"verbrauch_liter")));
 now+=61000000;state_publizieren();
 assert(cJSON_IsNull(cJSON_GetObjectItem(gesendet,"intern_temp")));
 assert(cJSON_IsNull(cJSON_GetObjectItem(gesendet,"intern_feuchte")));
 cJSON_Delete(gesendet);
 puts("OK: Produktions-MQTT: Discovery, HA-Einheiten, Mengenklasse, gemeinsame Werte und unbekannte Rate");
}
'''
with tempfile.TemporaryDirectory() as d:
 path=Path(d);(path/'test.c').write_text(source)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-I'+str(cjson),'-I'+str(repo/'tests/stubs'),'-I'+str(repo/'firmware/main'),'-I'+str(repo/'firmware/components/bluewire/include'),str(path/'test.c'),str(cjson/'cJSON.c'),str(repo/'firmware/main/verbrauch.c'),str(repo/'firmware/components/bluewire/bluewire.c'),'-lm','-o',str(path/'test')],check=True)
 subprocess.run([str(path/'test')],check=True)

# Jede echte Discovery-Nachricht pruefen, einschliesslich Kurzschreibweise
# dev/mf, verknuepftem Raumfuehler und Wiederholung nach Broker-Reconnect.
all_discovery=s[s.index('static void disc_senden('):s.index('// --- State ')]
manufacturer_source=r'''#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"
#include "settings.h"
#include "controller.h"
typedef struct {char version[32];} esp_app_desc_t;
static esp_app_desc_t app={"2026.11.02-test9-dev"};
static const esp_app_desc_t*esp_app_get_description(void){return &app;}
static char s_id[]="dieselheizung-123abc",s_base[]="dieselheizung/123abc";
static void*s_client;
static bool s_feuchte_bekannt=true, s_akku_bekannt=true;
static unsigned published,round_no;
static bool fail_payload_alloc;
static void*discovery_malloc(size_t n){return fail_payload_alloc?NULL:malloc(n);}
static void*oom_malloc(size_t n){(void)n;return NULL;}
static char topics[22][96],ids[22][80];
static const char*objects[]={"climate","modus","soll_hz","bus","zustand","hx","pumpe","luefter","spannung","fehler","fehlertext","diesel_aktuell","diesel_seit_start","tank_liter","tank_prozent","intern_temp","intern_feuchte","raum_temp","raum_quelle","raum_feuchte","raum_akku","raum_akku_schwach"};
static int esp_mqtt_client_publish(void*client,const char*topic,const char*json,int len,int qos,int retain){
 (void)client;assert(len==0&&qos==1&&retain==1);assert(published<22);
 cJSON*o=cJSON_Parse(json);assert(o);
 cJSON*origin=cJSON_GetObjectItem(o,"origin");assert(cJSON_IsObject(origin));
 assert(!strcmp(cJSON_GetObjectItem(origin,"name")->valuestring,"Bastelix-Lab"));
 assert(!strcmp(cJSON_GetObjectItem(origin,"sw_version")->valuestring,app.version));
 assert(!strcmp(cJSON_GetObjectItem(origin,"support_url")->valuestring,"https://bastelix-lab.com"));
 cJSON*dev=cJSON_GetObjectItem(o,"device");if(!dev)dev=cJSON_GetObjectItem(o,"dev");assert(dev);
 cJSON*mf=cJSON_GetObjectItem(dev,"manufacturer");if(!mf)mf=cJSON_GetObjectItem(dev,"mf");assert(cJSON_IsString(mf));
 assert(!strcmp(mf->valuestring,"Bastelix-Lab"));
 cJSON*ident=cJSON_GetObjectItem(dev,"identifiers");if(!ident)ident=cJSON_GetObjectItem(dev,"ids");
 assert(cJSON_GetArraySize(ident)==1);
 const bool room=published>=17;
 assert(!strcmp(cJSON_GetArrayItem(ident,0)->valuestring,room?"dieselheizung-123abc-raum":"dieselheizung-123abc"));
 if(room)assert(!strcmp(cJSON_GetObjectItem(dev,"via_device")->valuestring,"dieselheizung-123abc"));
 cJSON*uniq=cJSON_GetObjectItem(o,"unique_id");if(!uniq)uniq=cJSON_GetObjectItem(o,"uniq_id");assert(cJSON_IsString(uniq));
 char expected[96];snprintf(expected,sizeof(expected),"dieselheizung-123abc_%s",objects[published]);assert(!strcmp(uniq->valuestring,expected));
 const char*type=published==0?"climate":published==1?"select":published==2?"number":published==3||published==21?"binary_sensor":"sensor";
 snprintf(expected,sizeof(expected),"homeassistant/%s/dieselheizung-123abc_%s/config",type,objects[published]);assert(!strcmp(topic,expected));
 if(!round_no){snprintf(topics[published],sizeof(topics[0]),"%s",topic);snprintf(ids[published],sizeof(ids[0]),"%s",uniq->valuestring);}
 else{assert(!strcmp(topics[published],topic));assert(!strcmp(ids[published],uniq->valuestring));}
 cJSON_Delete(o);published++;return 1;
}
settings_t settings_get(void){return (settings_t){.pump_min_dHz=13,.pump_max_dHz=54};}
#define malloc discovery_malloc
'''+all_discovery+r'''
#undef malloc
int main(void){
 discovery_publizieren();assert(published==22);
 // Wiederverbindung publiziert dieselben IDs/Topics erneut als retained;
 // damit werden vorhandene Geraetemetadaten aktualisiert, keine Dubletten.
 round_no=1;published=0;discovery_publizieren();assert(published==22);
 // Ohne je gemeldete Akkuspannung keine Akku-Entitaeten, ohne Feuchte auch keine Feuchte.
 round_no=2;published=0;s_akku_bekannt=false;discovery_publizieren();assert(published==20);
 published=0;s_feuchte_bekannt=false;discovery_publizieren();assert(published==19);
 // Speicherfehler duerfen weder halbe Herkunftsdaten senden noch lecken.
 published=0;fail_payload_alloc=true;discovery_publizieren();assert(published==0);fail_payload_alloc=false;
 cJSON_Hooks hooks={oom_malloc,free};cJSON_InitHooks(&hooks);
 disc_senden("sensor","zustand","{\"name\":\"Test\"}");assert(published==0);cJSON_InitHooks(NULL);
 puts("OK: Alle 22 P4-HA-Discoveries: Hersteller/Origin exakt Bastelix-Lab, SHT und Raumfuehler mit Akku, stabile Device/Entity/Topic-IDs, retained Reconnect und OOM");
}
'''
with tempfile.TemporaryDirectory() as d:
 path=Path(d);(path/'manufacturer.c').write_text(manufacturer_source)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
 '-I'+str(cjson),'-I'+str(repo/'tests/stubs'),'-I'+str(repo/'firmware/main'),'-I'+str(repo/'firmware/components/bluewire/include'),
 str(path/'manufacturer.c'),str(cjson/'cJSON.c'),'-o',str(path/'manufacturer')],check=True)
 subprocess.run([str(path/'manufacturer')],check=True)
connected=s[s.index('case MQTT_EVENT_CONNECTED:'):s.index('case MQTT_EVENT_DISCONNECTED:')]
assert 'discovery_publizieren();' in connected
