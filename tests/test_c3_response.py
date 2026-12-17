"""Exercise the C3 production HTTP reader and state parser with real IDF cJSON.

No devices, network or firmware flashing. Response bytes stay on the bounded heap.
"""
from pathlib import Path
import os
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
idf = Path(os.environ.get('IDF_PATH', str(Path.home() / 'esp/esp-idf-5.5')))
cjson = idf / 'components/json/cJSON'
if not (cjson / 'cJSON.c').exists():
    raise SystemExit('ESP-IDF cJSON fehlt: IDF_PATH fuer C3-Antworttest setzen')
source = (repo / 'raumfuehler/firmware/components/heizung/heizung.c').read_text()
reader = source[source.index('static esp_err_t http_holen('):source.index('\nbool heizung_regelt_uns(')]
parser = source[source.index('static bool json_zahl('):source.index('\nconst char *heizung_anzeigename(')]
buffer_line = next(line for line in source.splitlines() if line.startswith('#define ZUSTAND_PUFFER'))

code = r'''
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "heizung.h"
#include "cJSON.h"
#define ESP_ERR_NO_MEM 4
#define ESP_ERR_NOT_FOUND 5
#define HTTP_METHOD_GET 0
#define HTTP_FRIST_MS 5000
#define ESP_LOGW(tag,...) ((void)(tag))
static const char *TAG="c3";
static char s_adresse[16]="192.168.4.1";

static size_t strlcpy(char *dst,const char *src,size_t n){
 size_t len=strlen(src);if(n){size_t copy=len<n-1?len:n-1;memcpy(dst,src,copy);dst[copy]=0;}return len;
}
esp_err_t heizung_suchen(void){return ESP_FAIL;}
typedef struct {const char *url;int method,timeout_ms;bool disable_auto_redirect;} esp_http_client_config_t;
typedef struct {const char *body;size_t length,position,fragment;int64_t advertised;int status,open_error;long fail_at;bool never_complete,init_fail;unsigned init_count,cleanup_count,reads;} mock_t;
static mock_t mock;
typedef mock_t *esp_http_client_handle_t;
static esp_http_client_handle_t esp_http_client_init(const esp_http_client_config_t *cfg){
 assert(cfg->method==HTTP_METHOD_GET&&cfg->timeout_ms==HTTP_FRIST_MS&&cfg->disable_auto_redirect);
 assert(strstr(cfg->url,"192.168.4.1"));mock.init_count++;return mock.init_fail?NULL:&mock;
}
static int esp_http_client_open(esp_http_client_handle_t c,int length){assert(c==&mock&&!length);return mock.open_error;}
static int64_t esp_http_client_fetch_headers(esp_http_client_handle_t c){assert(c==&mock);return mock.advertised;}
static int esp_http_client_get_status_code(esp_http_client_handle_t c){assert(c==&mock);return mock.status;}
static int esp_http_client_read(esp_http_client_handle_t c,char *out,int capacity){
 assert(c==&mock&&capacity>0);mock.reads++;
 if(mock.fail_at>=0&&mock.position>=(size_t)mock.fail_at)return -1;
 size_t n=mock.length-mock.position;
 if(n>(size_t)capacity)n=(size_t)capacity;
 if(mock.fragment&&n>mock.fragment)n=mock.fragment;
 if(mock.fail_at>=0&&mock.position+n>(size_t)mock.fail_at)n=(size_t)mock.fail_at-mock.position;
 memcpy(out,mock.body+mock.position,n);mock.position+=n;return (int)n;
}
static bool esp_http_client_is_complete_data_received(esp_http_client_handle_t c){
 assert(c==&mock);return !mock.never_complete&&mock.position==mock.length;
}
static void esp_http_client_cleanup(esp_http_client_handle_t c){assert(c==&mock);mock.cleanup_count++;}
static bool allocation_fail;
static size_t requested_allocation;
static void *test_malloc(size_t n){requested_allocation=n;return allocation_fail?NULL:malloc(n);}
''' + buffer_line + '\n' + reader + r'''
#define malloc test_malloc
''' + parser + r'''
#undef malloc
static void reset(const char *body){
 mock=(mock_t){.body=body,.length=strlen(body),.advertised=(int64_t)strlen(body),.status=200,.fail_at=-1};
 allocation_fail=false;requested_allocation=0;
}
static const char *base="{\"ist\":14.4,\"soll\":20,\"on\":false,\"fest_hz\":false,\"bus_ok\":true,\"error\":0,\"run_text\":\"Aus\",\"temp_quelle\":\"Gartenhaus\"}";
static void expect_state(bool valid){
 heizung_zustand_t state;memset(&state,0xff,sizeof(state));
 int rc=heizung_zustand_lesen(&state);
 assert((rc==ESP_OK)==valid);assert(state.gueltig==valid);
 if(valid){assert(state.soll==20&&!state.an&&!state.fest_hz&&state.bus_ok);assert(!strcmp(state.lauftext,"Aus"));}
 assert(requested_allocation==2048);assert(mock.cleanup_count==1);
}
static void large_json(char *out,size_t total){
 size_t prefix=strlen(base)-1;memcpy(out,base,prefix);
 const char *middle=",\"extra\":\"";size_t m=strlen(middle);memcpy(out+prefix,middle,m);
 assert(total>prefix+m+2);memset(out+prefix+m,'x',total-prefix-m-2);out[total-2]='\"';out[total-1]='}';out[total]=0;
}
int main(void){
 char body[4097],out[2048];
 reset(base);expect_state(true);
 large_json(body,1500);reset(body);mock.fragment=37;expect_state(true); // Was >1023, now complete.
 reset(body);mock.advertised=0;mock.fragment=19;expect_state(true); // Chunked, many reads.
 large_json(body,2047);reset(body);expect_state(true); // Last data byte fits before NUL.
 reset(body);mock.advertised=0;expect_state(true);assert(mock.reads>=2); // End-of-chunks boundary probe.
 large_json(body,2048);reset(body);expect_state(false);assert(!mock.reads); // Content-Length rejection.
 reset(body);mock.advertised=0;expect_state(false);assert(mock.position==2048); // Chunked byte overflow.
 large_json(body,4096);reset(body);mock.advertised=0;mock.fragment=11;expect_state(false);assert(mock.position==2048);
 reset(base);mock.fail_at=0;expect_state(false); // Negative first read.
 reset(base);mock.fail_at=25;mock.fragment=8;expect_state(false); // Error after a prefix.
 reset(base);mock.never_complete=true;expect_state(false); // Parseable JSON is not a complete HTTP answer.
 reset(base);mock.advertised=(int64_t)strlen(base)+20;expect_state(false); // Clean EOF but short Content-Length.
 reset(base);mock.advertised=-1;expect_state(false);assert(!mock.reads);
 reset(base);mock.status=503;expect_state(false);assert(!mock.reads);
 reset(base);mock.open_error=ESP_FAIL;expect_state(false);assert(!mock.reads);
 reset(base);mock.init_fail=true;heizung_zustand_t state={.gueltig=true};assert(heizung_zustand_lesen(&state)==ESP_FAIL&&!state.gueltig&&!mock.cleanup_count);
 reset(base);allocation_fail=true;state.gueltig=true;assert(heizung_zustand_lesen(&state)==ESP_ERR_NO_MEM&&!state.gueltig&&!mock.init_count);
 reset("{\"ist\":12}");expect_state(false); // Missing mandatory fields remain invalid.
 reset(base);mock.fail_at=25;memset(out,'!',sizeof(out));assert(http_holen("http://192.168.4.1/api/settings",out,sizeof(out))==ESP_FAIL&&!out[0]);
 reset(base);assert(http_holen("http://192.168.4.1/api/settings",out,sizeof(out))==ESP_OK&&!strcmp(out,base));
 puts("OK: C3 production HTTP/state: >1k JSON, 2047-byte boundary, chunked, overflow, EOF/read/header/status/OOM faults, no false validity; bounded 2048-byte heap");
}
'''
with tempfile.TemporaryDirectory(prefix='c3-response-') as temp:
    tmp = Path(temp)
    (tmp / 'test.c').write_text(code)
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-I' + str(repo / 'tests/stubs'),
                    '-I' + str(repo / 'raumfuehler/firmware/components/heizung/include'),
                    '-I' + str(cjson), str(tmp / 'test.c'), str(cjson / 'cJSON.c'),
                    '-lm', '-o', str(tmp / 'test')], check=True)
    subprocess.run([str(tmp / 'test')], check=True)
