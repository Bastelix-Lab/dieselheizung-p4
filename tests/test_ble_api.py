"""POST /api/ble: nur ganze, bekannte Befehle wirken; der Code gehoert dazu.

Uebersetzt den echten Handler aus firmware/main/webserver.c.
"""
from pathlib import Path
import subprocess, tempfile

repo = Path(__file__).resolve().parents[1]
web = (repo / 'firmware/main/webserver.c').read_text(encoding='utf-8')
a = web.index('static esp_err_t api_ble_post(')
handler = web[a:web.index('\n}\n', a) + 3]
assert '.uri = "/api/ble",       .method = HTTP_POST, .handler = api_ble_post' in web
assert 'httpd_register_uri_handler(server, &u_blep)' in web
# Die Antwort darf nie einen Schluessel tragen.
for datei in ['ble_link.c', 'ble_empfang.c']:
    for zeile in (repo / 'firmware/main' / datei).read_text(encoding='utf-8').splitlines():
        if 'cJSON_Add' in zeile:
            assert 'schluessel' not in zeile.lower(), zeile

code = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef int esp_err_t;
typedef struct { int x; } cJSON;
typedef struct { size_t content_len; const char *rumpf; size_t weg, stueck; } httpd_req_t;
static char protokoll[128], status[32]; static bool json_ok, gilt_naechste;
static int httpd_req_recv(httpd_req_t *r, char *ziel, size_t n) {
    size_t k = strlen(r->rumpf) - r->weg;
    if (k > n) k = n;
    if (r->stueck && k > r->stueck) k = r->stueck;
    memcpy(ziel, r->rumpf + r->weg, k); r->weg += k; return (int)k;
}
static void httpd_resp_set_status(httpd_req_t *r, const char *s) { (void)r; strcpy(status, s); }
static cJSON *cJSON_CreateObject(void) { static cJSON o; return &o; }
static void cJSON_AddBoolToObject(cJSON *o, const char *n, bool b) { (void)o; assert(!strcmp(n, "ok")); json_ok = b; }
static void ble_empfang_json(cJSON *o) { (void)o; }
static esp_err_t json_senden(httpd_req_t *r, cJSON *o) { (void)r; (void)o; return 0; }
static void kopplung_starten(void) { strcat(protokoll, "start;"); }
static void kopplung_beenden(void) { strcat(protokoll, "ende;"); }
static bool kopplung_antworten(uint32_t c, bool ja) {
    char t[32]; snprintf(t, sizeof(t), "%s%u;", ja ? "ja" : "nein", (unsigned)c); strcat(protokoll, t); return gilt_naechste;
}
static bool ble_fuehler_entfernen(const char *id) {
    strcat(protokoll, "weg:"); strcat(protokoll, id); strcat(protokoll, ";"); return gilt_naechste;
}
""" + handler + r"""
static void fall(const char *rumpf, size_t stueck, bool gilt, const char *soll, const char *soll_status) {
    httpd_req_t r = { .content_len = strlen(rumpf), .rumpf = rumpf, .stueck = stueck };
    protokoll[0] = 0; strcpy(status, "200"); gilt_naechste = gilt;
    api_ble_post(&r);
    if (strcmp(protokoll, soll) || strncmp(status, soll_status, 3) || json_ok != !strncmp(status, "200", 3)) {
        printf("FAIL \"%s\": %s %s\n", rumpf, protokoll, status); exit(1);
    }
}
int main(void) {
    fall("start", 0, true, "start;", "200");
    fall("start", 2, true, "start;", "200");                 // in Stuecken empfangen
    fall("ende", 0, true, "ende;", "200");
    fall("ja 021398", 0, true, "ja21398;", "200");           // fuehrende Null
    fall("nein 750126", 3, true, "nein750126;", "200");
    fall("ja 750126", 0, false, "ja750126;", "409");         // Code steht nicht mehr an
    fall("entfernen f2b64d6ec170", 0, true, "weg:f2b64d6ec170;", "200");
    fall("entfernen unbekannt", 0, false, "weg:unbekannt;", "409");
    const char *falsch[] = { "", "ja", "ja ", "ja 12345", "ja 1234567", "ja 12345x", "ja +12345", "ja 123456 ",
                             "start jetzt", "ende ", "START", "entfernen", "starte",
                             "entfernen 0123456789012345678901234567890123456789" };
    for (size_t i = 0; i < sizeof(falsch) / sizeof(falsch[0]); i++) fall(falsch[i], 0, true, "", "400");
    puts("OK: POST /api/ble: ganze Befehle, Code mit fuehrender Null, 409 bei veraltetem Code, 400 sonst");
}
"""
with tempfile.TemporaryDirectory() as tmp:
    p = Path(tmp)
    (p / 'test.c').write_text(code, encoding='utf-8')
    subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', '-g',
                    str(p / 'test.c'), '-o', str(p / 'test')], check=True)
    subprocess.run([str(p / 'test')], check=True)
