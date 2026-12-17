"""Echter Automatik-Settings-Parser: exklusive atomare Requests, strikte Zahlen."""
from pathlib import Path
import subprocess, tempfile
repo=Path(__file__).resolve().parents[1]
web=(repo/'firmware/main/webserver.c').read_text()
def balanced(marker):
 start=web.index(marker); brace=web.index('{',start); depth=0
 for i in range(brace,len(web)):
  if web[i]=='{':depth+=1
  elif web[i]=='}':
   depth-=1
   if depth==0:return web[start:i+1]
 raise AssertionError(marker)
helper=balanced('static bool query_hat_schluessel(')
parser=balanced('static bool automatik_query_lesen(')
block=balanced('        if (query_hat_schluessel(query, "automatik_aktiv")')
source=r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "settings.h"
#define CTRL_SOLL_MIN 8
#define CTRL_SOLL_MAX 35
static settings_t cfg={.automatik_ein_c=12,.automatik_aus_c=15};
static int calls;
static esp_err_t fail;
static const char *status;
settings_t settings_get(void){return cfg;}
esp_err_t settings_set_automatik(bool active,uint8_t on,uint8_t off){
 if(on<CTRL_SOLL_MIN||off>CTRL_SOLL_MAX||on>=off)return ESP_ERR_INVALID_ARG;
 if(active&&cfg.heiz_modus!=HEIZ_MODUS_THERMOSTAT)return ESP_ERR_INVALID_STATE;
 if(fail)return fail;
 calls++;cfg.automatik_aktiv=active;cfg.automatik_ein_c=on;cfg.automatik_aus_c=off;return ESP_OK;
}
static void httpd_resp_set_status(void*r,const char*s){(void)r;status=s;}
'''+helper+parser+r'''
static bool configure(const char*query){bool ok=true;void *req=NULL;status=NULL;
'''+block+r'''
 return ok;
}
int main(void){
 assert(configure("automatik_aktiv=1&automatik_ein_c=12&automatik_aus_c=15"));
 assert(calls==1&&cfg.automatik_aktiv&&cfg.automatik_ein_c==12&&cfg.automatik_aus_c==15);
 assert(configure("automatik_ein_c=10"));assert(calls==2&&cfg.automatik_ein_c==10&&cfg.automatik_aus_c==15);
 assert(configure("automatik_aus_c=35&automatik_ein_c=8"));assert(calls==3&&cfg.automatik_ein_c==8&&cfg.automatik_aus_c==35);
 assert(configure("automatik_aktiv=0"));assert(calls==4&&!cfg.automatik_aktiv);
 const char*bad[]={"automatik_aktiv=2","automatik_aktiv=-1","automatik_aktiv=", "automatik_aktiv=true",
 "automatik_ein_c=7","automatik_aus_c=36","automatik_ein_c=35&automatik_aus_c=35",
 "automatik_ein_c=20&automatik_aus_c=15", "automatik_ein_c=256", "automatik_ein_c=4294967308",
 "automatik_ein_c=9999999999999999999999999","automatik_ein_c=12.5","automatik_ein_c=12x",
 "automatik_ein_c=+12","automatik_ein_c= 12","automatik_ein_c=%31%32",
 "automatik_aktiv=1&automatik_aktiv=0","automatik_ein_c=12&automatik_ein_c=13",
 "automatik_aktiv=1&heiz_modus=1","heiz_modus=0&automatik_aktiv=1","automatik_ein_c=12&other=1",
 "automatik_ein_c=12&", "automatik_ein_c=12&&automatik_aus_c=15"};
 for(size_t i=0;i<sizeof(bad)/sizeof(*bad);i++){
  assert(!configure(bad[i]));assert(status&&!strcmp(status,"400 Bad Request"));
  assert(calls==4&&!cfg.automatik_aktiv&&cfg.automatik_ein_c==8&&cfg.automatik_aus_c==35);
 }
 assert(configure("other=automatik_aktiv=1")&&calls==4); // field names, not substring values
 cfg.heiz_modus=HEIZ_MODUS_FEST_HZ;
 assert(!configure("automatik_aktiv=1")&&status&&!strcmp(status,"409 Conflict"));
 assert(calls==4&&!cfg.automatik_aktiv);
 assert(configure("automatik_aktiv=0&automatik_ein_c=12&automatik_aus_c=15"));assert(calls==5);
 cfg.heiz_modus=HEIZ_MODUS_THERMOSTAT;
 fail=ESP_FAIL;assert(!configure("automatik_aktiv=1")&&!strcmp(status,"500 Internal Server Error"));assert(calls==5&&!cfg.automatik_aktiv);
 fail=ESP_ERR_INVALID_STATE;assert(!configure("automatik_aktiv=1")&&!strcmp(status,"409 Conflict"));assert(calls==5);
 puts("OK: Produktions-Automatik-API: exklusive atomare Teil-/Vollrequests, strikte Grenzen, Duplikate, Modus-/Speicherfehler");
}
'''
with tempfile.TemporaryDirectory() as d:
 p=Path(d);(p/'test.c').write_text(source)
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
 '-I'+str(repo/'tests/stubs'),'-I'+str(repo/'firmware/main'),str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
