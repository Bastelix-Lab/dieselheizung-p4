"""Logzeilen ueber den Neustart: echtes logbuch.c und echter Endpunkt /api/log."""
from pathlib import Path
import json,subprocess,tempfile
repo=Path(__file__).resolve().parents[1]
web=(repo/'firmware/main/webserver.c').read_text()
api=web[web.index('static esp_err_t api_log_get('):web.index('// Update ueber Netz (POST /api/ota')]
api=api[:api.rindex('// ----')]
source=r'''
#define _GNU_SOURCE
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static size_t kopieren(char *d, const char *s, size_t n) {
    const size_t l = strlen(s); if (n) { const size_t k = l < n ? l : n - 1; memcpy(d, s, k); d[k] = 0; } return l; }
#define strlcpy kopieren
#include "logbuch.c"
int64_t esp_timer_get_time(void) { return 1000000; }
static vprintf_like_t haken;
vprintf_like_t esp_log_set_vprintf(vprintf_like_t f) { haken = f; return NULL; }
static bool kein_psram;
void *heap_caps_calloc(size_t n, size_t s, unsigned c) { (void)c; return kein_psram ? NULL : calloc(n, s); }
static void logge(const char *fmt, ...) { va_list a; va_start(a, fmt); haken(fmt, a); va_end(a); }
typedef struct { const char *query; } httpd_req_t;
static FILE *aus;
static esp_err_t httpd_req_get_url_query_str(httpd_req_t *r, char *p, size_t n) {
    if (!r->query || strlen(r->query) >= n) return ESP_FAIL;
    strcpy(p, r->query); return ESP_OK; }
static esp_err_t httpd_query_key_value(const char *q, const char *k, char *p, size_t n) {
    const char *t = strstr(q, k); if (!t || t[strlen(k)] != '=') return ESP_FAIL;
    t += strlen(k) + 1; const size_t l = strcspn(t, "&"); if (l >= n) return ESP_FAIL;
    memcpy(p, t, l); p[l] = 0; return ESP_OK; }
static esp_err_t httpd_resp_set_type(httpd_req_t *r, const char *t) { (void)r; (void)t; return ESP_OK; }
static esp_err_t httpd_resp_set_hdr(httpd_req_t *r, const char *a, const char *b) { (void)r; (void)a; (void)b; return ESP_OK; }
static esp_err_t httpd_resp_send_chunk(httpd_req_t *r, const char *t, int n) {
    (void)r; if (t) fwrite(t, 1, (size_t)n, aus); else fputc('\n', aus); return ESP_OK; }
'''+api+r'''
static void abruf(const char *q) { httpd_req_t r = { q }; assert(api_log_get(&r) == ESP_OK); }
// Neustart: alles weg ausser dem RTC-Speicher.
static void neustart(void) {
    free(s_text); free(s_frames); free(s_vorher);
    s_text = NULL; s_frames = NULL; s_vorher = NULL; s_lock = NULL;
    s_text_nr = s_frame_nr = s_rtc_nr = 0; s_vorher_anzahl = 99;
    atomic_store(&s_rtc_eingefroren, false);
    logbuch_init();
}
int main(int argc, char **argv) {
    assert(argc == 2); aus = fopen(argv[1], "w"); assert(aus);
    char z[LOGBUCH_VORHER_LAENGE];
    // Einschalten: Inhalt des RTC-Speichers ist zufaellig.
    srand(7); for (size_t i = 0; i < sizeof(s_rtc); i++) ((uint8_t *)s_rtc)[i] = (uint8_t)rand();
    neustart(); assert(logbuch_vorher_anzahl() == 0 && !logbuch_vorher_holen(0, z, sizeof(z)));
    abruf("was=vorher");                                                        // 0: leer
    // Wenige Zeilen, Sonderzeichen, Farbcodes, Leerzeile, zu lange Zeile mit Umlaut an der Schnittkante.
    logge("I (1) a: erste\n"); logge("\033[0;31mE (2) b: \"Zitat\" \\ ü\033[0m\n"); logge("\n");
    char lang[200]; memset(lang, 'x', sizeof(lang)); memcpy(lang + 118, "ü", 2); lang[150] = 0; logge("%s", lang);
    neustart(); abruf("was=vorher"); abruf("was=vorher&seit=2"); abruf(NULL);   // 1, 2, 3
    assert(logbuch_vorher_anzahl() == 3);
    // Der naechste Neustart zeigt den letzten Lauf, nicht den vorletzten.
    for (int i = 0; i < 1000; i++) logge("zeile %d", i);
    neustart(); abruf("was=vorher");                                            // 4: 936..999
    // Ausfall: Ursache einfrieren, Folgefehler verdraengen sie nicht.
    logge("RX buffer alloc failed"); logbuch_vorher_einfrieren(true);
    for (int i = 0; i < 1000; i++) logge("Timeout %d", i);
    assert(logbuch_text_stand() == 1001);                                       // normaler Ring laeuft weiter
    neustart(); abruf("was=vorher");                                            // 5
    // Verbindung wieder da: Aufzeichnung laeuft weiter.
    logge("A"); logbuch_vorher_einfrieren(true); logge("B"); logbuch_vorher_einfrieren(false); logge("C");
    neustart(); abruf("was=vorher");                                            // 6: A, C
    // Absturz mitten im Schreiben: Nur die angefangene Zeile fehlt.
    for (int i = 0; i < 70; i++) logge("n%d", i);
    s_rtc[69 % LOGBUCH_VORHER_ZEILEN].text[1] ^= 1;
    neustart(); abruf("was=vorher");                                            // 7: n6..n68
    // Ohne Platz fuer die Kopie laeuft das Geraet weiter.
    logge("D"); free(s_vorher); kein_psram = true; rtc_uebernehmen(); assert(logbuch_vorher_anzahl() == 0 && !s_vorher);
    fclose(aus); return 0;
}
'''
stubs={'esp_attr.h':'#pragma once\n#define RTC_NOINIT_ATTR\n',
 'esp_heap_caps.h':'#pragma once\n#include <stddef.h>\n#define MALLOC_CAP_SPIRAM 1\nvoid *heap_caps_calloc(size_t,size_t,unsigned);\n',
 'esp_log.h':'#pragma once\n#include <stdarg.h>\n#define ESP_LOGI(t,...) ((void)(t))\n#define ESP_LOGE(t,...) ((void)(t))\ntypedef int (*vprintf_like_t)(const char*,va_list);\nvprintf_like_t esp_log_set_vprintf(vprintf_like_t);\n',
 'esp_timer.h':'#pragma once\n#include <stdint.h>\nint64_t esp_timer_get_time(void);\n',
 'freertos/FreeRTOS.h':'#pragma once\n#include <stdint.h>\n#include <stdbool.h>\ntypedef int esp_err_t;\n#define ESP_OK 0\n#define ESP_FAIL -1\n#define pdTRUE 1\n#define pdMS_TO_TICKS(x) (x)\n',
 'freertos/semphr.h':'#pragma once\ntypedef int *SemaphoreHandle_t;\nstatic int sperre_da,sperre_zu;\nstatic inline SemaphoreHandle_t xSemaphoreCreateMutex(void){sperre_zu=0;return &sperre_da;}\nstatic inline int xSemaphoreTake(SemaphoreHandle_t s,unsigned t){(void)t;if(!s||sperre_zu)return 0;sperre_zu=1;return 1;}\nstatic inline void xSemaphoreGive(SemaphoreHandle_t s){(void)s;sperre_zu=0;}\n'}
with tempfile.TemporaryDirectory() as tmp:
    p=Path(tmp)
    for name,inhalt in stubs.items():
        (p/'s'/name).parent.mkdir(parents=True,exist_ok=True);(p/'s'/name).write_text(inhalt)
    (p/'t.c').write_text(source)
    # Wie auf dem P4: char ist beim RISC-V vorzeichenlos, sonst fielen Umlaute weg.
    subprocess.run(['cc','-std=c11','-funsigned-char','-Wall','-Wextra','-Werror','-Wno-unused-function','-fsanitize=undefined,address','-g',
      f'-I{p/"s"}',f'-I{repo/"firmware/main"}',str(p/'t.c'),'-o',str(p/'t')],check=True)
    subprocess.run([str(p/'t'),str(p/'aus')],check=True)
    a=[json.loads(z) for z in (p/'aus').read_bytes().decode('utf-8').splitlines()]
assert len(a)==8,a
assert a[0]=={'stand':0,'ab':0,'zeilen':[]}
assert a[1]['zeilen'][:2]==['I (1) a: erste','E (2) b: "Zitat" \\ ü'] and a[1]['stand']==3, a[1]
assert a[1]['zeilen'][2]=='x'*118, a[1]['zeilen'][2]      # 119. Byte waere ein halbes ü
assert a[2]['ab']==2 and len(a[2]['zeilen'])==1
assert a[3]['zeilen']==[]                                  # eigener Ring ist nach dem Neustart leer
assert a[4]['zeilen']==[f'zeile {i}' for i in range(936,1000)]
assert a[5]['zeilen']==['RX buffer alloc failed']
assert a[6]['zeilen']==['A','C']
assert a[7]['zeilen']==[f'n{i}' for i in range(6,69)]
wifi=(repo/'firmware/main/wifi.c').read_text()
schritt=wifi[wifi.index('static void c6_waechter_schritt(void) {'):wifi.index('// Setzt die AP-Konfiguration.')]
assert schritt.index('groesster Block')<schritt.index('logbuch_vorher_einfrieren(true)')  # Speicherstand gehoert zur Ursache
print('OK: Logzeilen vor dem Neustart: Zufallsinhalt, Ueberlauf, Einfrieren, halbe Zeile, UTF-8, gueltiges JSON')
