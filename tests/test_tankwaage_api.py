"""Direct-scale production handler/model with mocked HTTP; no device/network."""
from pathlib import Path
import os, subprocess, tempfile
repo=Path(__file__).resolve().parents[1]
idf=Path(os.environ.get('IDF_PATH',str(Path.home()/'esp/esp-idf-5.5')))
cjson=idf/'components/json/cJSON'
if not (cjson/'cJSON.c').exists():
 print('SKIP: Tankwaage-API braucht ESP-IDF cJSON.');raise SystemExit()
web=(repo/'firmware/main/webserver.c').read_text()
def function(mark):
 a=web.index(mark);return web[a:web.index('\n}',a)+2]
handlers=web[web.index('static cJSON *tankwaage_antwort'):web.index('// Sprache ist ein eigener Schreibweg:')]
core=(repo/'tests/test_tankstand.c').read_text().replace('int main(void){','int core_tests(void){')
c=core+r'''
#include <stdlib.h>
#include <ctype.h>
#include "cJSON.h"
typedef struct {size_t content_len;const char*body,*query;size_t got,chunk;bool recv_fail;}httpd_req_t;
static int status;
static cJSON*response;
static int esp_efuse_mac_get_default(uint8_t*mac){const uint8_t id[]={0x10,0x20,0x30,0x12,0x3a,0xbc};memcpy(mac,id,6);return ESP_OK;}
static int httpd_req_recv(httpd_req_t*r,char*out,size_t n){if(r->recv_fail)return -1;if(r->chunk&&n>r->chunk)n=r->chunk;memcpy(out,r->body+r->got,n);r->got+=n;return (int)n;}
static int httpd_req_get_url_query_len(httpd_req_t*r){return (int)strlen(r->query?r->query:"");}
static int httpd_req_get_url_query_str(httpd_req_t*r,char*b,size_t n){const char*q=r->query?r->query:"";if(strlen(q)>=n)return ESP_FAIL;strcpy(b,q);return ESP_OK;}
static int httpd_query_key_value(const char*q,const char*k,char*b,size_t n){
 size_t kl=strlen(k);while(*q){const char*end=strchr(q,'&');if(!end)end=q+strlen(q);
 if((size_t)(end-q)>kl&&q[kl]=='='&&!strncmp(q,k,kl)){size_t len=(size_t)(end-q)-kl-1;if(len>=n)return ESP_FAIL;memcpy(b,q+kl+1,len);b[len]=0;return ESP_OK;}
 q=*end?end+1:end;}return ESP_FAIL;}
static int httpd_resp_set_status(httpd_req_t*r,const char*s){(void)r;status=atoi(s);return ESP_OK;}
static esp_err_t json_senden(httpd_req_t*r,cJSON*o){(void)r;assert(o);cJSON_Delete(response);response=o;return ESP_OK;}
'''+function('static bool query_hat_schluessel(')+'\n'+function('static void url_entpacken(')+'\n'+handlers+r'''
static bool rb(const char*k){return cJSON_IsTrue(cJSON_GetObjectItem(response,k));}
static void check(int code,bool selected,bool accepted){
 assert(status==code);assert(rb("ok")== (code==200));assert(rb("ausgewaehlt")==selected);assert(rb("uebernommen")==accepted);
 assert(!strcmp(cJSON_GetObjectItem(response,"p4_id")->valuestring,"123abc"));
 assert(cJSON_GetObjectItem(response,"intervall_s")->valueint==(selected?10:30));
}
static void post(const char*body,int code,bool selected,bool accepted){
 status=200;httpd_req_t r={.content_len=strlen(body),.body=body,.chunk=3};api_tankwaage_post(&r);check(code,selected,accepted);
}
static void get(const char*q,int code,bool selected){status=200;httpd_req_t r={.query=q};api_tankwaage_get(&r);check(code,selected,false);}
static const char*a="aabbccddeeff",*b="112233445566";
int main(void){
 core_tests();fresh();
 get("id=AABBCCDDEEFF&name=Garten+Tank",200,false);
 assert(!tankstand_get().bekannt);get("",200,false);
 assert(cJSON_GetArraySize(cJSON_GetObjectItem(response,"waagen"))==1);
 cJSON*w=cJSON_GetArrayItem(cJSON_GetObjectItem(response,"waagen"),0);
 assert(!strcmp(cJSON_GetObjectItem(w,"name")->valuestring,"Garten Tank"));
 assert(!strcmp(cJSON_GetObjectItem(w,"id")->valuestring,a));
 post("{\"id\":\"aabbccddeeff\",\"name\":\"Garten Tank\",\"gewicht_kg\":8.92,\"gueltig\":true}",200,false,false);
 assert(tankstand_get().gewicht_us==0&&!tankstand_get().bekannt);
 assert(tankstand_quelle_waehlen(TANK_QUELLE_DIREKT,a,1300,true,20000)==ESP_OK);
 assert(!tankstand_get().bekannt); // Niemals Rohwert von vor der Auswahl recyceln.
 get("id=aabbccddeeff",200,true);assert(!tankstand_get().bekannt); // GET ist keine Messung.
 post("{\"id\":\"aabbccddeeff\",\"gewicht_kg\":8.92,\"gueltig\":true}",200,true,true);
 tankstand_t vorher=tankstand_get();assert(vorher.start_ok&&vorher.waage_frisch&&near(vorher.liter,7.62/.835));
 now+=1000000;tankstand_gewicht(0,false);tankstand_gewicht(2,true); // retained/fehlerhaft/fremdes MQTT
 assert(tankstand_get().waage_frisch&&near(tankstand_get().liter,vorher.liter));
 assert(tankstand_get().gewicht_us==vorher.gewicht_us&&tankstand_get().brutto_kg==8.92);
 post("{\"id\":\"112233445566\",\"gewicht_kg\":0,\"gueltig\":true}",200,false,false);
 post("{\"id\":\"112233445566\",\"gewicht_kg\":null,\"gueltig\":false}",200,false,false);
 assert(tankstand_get().waage_frisch&&tankstand_get().gewicht_us==vorher.gewicht_us);
 post("{\"id\":\"aabbccddeeff\",\"gewicht_kg\":null,\"gueltig\":false}",200,true,true);
 assert(!tankstand_get().waage_frisch&&near(tankstand_get().liter,vorher.liter)&&tankstand_get().brutto_kg==8.92);
 assert(tankstand_get().gewicht_us==vorher.gewicht_us); // Ausfall erfindet kein 0kg und keinen frischen Zeitstempel.
 post("{\"id\":\"aabbccddeeff\",\"gewicht_kg\":8.92,\"gueltig\":true}",200,true,true);
 assert(tankstand_get().waage_frisch);
 assert(tankstand_quelle_setzen(true,1400,true,20000)==ESP_OK);
 assert(settings_tankquelle(&cfg)==TANK_QUELLE_DIREKT&&!strcmp(cfg.tank_waage_id,a));
 assert(tankstand_quelle_setzen(true,1400,true,100000)==ESP_OK);
 assert(settings_tankquelle(&cfg)==TANK_QUELLE_DIREKT&&!strcmp(cfg.tank_waage_id,a));
 assert(tankstand_quelle_waehlen(TANK_QUELLE_DIREKT,b,1400,true,20000)==ESP_OK);
 assert(!tankstand_get().bekannt&&!tankstand_get().waage_frisch&&tankstand_get().gewicht_us==0);
 post("{\"id\":\"aabbccddeeff\",\"gewicht_kg\":8.92,\"gueltig\":true}",200,false,false);
 assert(!tankstand_get().bekannt);
 post("{\"id\":\"112233445566\",\"gewicht_kg\":8.92,\"gueltig\":true}",200,true,true);
 assert(tankstand_get().bekannt&&near(tankstand_get().liter,7.52/.835)); // gleicher kg-Wert, andere MAC braucht eigene Meldung.
 tankstand_vor_neustart_sichern();tankstand_init();assert(!tankstand_get().bekannt); // nach Boot frisch bestaetigen
 assert(tankstand_quelle_waehlen(TANK_QUELLE_MQTT,b,1300,true,20000)==ESP_OK);
 post("{\"id\":\"112233445566\",\"gewicht_kg\":8.92,\"gueltig\":true}",200,false,false);
 assert(!tankstand_get().bekannt);tankstand_gewicht(8.92,true);assert(tankstand_get().waage_frisch);
 const char*bad[]={"[]","{\"id\":{}}","{\"id\":\"aabbccddeeff\",\"gewicht_kg\":8,\"gueltig\":1}",
 "{\"id\":\"aabbccddeeff\",\"gewicht_kg\":1e309,\"gueltig\":true}",
 "{\"id\":\"aabbccddeeff\",\"gewicht_kg\":-1,\"gueltig\":true}",
 "{\"id\":\"aabbccddeeff\",\"gewicht_kg\":201,\"gueltig\":true}",
 "{\"id\":\"aabbccddeeff\",\"gewicht_kg\":\"8.92\",\"gueltig\":true}",
 "{\"id\":\"aabbccddeeff\",\"gewicht_kg\":0,\"gueltig\":false}",
 "{\"id\":\"aabbccddeeff\",\"id\":\"112233445566\",\"gueltig\":false}",
 "{\"id\":\"aabbccddeeff\",\"name\":\"123456789012345678901234\",\"gueltig\":false}",
 "{\"id\":\"bad\",\"gueltig\":false}","{\"id\":\"aabbccddeeff\",\"gueltig\":false}garbage",
 "{\"id\":\"aabbccddeeff\",\"gueltig\":false,\"x\":[]}"};
 for(size_t i=0;i<sizeof(bad)/sizeof(*bad);++i)post(bad[i],400,false,false);
 char deep[257];memset(deep,'[',256);deep[256]=0;post(deep,400,false,false);
 char large[258];memset(large,' ',257);large[257]=0;post(large,400,false,false);
 status=200;httpd_req_t broken={.content_len=2,.body="{}",.recv_fail=true};api_tankwaage_post(&broken);check(400,false,false);
 const char embedded[]={ '{',0,'}',0 };status=200;httpd_req_t emb={.content_len=3,.body=embedded};api_tankwaage_post(&emb);check(400,false,false);
 get("id=aabbccddeeffffff",400,false);get("name=only",400,false);
 assert(tankstand_get().waage_frisch); // Schemafehler und fremde Quellen invalidieren nicht MQTT.
 assert(tankstand_quelle_waehlen(TANK_QUELLE_DIREKT,a,1300,true,20000)==ESP_OK);
 for(unsigned i=0;i<12;++i){char id[13];snprintf(id,sizeof(id),"00112233%04x",i);bool selected;now+=1000000;assert(tankstand_waage_melden(id,"Test",false,0,false,&selected)==ESP_OK);}
 get("id=aabbccddeeff",200,true);get("",200,false);
 assert(cJSON_GetArraySize(cJSON_GetObjectItem(response,"waagen"))==4);
 get("id=999999999999",200,false);get("",200,false);
 bool found=false;for(w=cJSON_GetObjectItem(response,"waagen")->child;w;w=w->next)if(!strcmp(cJSON_GetObjectItem(w,"id")->valuestring,a))found=true;assert(found);
 busy=true;get("id=aabbccddeeff",503,false);post("{\"id\":\"aabbccddeeff\",\"gueltig\":false}",503,false,false);busy=false;
 cJSON_Delete(response);
 puts("OK: Direktwaage: flache <=256B-API, P4-ID, Teilreads, explizite Quelle/MAC, MQTT-Ausfallgate, gueltig:false-Quittung, kein Rohwert-Recycling, vier Kandidaten, Boot und Fehler");
}
'''
with tempfile.TemporaryDirectory() as tmp:
 p=Path(tmp);(p/'test.c').write_text(c)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
 '-I'+str(cjson),'-I'+str(repo/'tests/stubs'),'-I'+str(repo/'firmware/main'),'-I'+str(repo/'firmware/components/bluewire/include'),
 str(p/'test.c'),str(cjson/'cJSON.c'),str(repo/'firmware/main/tankstand.c'),str(repo/'firmware/main/verbrauch.c'),str(repo/'firmware/main/betriebslogik.c'),'-lm','-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
assert 'config.max_uri_handlers = 28;' in web
# Registry lives only in its endpoint, never in the periodic 2048-byte state.
state=function('static int state_json_bauen(')
assert 'tankstand_waagen_liste' not in state and '"waagen"' not in state
