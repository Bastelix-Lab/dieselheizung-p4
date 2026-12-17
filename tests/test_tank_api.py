"""Actual POST handler plus real tank state/persistence; no network/device access."""
from pathlib import Path
import os,subprocess,tempfile
repo=Path(__file__).resolve().parents[1]
idf=Path(os.environ.get('IDF_PATH',str(Path.home()/'esp/esp-idf-5.5')))
cjson=idf/'components/json/cJSON'
if not (cjson/'cJSON.c').exists():
 print('SKIP: Tank-API-Test braucht ESP-IDF cJSON.');raise SystemExit()
web=(repo/'firmware/main/webserver.c').read_text()
handler_start=web.index('static esp_err_t api_tank_post(')
handler=web[handler_start:web.index('\n}',handler_start)+2]
core=(repo/'tests/test_tankstand.c').read_text().replace('int main(void){','int core_tests(void){')
c=core+r'''
#include <stdlib.h>
#include "cJSON.h"
typedef struct { int content_len;const char *query; } httpd_req_t;
static int status;
static bool response_ok;
static int httpd_req_get_url_query_str(httpd_req_t*r,char*b,size_t n){if(strlen(r->query)>=n)return ESP_FAIL;strcpy(b,r->query);return ESP_OK;}
static int httpd_query_key_value(const char*q,const char*k,char*b,size_t n){
 size_t kl=strlen(k);
 while(*q){const char *end=strchr(q,'&');if(!end)end=q+strlen(q);
  if((size_t)(end-q)>kl&&q[kl]=='='&&!strncmp(q,k,kl)){size_t len=(size_t)(end-q)-kl-1;if(len>=n)return ESP_FAIL;memcpy(b,q+kl+1,len);b[len]=0;return ESP_OK;}
  q=*end?end+1:end;
 }return ESP_FAIL;
}
static int httpd_resp_set_status(httpd_req_t*r,const char*s){(void)r;status=atoi(s);return ESP_OK;}
static esp_err_t json_senden(httpd_req_t*r,cJSON*o){(void)r;assert(o);response_ok=cJSON_IsTrue(cJSON_GetObjectItem(o,"ok"));cJSON_Delete(o);return ESP_OK;}
'''+handler+r'''
static void request(const char*q,int expected){status=200;httpd_req_t r={.query=q};api_tank_post(&r);assert(status==expected);assert(response_ok==(expected==200));}
static void menge(const char*aktion,const char*liter,int expected){char q[128];snprintf(q,sizeof(q),"aktion=%s&liter=%s&revision=%u",aktion,liter,(unsigned)tankstand_get().revision);request(q,expected);}
int main(void){
 core_tests();fresh();
 request("aktion=nachfuellen&liter=10&revision=0",200);
 assert(near(tankstand_get().liter,10));
 request("aktion=nachfuellen&liter=10&revision=0",409);
 assert(near(tankstand_get().liter,10));
 request("aktion=nachfuellen&liter=11&revision=1",400);
 request("aktion=nachfuellen&liter=NaN&revision=1",400);
 request("aktion=nachfuellen&liter=1e309&revision=1",400);
 request("aktion=setzen&liter=&revision=1",400);
 request("aktion=setzen&liter=1&revision=4294967296",400);
 request("aktion=setzen&liter=1&revision=-1",400);
 request("aktion=setzen&liter=1&revision=184467440737095516160",400);
 request("aktion=setzen&liter=1",400);
 request("aktion=setzen&liter=1xyz&revision=1",400);
 request("aktion=setzen&liter=0.999&revision=1",200);assert(!tankstand_get().start_ok);
 tankstand_init();request("aktion=setzen&liter=10&revision=1",409); // Replay ueberlebt Boot.
 request("aktion=setzen&liter=1&revision=2",200);assert(tankstand_get().start_ok);
 cfg.tank_waage=true;request("aktion=nachfuellen&liter=10&revision=3",400);
 assert(near(tankstand_get().liter,1));
 fresh();assert(tankstand_quelle_setzen(false,1300,true,5000)==ESP_OK);
 request("aktion=setzen&liter=5&revision=0",409); // Altes Formular vor Kapazitaetswechsel.
 menge("setzen","5",200);assert(near(tankstand_get().liter,5));
 menge("nachfuellen","0.1",400);menge("setzen","5.001",400);
 menge("setzen","0.249",200);assert(!tankstand_get().start_ok);
 menge("setzen","0.25",200);assert(tankstand_get().start_ok);
 assert(tankstand_quelle_setzen(false,1300,true,100000)==ESP_OK);
 menge("setzen","100",200);assert(near(tankstand_get().liter,100));
 menge("setzen","100.001",400);menge("nachfuellen","0.1",400);
 menge("setzen","4.999",200);assert(!tankstand_get().start_ok);
 menge("setzen","5",200);assert(tankstand_get().start_ok);
 puts("OK: Produktions-Tank-POST: Grenzen, Überfüllung, Replay/Neustart, Bruttoquelle und Reserve; kein Gerät angesprochen");
}
'''
with tempfile.TemporaryDirectory() as tmp:
 p=Path(tmp);(p/'test.c').write_text(c)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
 '-I'+str(cjson),'-I'+str(repo/'tests/stubs'),'-I'+str(repo/'firmware/main'),'-I'+str(repo/'firmware/components/bluewire/include'),
 str(p/'test.c'),str(cjson/'cJSON.c'),str(repo/'firmware/main/tankstand.c'),str(repo/'firmware/main/verbrauch.c'),str(repo/'firmware/main/betriebslogik.c'),'-lm','-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
