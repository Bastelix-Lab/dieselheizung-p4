"""Echter Sprach-Endpunkt: strikte Bodies, Teilreads, Fehler; kein Heizbefehl."""
from pathlib import Path
import os,subprocess,tempfile
repo=Path(__file__).resolve().parents[1]
idf=Path(os.environ.get('IDF_PATH',str(Path.home()/'esp/esp-idf-5.5')))
cjson=idf/'components/json/cJSON'
if not (cjson/'cJSON.c').exists():
 print('SKIP: Sprach-API-Test braucht IDF-cJSON.');raise SystemExit()
s=(repo/'firmware/main/webserver.c').read_text()
code=s[s.index('static esp_err_t api_language_post('):s.index('static esp_err_t api_settings_get(')]
source=r'''
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "settings.h"
#include "cJSON.h"
typedef struct {int content_len,pos;const char *body;bool broken;} httpd_req_t;
static settings_t cfg;
static int writes;
static bool fail;
static const char *status;
static cJSON *response;
static int httpd_req_recv(httpd_req_t *r,char *out,size_t n){(void)n;if(r->broken)return -1;*out=r->body[r->pos++];return 1;}
static void httpd_resp_set_status(httpd_req_t*r,const char*s){(void)r;status=s;}
settings_t settings_get(void){return cfg;}
esp_err_t settings_set_language(language_t l){writes++;if(fail)return ESP_FAIL;cfg.language=l;cfg.language_revision++;return ESP_OK;}
static esp_err_t json_senden(httpd_req_t*r,cJSON*o){(void)r;response=o;return ESP_OK;}
'''+code+r'''
static void request(const char *body,bool broken,bool expect_ok,const char *expect_status){
 status=NULL;httpd_req_t r={.content_len=(int)strlen(body),.body=body,.broken=broken};
 assert(api_language_post(&r)==ESP_OK && response);
 assert(cJSON_IsTrue(cJSON_GetObjectItem(response,"ok"))==expect_ok);
 assert((!status&&!expect_status)||(status&&expect_status&&!strcmp(status,expect_status)));
 assert(!strcmp(cJSON_GetObjectItem(response,"language")->valuestring,language_code(cfg.language)));
 cJSON_Delete(response);response=NULL;
}
int main(void){
 request("en",false,true,NULL);assert(cfg.language==LANG_EN&&writes==1);
 request("de",false,true,NULL);assert(cfg.language==LANG_DE&&writes==2);
 const char *bad[]={"EN","de ","", "de&start=1", "xx", "e", "en\n"};
 for(size_t i=0;i<sizeof(bad)/sizeof(*bad);i++)request(bad[i],false,false,"400 Bad Request");
 request("en",true,false,"400 Bad Request");assert(writes==2&&cfg.language==LANG_DE);
 fail=true;request("en",false,false,"500 Internal Server Error");assert(cfg.language==LANG_DE);
 puts("OK: Produktions-Sprach-API: Teilreads, DE/EN, strikte Grenzen, Empfangs-/Speicherfehler, keine Heizungsanbindung");
}
'''
with tempfile.TemporaryDirectory() as d:
 p=Path(d);(p/'test.c').write_text(source)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-I'+str(repo/'tests/stubs'),'-I'+str(repo/'firmware/main'),'-I'+str(cjson),str(p/'test.c'),str(cjson/'cJSON.c'),str(repo/'firmware/main/language.c'),'-lm','-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
