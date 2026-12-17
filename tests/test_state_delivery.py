"""Produktions-HTTP/WebSocket: Zustandspuffer im Heap, Fehler und Freigabe.

Auf dem P4 ueberlief der ws_push-Stack mit dem lokalen 2-kB-Puffer und
cJSONs Dezimalformatierung. Hosttests allein sehen die Ziel-Stackgrenze nicht.
Falls ein IDF-Build existiert, deshalb auch die echten P4-Stackframes pruefen.
"""
from pathlib import Path
import json
import os
import shlex
import subprocess
import tempfile

repo = Path(__file__).resolve().parents[1]
s = (repo / 'firmware/main/webserver.c').read_text()
api = s[s.index('static esp_err_t api_state_get('):s.index('// Neustart erst nach der Antwort')]
ws = s[s.index('static void ws_push_task('):s.index('// Im Hotspot zeigt der DNS-Dienst')]
source = r'''
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <setjmp.h>
#include <stdio.h>
typedef int esp_err_t;
typedef int httpd_req_t;
#define ESP_FAIL -1
#define HTTPD_500_INTERNAL_SERVER_ERROR 500
#define STATE_JSON_MAX 2048
#define WS_TAKT_MS 500
#define pdMS_TO_TICKS(n) (n)
#define ESP_LOGE(tag, ...) ((void)(tag))
#define ESP_LOGI(tag, ...) ((void)(tag))
static const char *TAG = "test";
static int s_server = 1;
static void *allocated;
static bool no_memory, deleted;
static int allocs, frees, errors, sends, builds, broadcasts, delays;
static int build_result = 2, send_result;
static jmp_buf loop_end;
static void *test_malloc(size_t n) {
    assert(n == STATE_JSON_MAX && !allocated);
    allocs++;
    if (no_memory) return NULL;
    allocated = malloc(n);
    assert(allocated);
    return allocated;
}
static void test_free(void *p) {
    assert(p && p == allocated);
    frees++;
    free(p);
    allocated = NULL;
}
static int state_json_bauen(char *p, size_t n) {
    // Der Puffer muss aus der geprueften Allokation stammen. Damit faellt
    // die alte lokale Stack-Array-Implementierung in diesem Test durch.
    assert(p && p == allocated && n == STATE_JSON_MAX);
    builds++;
    strcpy(p, "{}");
    return build_result;
}
static void httpd_resp_send_err(httpd_req_t *r, int status, const char *msg) {
    (void)r; assert(status == 500 && msg); errors++;
}
static void httpd_resp_set_type(httpd_req_t *r, const char *s) {
    (void)r; assert(!strcmp(s,"application/json"));
}
static void httpd_resp_set_hdr(httpd_req_t *r, const char *a, const char *b) {
    (void)r; assert(!strcmp(a,"Cache-Control") && !strcmp(b,"no-store"));
}
static int httpd_resp_send(httpd_req_t *r, const char *p, int n) {
    (void)r; assert(p == allocated && n == 2 && !strcmp(p,"{}"));
    sends++; return send_result;
}
static int ws_broadcast(const char *p, size_t n) {
    assert(p == allocated && n == 2 && !strcmp(p,"{}"));
    broadcasts++; return 0;
}
static void vTaskDelete(void *p) { assert(!p); deleted = true; }
static void vTaskDelay(int ticks) {
    assert(ticks == WS_TAKT_MS);
    if (++delays == 4) longjmp(loop_end, 1);
}
#define malloc test_malloc
#define free test_free
''' + api + ws + r'''
#undef malloc
#undef free
static void reset(void) {
    assert(!allocated);
    no_memory = deleted = false;
    allocs = frees = errors = sends = builds = broadcasts = delays = 0;
    build_result = 2; send_result = 0;
}
int main(void) {
    reset();
    assert(api_state_get(NULL) == 0);
    assert(allocs == 1 && frees == 1 && sends == 1 && !errors);
    reset(); send_result = -7;
    assert(api_state_get(NULL) == -7 && frees == 1 && !allocated);
    for (int i = 0; i < 2; i++) {
        reset(); build_result = i ? STATE_JSON_MAX : -1;
        assert(api_state_get(NULL) == ESP_FAIL);
        assert(frees == 1 && errors == 1 && !sends && !allocated);
    }
    reset(); no_memory = true;
    assert(api_state_get(NULL) == ESP_FAIL);
    assert(allocs == 1 && !frees && !builds && errors == 1);
    reset(); no_memory = true; ws_push_task(NULL);
    assert(deleted && allocs == 1 && !builds && !delays);
    reset();
    if (!setjmp(loop_end)) ws_push_task(NULL);
    assert(allocs == 1 && builds == 3 && broadcasts == 3 && !frees);
    test_free(allocated); // Task lebt im Produkt weiter; hier Testende.
    reset(); build_result = -1;
    if (!setjmp(loop_end)) ws_push_task(NULL);
    assert(allocs == 1 && builds == 3 && !broadcasts && !frees);
    test_free(allocated);
    puts("OK: Produktions-HTTP/WebSocket: Heap-Puffer, Lebensdauer und Speicher-/Sende-/JSON-Fehler");
}
'''
with tempfile.TemporaryDirectory() as d:
    p = Path(d)
    (p / 'test.c').write_text(source)
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', str(p / 'test.c'),
                    '-o', str(p / 'test')], check=True)
    subprocess.run([str(p / 'test')], check=True)

    commands = Path(os.environ.get('P4_BUILD_DIR', str(repo / 'firmware/build'))) / 'compile_commands.json'
    if commands.exists():
        c = next(c for c in json.loads(commands.read_text())
                 if c['file'].endswith('/main/webserver.c'))
        args = shlex.split(c['command'])
        if Path(args[0]).exists():
            args[args.index('-o') + 1] = str(p / 'web-stack.o')
            args.append('-fstack-usage')
            subprocess.run(args, cwd=c['directory'], check=True)
            usage = (p / 'web-stack.su').read_text().splitlines()
            for name in ('ws_push_task', 'api_state_get'):
                row = next(x for x in usage if x.split('\t')[0].endswith(':' + name))
                size = int(row.split('\t')[1])
                assert size <= 512, (name, size)
                print(f'OK: Echter P4-Stackframe {name}: {size} Byte (Grenze 512)')
