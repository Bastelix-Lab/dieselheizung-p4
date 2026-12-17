"""Echter Befehls-Endpunkt: fester Sollwert per HTTP (c=soll&v=..), Grenzen, Sperren."""
from pathlib import Path
import subprocess,tempfile
repo=Path(__file__).resolve().parents[1]
s=(repo/'firmware/main/webserver.c').read_text()
code=s[s.index('static bool soll_wert_lesen('):s.index('static esp_err_t api_tank_post(')]
source=r'''
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "settings.h"
#include "controller.h"
typedef struct {const char *query;} httpd_req_t;
#define HTTPD_RESP_USE_STRLEN -1
static const char *antwort;
static int soll_gesetzt,soll_aufrufe,andere,pin_fragen;
static bool automatik;
static esp_err_t httpd_req_get_url_query_str(httpd_req_t*r,char*out,size_t n){
 if(!r->query||strlen(r->query)>=n)return ESP_FAIL;
 strcpy(out,r->query);return ESP_OK;}
/* Wie der IDF-Parser: erster Treffer, Wert bis '&', zu lange Werte sind ein Fehler. */
static esp_err_t httpd_query_key_value(const char*q,const char*key,char*out,size_t n){
 const size_t kl=strlen(key);
 while(*q){const char*ende=strchr(q,'&');const size_t l=ende?(size_t)(ende-q):strlen(q);
  if(l>kl&&!strncmp(q,key,kl)&&q[kl]=='='){const size_t vl=l-kl-1;if(vl>=n)return ESP_FAIL;
   memcpy(out,q+kl+1,vl);out[vl]=0;return ESP_OK;}
  if(!ende)break;
  q=ende+1;}
 return ESP_FAIL;}
static esp_err_t httpd_resp_set_type(httpd_req_t*r,const char*t){(void)r;(void)t;return ESP_OK;}
static esp_err_t httpd_resp_set_hdr(httpd_req_t*r,const char*a,const char*b){(void)r;(void)a;(void)b;return ESP_OK;}
static esp_err_t httpd_resp_send(httpd_req_t*r,const char*t,int n){(void)r;(void)n;antwort=t;return ESP_OK;}
bool controller_post_cmd(controller_cmd_t c){(void)c;andere++;return !automatik;}
bool controller_set_priming(bool an){(void)an;andere++;return true;}
bool controller_uebernahme_anstossen(void){andere++;return true;}
/* Grenzen und Automatik-Sperre wie in controller.c (nachricht_senden). */
bool controller_post_soll(uint8_t g){soll_aufrufe++;
 if(g<CTRL_SOLL_MIN||g>CTRL_SOLL_MAX||automatik)return false;
 soll_gesetzt=g;return true;}
pin_ergebnis_t settings_pin_pruefen(const char*p){(void)p;pin_fragen++;return PIN_FALSCH;}
static bool c6_update_busy(void){return false;}
typedef void *esp_timer_handle_t;
typedef struct {void(*callback)(void*);const char*name;} esp_timer_create_args_t;
static esp_err_t esp_timer_create(const esp_timer_create_args_t*a,esp_timer_handle_t*t){(void)a;(void)t;return ESP_FAIL;}
static esp_err_t esp_timer_start_once(esp_timer_handle_t t,uint64_t us){(void)t;(void)us;return ESP_OK;}
static void neustart_cb(void*a){(void)a;}
'''+code+r'''
static bool frage(const char*q){antwort=NULL;httpd_req_t r={.query=q};
 assert(api_cmd_get(&r)==ESP_OK&&antwort);
 const bool ok=!strcmp(antwort,"{\"ok\":true}");assert(ok||!strcmp(antwort,"{\"ok\":false}"));return ok;}
int main(void){
 (void)esp_timer_start_once;
 assert(frage("c=soll&v=21")&&soll_gesetzt==21);
 assert(frage("c=soll&v=8")&&soll_gesetzt==8);
 assert(frage("c=soll&v=35")&&soll_gesetzt==35);
 assert(frage("v=19&c=soll")&&soll_gesetzt==19);
 assert(frage("c=soll&v=22.0")&&soll_gesetzt==22);
 assert(frage("c=soll&v=23,00")&&soll_gesetzt==23);
 const char*bad[]={"c=soll","c=soll&v=","c=soll&v=7","c=soll&v=36","c=soll&v=0","c=soll&v=-5",
  "c=soll&v=+21","c=soll&v=21.5","c=soll&v=21.","c=soll&v=abc","c=soll&v=21a","c=soll&v=%2021",
  "c=soll&v=277","c=soll&v=9999999999","c=soll&v=21.00000","c=soll&v=1e1","c=soll&wert=21",
  "c=soll&v=20&v=99x","c=soll&v=021.5"};
 soll_gesetzt=-1;
 for(size_t i=0;i<sizeof(bad)/sizeof(*bad);i++){
  if(!strcmp(bad[i],"c=soll&v=20&v=99x")){assert(frage(bad[i])&&soll_gesetzt==20);soll_gesetzt=-1;continue;}
  assert(!frage(bad[i]));assert(soll_gesetzt==-1);}
 automatik=true;assert(!frage("c=soll&v=21")&&soll_gesetzt==-1);automatik=false;
 /* Der neue Befehl loest nie einen anderen aus und fragt keine PIN. */
 assert(andere==0&&pin_fragen==0);
 /* Bestehende Befehle unveraendert. */
 assert(frage("c=soll_up")&&frage("c=soll_down")&&frage("c=start")&&frage("c=stop")&&andere==4);
 assert(!frage("c=solll&v=21")&&!frage("")&&!frage("c=uebernehmen"));
 puts("OK: Produktions-Befehls-API: fester Sollwert 8..35, strikte Zahl, Automatik-Sperre, alte Befehle unveraendert");
}
'''
with tempfile.TemporaryDirectory() as d:
 p=Path(d);(p/'test.c').write_text(source)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-I'+str(repo/'tests/stubs'),'-I'+str(repo/'firmware/main'),'-I'+str(repo/'firmware/components/bluewire/include'),str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
