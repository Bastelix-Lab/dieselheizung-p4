#include <math.h>
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <netdb.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_http_client.h"
#include "nvs.h"
#include "cJSON.h"
#include "wlan.h"
#include "heizung.h"

static const char *TAG = "heizung";

#define NVS_BEREICH   "fuehler"
#define NVS_NAME      "name"
#define NVS_ANZNAME   "anzname"

// Grenzen der Heizung (raumtemp.h dort). Wird hier gespiegelt, damit gar
// nicht erst gesendet wird, was drueben ohnehin abgelehnt wuerde.
#define GRAD_MIN   (-40.0f)
#define GRAD_MAX     60.0f

#define HTTP_FRIST_MS   5000

// Reicht fuer /api/settings; laengere Antworten werden verworfen statt
// halb ausgewertet.
#define SETTINGS_PUFFER 2048

// Tank- und Verbrauchsdaten machen /api/state inzwischen groesser als
// 1 kB. Der begrenzte Heap-Puffer bleibt auch bei kuenftigen Erweiterungen
// sicher: http_holen verwirft eine zu lange Antwort vollstaendig.
#define ZUSTAND_PUFFER  2048

static char s_adresse[16];                       // ermittelte IPv4-Adresse
static char s_ble_adr[13], s_ble_schluessel[33];  // Anmeldung fuer den BLE-Empfang
static char s_name[HEIZUNG_NAME_MAX];
static bool s_name_gelesen = false;
static bool s_regelt_bekannt;
static bool s_regelt;
static int64_t s_regelt_gefragt_us;

// Von der Heizung zurueckgemeldeter Name. Im NVS, damit nach dem
// Aufwachen sofort der richtige auf dem Bild steht und nicht erst nach
// der ersten geglueckten Meldung.
static char s_anzname[HEIZUNG_NAME_MAX];
static bool s_anzname_gelesen = false;

// ---------------------------------------------------------------------
// Adresse
// ---------------------------------------------------------------------
esp_err_t heizung_suchen(void) {
    // Am Hotspot der Heizung ist die Suche schon zu Ende, bevor sie
    // anfaengt: Wer den AP aufspannt, ist auch das Gateway. Das spart
    // eine Namensaufloesung pro Aufwachen — und Funkzeit ist beim
    // Akkubetrieb das Teuerste, was es gibt.
    if (wlan_lage() == WLAN_LAGE_HEIZUNGS_AP && wlan_gateway()[0] != '0') {
        strlcpy(s_adresse, wlan_gateway(), sizeof(s_adresse));
        ESP_LOGI(TAG, "am Hotspot — die Heizung ist das Gateway (%s)", s_adresse);
        return ESP_OK;
    }

    // "dieselheizung.local" loest LWIP selbst per mDNS auf
    // (CONFIG_LWIP_DNS_SUPPORT_MDNS_QUERIES). Dafuer braucht es keine
    // eigene mDNS-Komponente — die waere nur noetig, wenn der Fuehler
    // selbst einen Dienst ankuendigen wollte, und das tut er nicht.
    struct addrinfo hinweis = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM };
    struct addrinfo *treffer = NULL;

    const int err = getaddrinfo(HEIZUNG_HOSTNAME, "80", &hinweis, &treffer);
    if (err != 0 || !treffer) {
        ESP_LOGW(TAG, "%s nicht gefunden (mDNS-Fehler %d) — laeuft die Heizung "
                      "und haengt sie im selben Netz?", HEIZUNG_HOSTNAME, err);
        return ESP_ERR_NOT_FOUND;
    }

    const struct sockaddr_in *sa = (struct sockaddr_in *)treffer->ai_addr;
    inet_ntoa_r(sa->sin_addr, s_adresse, sizeof(s_adresse));
    freeaddrinfo(treffer);

    ESP_LOGI(TAG, "gefunden: %s = %s", HEIZUNG_HOSTNAME, s_adresse);
    return ESP_OK;
}

const char *heizung_adresse(void) { return s_adresse; }

void heizung_adresse_vergessen(void) { s_adresse[0] = '\0'; }

// ---------------------------------------------------------------------
// Geraetename
// ---------------------------------------------------------------------
// Kuerzt auf hoechstens max_bytes Nutzbytes, ohne ein UTF-8-Zeichen zu
// zerschneiden. Die Heizung kuerzt mit strlcpy, also stumpf nach Byte —
// traefe das die Mitte eines Umlauts, staende in ihrer Liste ein halbes
// Zeichen und in der Anzeige ein Kaestchen. Wer selbst sauber kuerzt,
// laesst es gar nicht erst dazu kommen.
static void utf8_kuerzen(char *text, size_t max_bytes) {
    if (strlen(text) <= max_bytes) return;
    size_t n = max_bytes;
    while (n > 0 && ((unsigned char)text[n] & 0xC0) == 0x80) n--;  // Fortsetzungsbytes
    text[n] = '\0';
}

const char *heizung_geraetename(void) {
    if (s_name_gelesen) return s_name;

    nvs_handle_t h;
    bool aus_nvs = false;
    if (nvs_open(NVS_BEREICH, NVS_READONLY, &h) == ESP_OK) {
        size_t len = sizeof(s_name);
        aus_nvs = (nvs_get_str(h, NVS_NAME, s_name, &len) == ESP_OK);
        nvs_close(h);
    }

    // Merken darf man sich nur einen fertigen Namen. Steht keiner im NVS,
    // haengt er an der eigenen MAC — und die kennt erst wlan_start(). Wer
    // vorher fragt (das erste Bild entsteht vor dem Verbindungsaufbau),
    // bekommt sonst "Raumfuehler" ohne die vier Stellen, und ausgerechnet
    // dieser Rumpf setzte sich fuer den ganzen Durchlauf fest.
    bool vollstaendig = true;

    if (!aus_nvs) {
        // Standardname mit den letzten vier Stellen der eigenen MAC.
        // Zwei fabrikneue Fuehler hiessen sonst beide "Raumfuehler" und
        // waeren in der Auswahlliste der Heizung nicht auseinanderzuhalten
        // — dort steht nur Name und Temperatur, nicht die ID. Der Suffix
        // kostet nichts und macht sie ohne jede Einrichtung eindeutig.
        const char *id = wlan_id();
        const size_t l = strlen(id);
        snprintf(s_name, sizeof(s_name), "Raumfühler%s%s",
                 l ? " " : "", (l >= 4) ? id + l - 4 : id);
        vollstaendig = (l > 0);
    }

    // 23 Nutzbytes plus Nullbyte — mehr nimmt die Heizung nicht an
    // (RAUMTEMP_NAME_MAX). Gilt in BYTE, nicht in Zeichen: Ein Umlaut
    // zaehlt doppelt.
    utf8_kuerzen(s_name, HEIZUNG_NAME_MAX - 1);
    s_name_gelesen = vollstaendig;
    return s_name;
}

esp_err_t heizung_geraetename_setzen(const char *name) {
    if (!name || !*name) return ESP_ERR_INVALID_ARG;
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_BEREICH, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_str(h, NVS_NAME, name);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err == ESP_OK) {
        strlcpy(s_name, name, sizeof(s_name));
        utf8_kuerzen(s_name, HEIZUNG_NAME_MAX - 1);
        s_name_gelesen = true;
    }
    return err;
}

// ---------------------------------------------------------------------
// Melden
// ---------------------------------------------------------------------
// Zahl mit einer Nachkommastelle und PUNKT als Trenner — die Heizung
// liest den Wert mit strtof, und das erwartet den Punkt. Ein Komma wuerde
// stillschweigend nach der ganzen Zahl abschneiden: aus 21,4 wuerden 21.
// Ohne %f, weil dessen Fliesskomma-Unterstuetzung an einer sdkconfig-
// Option haengt (siehe zahl_text in main.c).
static void zahl_punkt(float wert, char *puffer, size_t len) {
    long zehntel = lroundf(wert * 10.0f);
    const char *vz = (zehntel < 0) ? "-" : "";
    long betrag = labs(zehntel);
    snprintf(puffer, len, "%s%ld.%ld", vz, betrag / 10, betrag % 10);
}

// Der Geraetename darf Leer- und Sonderzeichen enthalten ("Bad oben").
// Ungeschuetzt in die Adresse geschrieben, endet die Abfrage beim ersten
// Leerzeichen — die Heizung sieht dann einen abgeschnittenen Namen oder
// gar keinen. Sie entpackt %XX selbst wieder.
static void url_packen(const char *text, char *ziel, size_t len) {
    size_t n = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p && n + 4 < len; p++) {
        if (isalnum(*p) || *p == '-' || *p == '_' || *p == '.' || *p == '~') {
            ziel[n++] = (char)*p;
        } else {
            n += snprintf(&ziel[n], len - n, "%%%02X", *p);
        }
    }
    ziel[n] = '\0';
}

// Ein GET, dessen Rumpf man behalten will. Der Rueckgabewert sagt nur, ob
// die Heizung ueberhaupt sauber geantwortet hat; was drinsteht, wertet der
// Aufrufer aus.
static esp_err_t http_holen(const char *url, char *rumpf, size_t len) {
    esp_http_client_config_t cfg = {
        .url                   = url,
        .method                = HTTP_METHOD_GET,
        .timeout_ms            = HTTP_FRIST_MS,
        .disable_auto_redirect = true,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) return ESP_ERR_NO_MEM;

    rumpf[0] = '\0';
    esp_err_t err = esp_http_client_open(client, 0);
    if (err == ESP_OK) {
        const int64_t laenge = esp_http_client_fetch_headers(client);
        const int status = esp_http_client_get_status_code(client);
        if (laenge < 0 || status != 200 || laenge >= (int64_t)len) {
            err = ESP_FAIL;
        } else {
            size_t benutzt = 0;
            for (;;) {
                // Auch bei chunked ohne Content-Length muss genau das
                // Ende der Antwort ankommen. Ein zusaetzliches Byte prueft
                // die Grenze, ohne in den Nullabschluss zu schreiben.
                char extra;
                const size_t platz = len - 1 - benutzt;
                const int gelesen = esp_http_client_read(client,
                    platz ? rumpf + benutzt : &extra, platz ? (int)platz : 1);
                if (gelesen < 0 || (!platz && gelesen > 0)) {
                    err = ESP_FAIL;
                    break;
                }
                benutzt += (size_t)gelesen;
                rumpf[benutzt] = '\0';
                const bool fertig = esp_http_client_is_complete_data_received(client);
                if (!gelesen || (fertig && (size_t)gelesen < platz)) {
                    if (!fertig || (laenge > 0 && benutzt != (size_t)laenge))
                        err = ESP_FAIL;
                    break;
                }
            }
        }
        if (err != ESP_OK) {
            rumpf[0] = '\0';
            ESP_LOGW(TAG, "HTTP-Antwort unvollstaendig/zu lang (Status %d) auf %s",
                     status, url);
        }
    }
    esp_http_client_cleanup(client);
    return err;
}

bool heizung_regelt_uns(void) {
    // Neue Heizungen melden die Auswahl direkt mit der Messwert-Antwort.
    // Fuer aeltere Firmware wird /api/settings einmal pro Wachzyklus gelesen.
    // esp_timer_get_time beginnt nach jedem Tiefschlaf wieder bei null.
    // Diese Cache-Zeitmarke darf deshalb keinen Tiefschlaf ueberleben.
    bool gemerkt = s_regelt;
    int64_t gefragt_us = s_regelt_gefragt_us;
    const  int64_t               jetzt_us   = esp_timer_get_time();

    if (s_regelt_bekannt && jetzt_us >= gefragt_us &&
        jetzt_us - gefragt_us < (int64_t)HEIZUNG_REGELFUEHLER_FRIST_S * 1000000)
        return gemerkt;

    if (!s_adresse[0] && heizung_suchen() != ESP_OK) return gemerkt;

    // Der Puffer gehoert auf den Heap, NICHT auf den Stack: /api/settings
    // ist die laengste Antwort der Heizung, und der Task hat nur wenige
    // Kilobyte. Ein Array dieser Groesse als lokale Variable sprengt ihn
    // und das Geraet startet mitten in der ersten Meldung neu.
    char url[96];
    char *rumpf = malloc(SETTINGS_PUFFER);
    if (!rumpf) return gemerkt;

    snprintf(url, sizeof(url), "http://%s/api/settings", s_adresse);
    if (http_holen(url, rumpf, SETTINGS_PUFFER) != ESP_OK) {
        free(rumpf);
        return gemerkt;
    }

    cJSON *o = cJSON_Parse(rumpf);
    if (!o) {
        // Passiert, wenn die Antwort laenger war als der Puffer. Dann
        // lieber den alten Stand behalten als eine falsche Auskunft geben.
        ESP_LOGW(TAG, "/api/settings nicht lesbar (%d Byte)", (int)strlen(rumpf));
        free(rumpf);
        return gemerkt;
    }
    free(rumpf);

    const cJSON *rf = cJSON_GetObjectItemCaseSensitive(o, "regelfuehler");
    if (cJSON_IsString(rf) && rf->valuestring) {
        gemerkt    = (strcmp(rf->valuestring, wlan_id()) == 0);
        s_regelt = gemerkt;
        s_regelt_gefragt_us = jetzt_us;
        s_regelt_bekannt = true;
        if (!gemerkt)
            ESP_LOGI(TAG, "Regelfuehler ist \"%s\", wir sind \"%s\"",
                     rf->valuestring[0] ? rf->valuestring : "(keiner)", wlan_id());
    }
    cJSON_Delete(o);
    return gemerkt;
}

// ---------------------------------------------------------------------
// Zustand
// ---------------------------------------------------------------------
// Zahl aus dem JSON holen, egal ob sie als Zahl oder als Zeichenkette
// kommt. Das ist keine Bequemlichkeit: Ob "soll" mit 21 oder "21.0"
// beantwortet wird, haengt drueben am Ausgabecode, und ein stumm auf 0
// gefallener Sollwert waere auf dem Display nicht als Fehler zu
// erkennen.
static bool json_zahl(const cJSON *o, const char *feld, float *ziel) {
    const cJSON *w = cJSON_GetObjectItemCaseSensitive(o, feld);
    if (cJSON_IsNumber(w))                       { *ziel = (float)w->valuedouble; return true; }
    if (cJSON_IsString(w) && w->valuestring)     { *ziel = strtof(w->valuestring, NULL); return true; }
    return false;
}

static bool json_wahrheit(const cJSON *o, const char *feld, bool *ziel) {
    const cJSON *w = cJSON_GetObjectItemCaseSensitive(o, feld);
    if (cJSON_IsBool(w))   { *ziel = cJSON_IsTrue(w);      return true; }
    if (cJSON_IsNumber(w)) { *ziel = (w->valueint != 0);   return true; }
    return false;
}

esp_err_t heizung_zustand_lesen(heizung_zustand_t *zustand) {
    if (!zustand) return ESP_ERR_INVALID_ARG;
    memset(zustand, 0, sizeof(*zustand));

    if (!s_adresse[0] && heizung_suchen() != ESP_OK) return ESP_ERR_NOT_FOUND;

    // Auf den Heap, aus demselben Grund wie bei /api/settings: Der Task
    // hat nur wenige Kilobyte Stack, und ein Feld dieser Groesse als
    // lokale Variable reisst ihn mitten im Bildaufbau ein.
    char url[96];
    char *rumpf = malloc(ZUSTAND_PUFFER);
    if (!rumpf) return ESP_ERR_NO_MEM;

    snprintf(url, sizeof(url), "http://%s/api/state", s_adresse);
    if (http_holen(url, rumpf, ZUSTAND_PUFFER) != ESP_OK) {
        free(rumpf);
        // Anders als beim Melden wird die Adresse hier NICHT verworfen:
        // Der Zustand ist Beiwerk fuers Display. Wenn eine Abfrage
        // danebengeht, soll nicht die naechste Meldung — die eigentliche
        // Aufgabe — eine neue Namensaufloesung bezahlen muessen.
        return ESP_FAIL;
    }

    cJSON *o = cJSON_Parse(rumpf);
    free(rumpf);
    if (!o) {
        ESP_LOGW(TAG, "/api/state nicht lesbar");
        return ESP_FAIL;
    }

    const bool vollstaendig = json_zahl(o, "ist", &zustand->ist) &&
        json_zahl(o, "soll", &zustand->soll) &&
        json_wahrheit(o, "on", &zustand->an) &&
        json_wahrheit(o, "fest_hz", &zustand->fest_hz) &&
        json_wahrheit(o, "bus_ok", &zustand->bus_ok);
    if (!vollstaendig) { cJSON_Delete(o); return ESP_FAIL; }

    const cJSON *fehler = cJSON_GetObjectItemCaseSensitive(o, "error");
    if (cJSON_IsNumber(fehler)) zustand->fehler = fehler->valueint;

    const cJSON *text = cJSON_GetObjectItemCaseSensitive(o, "run_text");
    if (cJSON_IsString(text) && text->valuestring)
        strlcpy(zustand->lauftext, text->valuestring, sizeof(zustand->lauftext));

    const cJSON *quelle = cJSON_GetObjectItemCaseSensitive(o, "temp_quelle");
    if (cJSON_IsString(quelle) && quelle->valuestring)
        strlcpy(zustand->temp_quelle, quelle->valuestring, sizeof(zustand->temp_quelle));

    cJSON_Delete(o);
    zustand->gueltig = zustand->bus_ok;
    return ESP_OK;
}

const char *heizung_anzeigename(void) {
    if (!s_anzname_gelesen) {
        nvs_handle_t h;
        const esp_err_t err = nvs_open(NVS_BEREICH, NVS_READONLY, &h);
        if (err == ESP_OK) {
            size_t len = sizeof(s_anzname);
            nvs_get_str(h, NVS_ANZNAME, s_anzname, &len);
            nvs_close(h);
        }

        // Nur einen GEGLUECKTEN Blick als erledigt merken. Sonst gilt ein
        // Fehlschlag — etwa weil das NVS noch gar nicht eingerichtet war —
        // fuer den Rest des Durchlaufs als "da steht nichts", und auf dem
        // Display bleibt der Werksname stehen, obwohl an der Heizung
        // laengst ein Name vergeben ist.
        //
        // ESP_ERR_NVS_NOT_FOUND heisst dagegen wirklich "kein Eintrag" und
        // ist eine gueltige Auskunft.
        if (err == ESP_OK || err == ESP_ERR_NVS_NOT_FOUND) s_anzname_gelesen = true;
    }
    // Solange nichts hinterlegt ist, ist der eigene Name die richtige
    // Auskunft — genau das gibt die Heizung dann auch zurueck.
    return s_anzname[0] ? s_anzname : heizung_geraetename();
}

// Uebernimmt den von der Heizung zurueckgegebenen Namen fuers Display.
// Geschrieben wird nur bei echter Aenderung: Der Flash haelt nicht
// beliebig viele Schreibvorgaenge aus, und gemeldet wird jede Minute.
static void anzeigename_uebernehmen(const char *name) {
    if (!name || !*name) return;
    (void)heizung_anzeigename();              // NVS-Stand einlesen

    // Bekommen wir unseren EIGENEN Namen zurueck, ist an der Heizung
    // keiner hinterlegt. Dann darf auch hier keiner stehenbleiben: Sonst
    // zeigte das Display weiter "Wohnzimmer", nachdem jemand das Feld
    // drueben geleert hat — und ein Zuruecksetzen fuehrte nicht zurueck.
    char neu[HEIZUNG_NAME_MAX] = {0};
    if (strcmp(name, heizung_geraetename()) != 0) {
        strlcpy(neu, name, sizeof(neu));
        utf8_kuerzen(neu, HEIZUNG_NAME_MAX - 1);
    }

    if (strcmp(s_anzname, neu) == 0) return;  // nichts geaendert
    strlcpy(s_anzname, neu, sizeof(s_anzname));
    s_anzname_gelesen = true;

    // Geschrieben wird nur bei echter Aenderung: Gemeldet wird jede
    // Minute, und der Flash haelt nicht beliebig viele Schreibvorgaenge
    // aus.
    nvs_handle_t h;
    if (nvs_open(NVS_BEREICH, NVS_READWRITE, &h) == ESP_OK) {
        if (s_anzname[0]) nvs_set_str(h, NVS_ANZNAME, s_anzname);
        else              nvs_erase_key(h, NVS_ANZNAME);
        nvs_commit(h);
        nvs_close(h);
    }

    if (s_anzname[0])
        ESP_LOGI(TAG, "die Heizung nennt uns \"%s\" — das kommt aufs Display "
                      "(gemeldet wird weiter \"%s\")",
                 s_anzname, heizung_geraetename());
    else
        ESP_LOGI(TAG, "an der Heizung ist kein Name mehr hinterlegt — "
                      "wieder \"%s\"", heizung_geraetename());
}

static void antwort_auswerten(const char *json, heizung_antwort_t *a) {
    cJSON *o = cJSON_Parse(json);
    if (!o) return;

    const cJSON *ok = cJSON_GetObjectItemCaseSensitive(o, "ok");
    if (cJSON_IsBool(ok)) a->angenommen = cJSON_IsTrue(ok);

    // Die Heizung bestaetigt die BLE-Anmeldung. Fehlt das Feld,
    // kennt sie BLE noch nicht — dann ist das kein Fehler.
    const cJSON *ble = cJSON_GetObjectItemCaseSensitive(o, "ble");
    if (cJSON_IsBool(ble))
        ESP_LOGI(TAG, "BLE-Anmeldung %s", cJSON_IsTrue(ble) ? "steht" : "NICHT angenommen");

    // Die Heizung sagt auch, ob unsere Pakete bei ihr ankommen —
    // nur dann darf die Regelung an BLE haengen (siehe meldetakt.h).
    const cJSON *empfang = cJSON_GetObjectItemCaseSensitive(o, "ble_empfang");
    if (cJSON_IsBool(empfang)) {
        a->ble_bekannt = true;
        a->ble_empfang = cJSON_IsTrue(empfang);
    }
    const cJSON *takt = cJSON_GetObjectItemCaseSensitive(o, "wlan_takt_s");
    if (cJSON_IsNumber(takt) && takt->valuedouble > 0 && takt->valuedouble < 86400)
        a->wlan_takt_s = (uint32_t)takt->valuedouble;

    const cJSON *quelle = cJSON_GetObjectItemCaseSensitive(o, "quelle");
    if (cJSON_IsString(quelle) && quelle->valuestring)
        strlcpy(a->quelle, quelle->valuestring, sizeof(a->quelle));

    const cJSON *grad = cJSON_GetObjectItemCaseSensitive(o, "grad");
    if (cJSON_IsNumber(grad)) a->grad = grad->valueint;

    // Seit dem 10.08.2026 gibt die Heizung den gueltigen Namen zurueck:
    // den bei ihr hinterlegten, sonst den gerade gemeldeten. Sie ist damit
    // idempotent und laesst sich stumpf uebernehmen.
    const cJSON *name = cJSON_GetObjectItemCaseSensitive(o, "name");
    if (a->angenommen && cJSON_IsString(name) && name->valuestring)
        anzeigename_uebernehmen(name->valuestring);

    // Ob wir regeln, steht NICHT in dieser Antwort: "quelle" ist der Name
    // der Quelle, deren Wert gerade gilt — und der ist "keine", solange
    // die Heizung ueberhaupt keinen gueltigen Wert hat, auch wenn unserer
    // gerade angenommen wurde. Ein Namensvergleich waere ausserdem
    // untauglich, weil zwei fabrikneue Fuehler gleich heissen. Massgeblich
    // ist die ID des Regelfuehlers, und die steht in /api/settings.
    const cJSON *regelt = cJSON_GetObjectItemCaseSensitive(o, "regelt_uns");
    if (cJSON_IsBool(regelt)) {
        s_regelt = cJSON_IsTrue(regelt);
        s_regelt_gefragt_us = esp_timer_get_time();
        s_regelt_bekannt = true;
    }
    a->regelt_uns = heizung_regelt_uns();

    cJSON_Delete(o);
}

// Gemeldet wird der ROHE Messwert, ohne jede Korrektur. Der Ausgleich fuer
// Eigenwaerme und Aufstellort sitzt seit dem 10.08.2026 in der Heizung, pro
// Fuehler-ID. Wer hier zusaetzlich einen Offset einbaute — die urspruengliche
// Auftragsgrundlage sah genau das vor —, zoege zweimal ab.
void heizung_ble_anmeldung(const char *adresse_hex, const char *schluessel_hex) {
    if (!adresse_hex || !schluessel_hex || strlen(adresse_hex) != 12 ||
        strlen(schluessel_hex) != 32) {
        s_ble_adr[0] = s_ble_schluessel[0] = '\0';
        return;
    }
    strlcpy(s_ble_adr, adresse_hex, sizeof(s_ble_adr));
    strlcpy(s_ble_schluessel, schluessel_hex, sizeof(s_ble_schluessel));
}

esp_err_t heizung_melden(float grad_c, float feuchte_prozent,
                         heizung_antwort_t *antwort) {
    if (isnan(grad_c) || grad_c < GRAD_MIN || grad_c > GRAD_MAX) {
        ESP_LOGW(TAG, "Messwert unplausibel — es wird nichts gemeldet");
        return ESP_ERR_INVALID_ARG;
    }
    if (!s_adresse[0] && heizung_suchen() != ESP_OK) return ESP_ERR_NOT_FOUND;

    char t[12], name[HEIZUNG_NAME_MAX * 3];
    zahl_punkt(grad_c, t, sizeof(t));
    url_packen(heizung_geraetename(), name, sizeof(name));

    char url[320];
    int n = snprintf(url, sizeof(url), "http://%s/api/raumtemp?t=%s&name=%s&id=%s",
                     s_adresse, t, name, wlan_id());
    // BLE-Anmeldung: bei jeder Meldung mit, die Heizung schreibt nur
    // bei einer Aenderung. Aeltere Heizungen ignorieren die Parameter.
    if (s_ble_adr[0] && n > 0 && n < (int)sizeof(url))
        n += snprintf(&url[n], sizeof(url) - n, "&ble=%s&key=%s", s_ble_adr, s_ble_schluessel);
    if (n < 0 || n >= (int)sizeof(url)) return ESP_ERR_INVALID_SIZE;
    // Feuchte ist optional und rein informativ; sie erscheint ueber die
    // Heizung als eigene HA-Entitaet. Ein unplausibler Wert waere kein
    // Grund, die Temperaturmeldung fallenzulassen — also nur weglassen.
    if (!isnan(feuchte_prozent) && feuchte_prozent >= 0.0f && feuchte_prozent <= 100.0f)
        snprintf(&url[n], sizeof(url) - n, "&feuchte=%d", (int)lroundf(feuchte_prozent));

    esp_http_client_config_t cfg = {
        .url             = url,
        .method          = HTTP_METHOD_GET,
        .timeout_ms      = HTTP_FRIST_MS,
        .disable_auto_redirect = true,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) return ESP_ERR_NO_MEM;

    esp_err_t err = esp_http_client_open(client, 0);
    if (err == ESP_OK) {
        const int laenge = esp_http_client_fetch_headers(client);
        const int status = esp_http_client_get_status_code(client);

        char rumpf[384] = {0};      // Antwort mit BLE-Feldern ~200 Byte
        const int gelesen = esp_http_client_read_response(
            client, rumpf, (int)sizeof(rumpf) - 1);
        if (gelesen > 0) rumpf[gelesen] = '\0';

        if (status == 200) {
            ESP_LOGD(TAG, "Antwort: %s", rumpf);
            if (antwort) {
                memset(antwort, 0, sizeof(*antwort));
                antwort_auswerten(rumpf, antwort);
            }
        } else {
            ESP_LOGW(TAG, "Heizung antwortet mit HTTP %d (%d Byte)", status, laenge);
            err = ESP_FAIL;
        }
    }

    if (err != ESP_OK) {
        // Der haeufigste Grund ist eine veraltete Adresse: Die Heizung hat
        // per DHCP eine neue bekommen. Deshalb die gemerkte verwerfen —
        // die naechste Meldung sucht dann von selbst neu, ohne dass jemand
        // etwas zuruecksetzen muss.
        ESP_LOGW(TAG, "Meldung fehlgeschlagen (%s) — Adresse wird verworfen",
                 esp_err_to_name(err));
        heizung_adresse_vergessen();
    }

    esp_http_client_cleanup(client);
    return err;
}
