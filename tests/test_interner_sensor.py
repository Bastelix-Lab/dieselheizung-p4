"""The production local snapshot never depends on the chosen control source."""
from pathlib import Path
import subprocess,tempfile
repo=Path(__file__).resolve().parents[1]
source=(repo/'firmware/main/raumtemp.c').read_text()
a=source.index('raumtemp_lokalwerte_t raumtemp_lokalwerte(void)')
b=source.index('\n}',a)+2
code=r'''#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include "raumtemp.h"
#include "freertos/FreeRTOS.h"
static int64_t now;
static int64_t esp_timer_get_time(void){return now;}
static portMUX_TYPE s_mux;
static struct {bool gueltig;int16_t grad_dC;int64_t stand_us;} s_lokal;
typedef __typeof__(s_lokal) quelle_t;
static bool s_feuchte_lokal_da;
static uint8_t s_feuchte_lokal;
static int64_t s_feuchte_lokal_us;
'''+source[a:b]+r'''
int main(void){
 assert(!raumtemp_lokalwerte().temperatur_ok&&!raumtemp_lokalwerte().feuchte_ok);
 s_lokal.gueltig=true;s_lokal.grad_dC=183;s_lokal.stand_us=1000000;
 s_feuchte_lokal_da=true;s_feuchte_lokal=63;s_feuchte_lokal_us=1000000;
 now=2000000;raumtemp_lokalwerte_t v=raumtemp_lokalwerte();
 assert(v.temperatur_ok&&v.feuchte_ok&&v.temperatur_dC==183&&v.feuchte==63&&v.alter_s==1);
 now=61000000;assert(raumtemp_lokalwerte().temperatur_ok);
 now++;assert(!raumtemp_lokalwerte().temperatur_ok&&!raumtemp_lokalwerte().feuchte_ok);
 now=0;assert(!raumtemp_lokalwerte().temperatur_ok&&!raumtemp_lokalwerte().feuchte_ok);
 puts("OK: Interner SHT: eigener Snapshot ohne Regelfühler-Zugriff, fehlende/veraltete Werte und Zeitgrenzen");
}
'''
with tempfile.TemporaryDirectory() as tmp:
 p=Path(tmp);(p/'test.c').write_text(code)
 subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-I'+str(repo/'tests/stubs'),'-I'+str(repo/'firmware/main'),str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],check=True)
