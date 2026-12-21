#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "nvs.h"
#include "board_i2c.h"
#include "sht_sensor.h"
#include "mqtt.h"
#include "raumtemp.h"

static const char *TAG = "raumtemp";
static const char *NVS_NAMESPACE = "heizung";

typedef struct {
    bool     gueltig;
    int8_t   grad_c;
    int16_t  grad_dC;
    int64_t  stand_us;
    char     name[RAUMTEMP_NAME_MAX];
    char     id[RAUMTEMP_ID_MAX];      // Schluessel; leer bei lokaler Quelle
} quelle_t;

static quelle_t s_extern;
static quelle_t s_lokal;
// Alle gesehenen externen Melder — auch die, die gerade nicht regeln. Ohne
// diese Liste koennte man in den Einstellungen keinen anderen auswaehlen:
// man wuesste ja nicht, dass es ihn gibt.
static quelle_t s_fuehler[RAUMTEMP_FUEHLER_MAX];
static char     s_regelfuehler[RAUMTEMP_ID_MAX];   // ID, nicht Name
static int16_t  s_offset_dK;          // wird vom lokalen Sensor abgezogen
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

// Was der Anwender je Fuehler eingestellt hat: Korrektur und Name. Getrennt
// von s_fuehler[] gehalten, weil beide Listen verschieden lange leben: Aus
// s_fuehler faellt ein Melder, der sich laenger nicht gemeldet hat — seine
// Einstellungen sollen das aber nicht mitnehmen. Wer einen Fuehler eine Woche
// vom Strom nimmt, will ihn danach nicht neu einmessen und neu benennen.
typedef struct {
    char    id[RAUMTEMP_ID_MAX];      // leer = Platz frei
    int16_t offset_dK;
    char    name[RAUMTEMP_NAME_MAX];  // leer = der gemeldete Name gilt
} fuehler_cfg_t;
static fuehler_cfg_t s_cfg[RAUMTEMP_KORREKTUR_MAX];

// Rundet kaufmaennisch und schneidet auf den plausiblen Bereich zu.
// Rueckgabe false = unbrauchbarer Wert.
static bool nach_grad(float roh, int8_t *out) {
    if (!(roh >= (float)RAUMTEMP_MIN_C && roh <= (float)RAUMTEMP_MAX_C))
        return false;                 // faengt auch NaN ab
    int g = (int)(roh + (roh >= 0 ? 0.5f : -0.5f));
    if (g < RAUMTEMP_MIN_C) g = RAUMTEMP_MIN_C;
    if (g > RAUMTEMP_MAX_C) g = RAUMTEMP_MAX_C;
    *out = (int8_t)g;
    return true;
}

// NVS ausserhalb der Sperre: ein Flash-Schreibvorgang gehoert nicht in einen
// kritischen Abschnitt.
static void regelfuehler_speichern(const char *name) {
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_str(h, "regelfuehler", name ? name : "");
    nvs_commit(h);
    nvs_close(h);
}

// Die ganze Tabelle als ein Blob statt ein NVS-Schluessel je Fuehler: ein
// NVS-Schluessel darf nur 15 Zeichen lang sein, eine Fuehler-ID bis zu 19 —
// aus der ID liesse sich also gar kein Schluessel bilden, ohne sie zu
// verstuemmeln. Auch hier gilt: Flash-Schreiben nie unter der Sperre.
static void cfg_speichern(void) {
    fuehler_cfg_t kopie[RAUMTEMP_KORREKTUR_MAX];
    portENTER_CRITICAL(&s_mux);
    memcpy(kopie, s_cfg, sizeof(kopie));
    portEXIT_CRITICAL(&s_mux);

    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "fuehler_cfg", kopie, sizeof(kopie));
    nvs_commit(h);
    nvs_close(h);
}

// Schneidet eine am Ende abgeschnittene UTF-8-Folge ab. Der Name kommt aus
// einem Eingabefeld und wird beim Kuerzen stumpf nach Byte beschnitten — traefe
// das die Mitte eines Umlauts, stuende danach ein halbes Zeichen im JSON und
// auf dem Display ein Kaestchen. Lieber ein Buchstabe weniger.
static void utf8_stutzen(char *s) {
    size_t n = strlen(s);
    while (n && ((unsigned char)s[n - 1] & 0xC0) == 0x80) n--;   // Folgebytes
    if (!n) { s[0] = '\0'; return; }
    const unsigned char f = (unsigned char)s[n - 1];
    size_t soll = 1;
    if      ((f & 0xE0) == 0xC0) soll = 2;
    else if ((f & 0xF0) == 0xE0) soll = 3;
    else if ((f & 0xF8) == 0xF0) soll = 4;
    // Vollstaendig? Dann bleibt alles stehen, sonst faellt der Anfang mit weg.
    if (soll <= strlen(s) - n + 1) return;
    s[n - 1] = '\0';
}

// Sucht den Eintrag zu einer ID, -1 wenn keiner da ist. Mit gehaltener Sperre.
static int cfg_finden(const char *id) {
    if (!id || !*id) return -1;
    for (int i = 0; i < RAUMTEMP_KORREKTUR_MAX; i++)
        if (s_cfg[i].id[0] && strcmp(s_cfg[i].id, id) == 0)
            return i;
    return -1;
}

// Legt bei Bedarf einen Eintrag an. -1, wenn alle Plaetze belegt sind.
// Mit gehaltener Sperre.
static int cfg_platz(const char *id) {
    int i = cfg_finden(id);
    if (i >= 0) return i;
    for (i = 0; i < RAUMTEMP_KORREKTUR_MAX; i++)
        if (!s_cfg[i].id[0]) {
            strlcpy(s_cfg[i].id, id, sizeof(s_cfg[i].id));
            s_cfg[i].offset_dK = 0;
            s_cfg[i].name[0]   = '\0';
            return i;
        }
    return -1;
}

// Ein Eintrag ohne Korrektur UND ohne Namen belegt nur noch Platz. Sonst
// blockierten Fuehler, die man einmal angefasst und wieder zurueckgestellt
// hat, dauerhaft einen der wenigen Plaetze. Mit gehaltener Sperre.
static void cfg_aufraeumen(int i) {
    if (i >= 0 && !s_cfg[i].offset_dK && !s_cfg[i].name[0])
        s_cfg[i].id[0] = '\0';
}

// Korrektur zu einer ID. Mit gehaltener Sperre aufzurufen.
static int16_t korrektur_holen(const char *id) {
    const int i = cfg_finden(id);
    return (i >= 0) ? s_cfg[i].offset_dK : 0;
}

void raumtemp_init(void) {
    char regel[RAUMTEMP_ID_MAX] = {0};
    size_t len = sizeof(regel);
    nvs_handle_t rh;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &rh) == ESP_OK) {
        if (nvs_get_str(rh, "regelfuehler", regel, &len) != ESP_OK) regel[0] = '\0';
        nvs_close(rh);
    }

    portENTER_CRITICAL(&s_mux);
    s_extern = (quelle_t){0};
    s_lokal  = (quelle_t){0};
    memset(s_fuehler, 0, sizeof(s_fuehler));
    strlcpy(s_regelfuehler, regel, sizeof(s_regelfuehler));
    portEXIT_CRITICAL(&s_mux);

    if (regel[0]) ESP_LOGI(TAG, "Regelfuehler: %s", regel);
    else          ESP_LOGI(TAG, "Regelfuehler: noch keiner — der erste Melder gilt");

    nvs_handle_t h;
    int16_t offset = 0;
    fuehler_cfg_t cfg[RAUMTEMP_KORREKTUR_MAX] = {0};
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) == ESP_OK) {
        nvs_get_i16(h, "temp_offset", &offset);
        // Nur uebernehmen, wenn die abgelegte Groesse zur heutigen Tabelle
        // passt. Sonst stammt der Blob aus einer aelteren Fassung mit anderem
        // Aufbau und wuerde falsch ausgelesen — dann lieber ohne Einstellungen
        // starten als mit erfundenen.
        size_t blen = sizeof(cfg);
        if (nvs_get_blob(h, "fuehler_cfg", cfg, &blen) != ESP_OK ||
            blen != sizeof(cfg))
            memset(cfg, 0, sizeof(cfg));
        // Vorgaenger ohne Namensfeld, gab es nur einen Vormittag lang.
        nvs_erase_key(h, "fuehler_korr");
        nvs_commit(h);
        nvs_close(h);
    }
    portENTER_CRITICAL(&s_mux);
    s_offset_dK = offset;
    memcpy(s_cfg, cfg, sizeof(s_cfg));
    portEXIT_CRITICAL(&s_mux);

    ESP_LOGI(TAG, "bereit, Korrektur lokaler Sensor %d.%d K",
             offset / 10, (offset < 0 ? -offset : offset) % 10);
    for (int i = 0; i < RAUMTEMP_KORREKTUR_MAX; i++)
        if (cfg[i].id[0])
            ESP_LOGI(TAG, "Fuehler %s: %d.%d K%s%s", cfg[i].id,
                     cfg[i].offset_dK / 10,
                     (cfg[i].offset_dK < 0 ? -cfg[i].offset_dK
                                           : cfg[i].offset_dK) % 10,
                     cfg[i].name[0] ? ", benannt: " : "", cfg[i].name);
}

// Traegt den Melder in die Liste ein (oder frischt ihn auf). Gesucht wird nach
// ID — der Name kann sich aendern, ohne dass daraus ein neuer Fuehler wird.
// Der aelteste Eintrag weicht, wenn kein Platz mehr ist. Mit gehaltener Sperre.
static void fuehler_merken(const char *id, const char *name, int8_t grad,
                           int64_t jetzt) {
    int frei = -1, aeltester = 0;
    for (int i = 0; i < RAUMTEMP_FUEHLER_MAX; i++) {
        if (s_fuehler[i].gueltig && strcmp(s_fuehler[i].id, id) == 0) {
            s_fuehler[i].grad_c   = grad;
            s_fuehler[i].stand_us = jetzt;
            strlcpy(s_fuehler[i].name, name, sizeof(s_fuehler[i].name));
            return;
        }
        if (!s_fuehler[i].gueltig && frei < 0) frei = i;
        if (s_fuehler[i].stand_us < s_fuehler[aeltester].stand_us) aeltester = i;
    }
    const int platz = (frei >= 0) ? frei : aeltester;
    s_fuehler[platz].gueltig  = true;
    s_fuehler[platz].grad_c   = grad;
    s_fuehler[platz].stand_us = jetzt;
    strlcpy(s_fuehler[platz].id,   id,   sizeof(s_fuehler[platz].id));
    strlcpy(s_fuehler[platz].name, name, sizeof(s_fuehler[platz].name));
}

bool raumtemp_extern_melden(float grad_c, const char *name, const char *id) {
    // Zuerst der gemeldete Wert, ungerechnet: Ein Fuehler, der 200 Grad
    // meldet, ist defekt — daran aendert keine Korrektur etwas, und die
    // Warnung soll zeigen, was wirklich hereinkam.
    int8_t roh;
    if (!nach_grad(grad_c, &roh)) {
        ESP_LOGW(TAG, "externer Wert %.1f unplausibel — verworfen", (double)grad_c);
        return false;
    }
    const int64_t jetzt = esp_timer_get_time();
    const char *gemeldet = (name && *name) ? name : "Raumfühler";
    // Ohne mitgeschickte ID muss der Name herhalten — sonst koennte ein
    // Node-RED-Flow oder ein MQTT-Topic gar nicht mehr melden.
    const char *schluessel = (id && *id) ? id : gemeldet;
    char anzeige[RAUMTEMP_NAME_MAX];
    bool angelernt = false, regelt;
    int16_t korr;

    portENTER_CRITICAL(&s_mux);
    const int ci = cfg_finden(schluessel);
    korr = (ci >= 0) ? s_cfg[ci].offset_dK : 0;
    // Ein hier vergebener Name gewinnt gegen den gemeldeten. Sonst
    // ueberschriebe der Fuehler das "Wohnzimmer" seines Besitzers bei der
    // naechsten Meldung wieder mit seinem Werksnamen — ein Umbenennen haette
    // hoechstens eine Minute gehalten.
    if (ci >= 0 && s_cfg[ci].name[0])
        strlcpy(anzeige, s_cfg[ci].name, sizeof(anzeige));
    else
        strlcpy(anzeige, gemeldet, sizeof(anzeige));
    portEXIT_CRITICAL(&s_mux);

    // Ab hier gilt der korrigierte Wert — angezeigt, geregelt, an HA gemeldet
    // wird derselbe, sonst zeigte die Oberflaeche etwas anderes an, als die
    // Regelung benutzt. Schiebt die Korrektur den Wert aus dem plausiblen
    // Bereich, bleibt der gemeldete stehen: Sie soll einen Messwert
    // verschieben, nicht ihn verwerfen.
    int8_t g = roh;
    float genau = grad_c;
    if (korr) {
        int8_t korrigiert;
        if (nach_grad(grad_c - korr / 10.0f, &korrigiert)) { g = korrigiert; genau = grad_c - korr / 10.0f; }
    }

    const int16_t genau_dC = (int16_t)(genau * 10 + (genau >= 0 ? .5f : -.5f));
    portENTER_CRITICAL(&s_mux);
    // Noch kein Regelfuehler festgelegt? Dann gilt der erste, der sich meldet.
    // So laeuft der Normalfall — eine Heizung, ein Fuehler — ohne Einrichtung.
    if (!s_regelfuehler[0]) {
        strlcpy(s_regelfuehler, schluessel, sizeof(s_regelfuehler));
        angelernt = true;
    }
    regelt = strcmp(s_regelfuehler, schluessel) == 0;

    fuehler_merken(schluessel, anzeige, g, jetzt);
    if (regelt) {
        s_extern.gueltig  = true;
        s_extern.grad_c   = g;
        s_extern.grad_dC  = genau_dC;
        s_extern.stand_us = jetzt;
        strlcpy(s_extern.name, anzeige,    sizeof(s_extern.name));
        strlcpy(s_extern.id,   schluessel, sizeof(s_extern.id));
    }
    portEXIT_CRITICAL(&s_mux);

    if (angelernt) {
        ESP_LOGI(TAG, "Regelfuehler angelernt: \"%s\" (%s)", anzeige, schluessel);
        regelfuehler_speichern(schluessel);
    }
    // Nicht als Fehler melden: Der Melder hat alles richtig gemacht, sein Wert
    // wird nur nicht zum Regeln benutzt. Ein false hier liesse ihn glauben,
    // die Meldung sei unplausibel gewesen.
    return true;
}

void raumtemp_regelfuehler(char *id, size_t len) {
    if (!id || !len) return;
    portENTER_CRITICAL(&s_mux);
    strlcpy(id, s_regelfuehler, len);
    portEXIT_CRITICAL(&s_mux);
}

void raumtemp_regelfuehler_setzen(const char *id) {
    char neu[RAUMTEMP_ID_MAX] = {0};
    if (id) strlcpy(neu, id, sizeof(neu));

    portENTER_CRITICAL(&s_mux);
    strlcpy(s_regelfuehler, neu, sizeof(s_regelfuehler));
    // Der bisherige Wert stammt womoeglich vom alten Fuehler — er darf nicht
    // stehenbleiben und weiterregeln, bis der neue sich das erste Mal meldet.
    s_extern = (quelle_t){0};
    portEXIT_CRITICAL(&s_mux);

    ESP_LOGI(TAG, "Regelfuehler -> \"%s\"", neu[0] ? neu : "(der naechste Melder)");
    regelfuehler_speichern(neu);
}

size_t raumtemp_fuehler_liste(raumtemp_fuehler_t *liste, size_t max) {
    if (!liste || !max) return 0;
    const int64_t jetzt = esp_timer_get_time();
    size_t n = 0;

    portENTER_CRITICAL(&s_mux);
    for (int i = 0; i < RAUMTEMP_FUEHLER_MAX && n < max; i++) {
        if (!s_fuehler[i].gueltig) continue;
        strlcpy(liste[n].id,   s_fuehler[i].id,   sizeof(liste[n].id));
        strlcpy(liste[n].name, s_fuehler[i].name, sizeof(liste[n].name));
        liste[n].grad_c  = s_fuehler[i].grad_c;
        liste[n].alter_s = (uint32_t)((jetzt - s_fuehler[i].stand_us) / 1000000);
        liste[n].regelt  = strcmp(s_regelfuehler, s_fuehler[i].id) == 0;
        liste[n].korrektur_dK = korrektur_holen(s_fuehler[i].id);
        n++;
    }
    portEXIT_CRITICAL(&s_mux);
    return n;
}

void raumtemp_fuehler_vergessen(const char *id) {
    if (!id || !id[0]) return;
    portENTER_CRITICAL(&s_mux);
    for (int i = 0; i < RAUMTEMP_FUEHLER_MAX; i++)
        if (s_fuehler[i].gueltig && strcmp(s_fuehler[i].id, id) == 0) s_fuehler[i].gueltig = false;
    portEXIT_CRITICAL(&s_mux);
}

bool raumtemp_lokal_melden(float grad_c) {
    int16_t offset;
    portENTER_CRITICAL(&s_mux);
    offset = s_offset_dK;
    portEXIT_CRITICAL(&s_mux);

    int8_t g;
    if (!nach_grad(grad_c - offset / 10.0f, &g)) return false;
    const int64_t jetzt = esp_timer_get_time();

    const float genau = grad_c - offset / 10.0f;
    const int16_t genau_dC = (int16_t)(genau * 10 + (genau >= 0 ? .5f : -.5f));
    portENTER_CRITICAL(&s_mux);
    s_lokal.gueltig  = true;
    s_lokal.grad_c   = g;
    s_lokal.grad_dC  = genau_dC;
    s_lokal.stand_us = jetzt;
    strcpy(s_lokal.name, "Sensor im Gerät");
    portEXIT_CRITICAL(&s_mux);
    return true;
}

void raumtemp_offset_setzen(int16_t offset_dK) {
    if (offset_dK < -100) offset_dK = -100;      // +/- 10 K reicht reichlich
    if (offset_dK >  100) offset_dK =  100;

    portENTER_CRITICAL(&s_mux);
    s_offset_dK = offset_dK;
    portEXIT_CRITICAL(&s_mux);

    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_i16(h, "temp_offset", offset_dK);
        nvs_commit(h);
        nvs_close(h);
    }
    ESP_LOGI(TAG, "Korrektur lokaler Sensor -> %d.%d K",
             offset_dK / 10, (offset_dK < 0 ? -offset_dK : offset_dK) % 10);
}

int16_t raumtemp_offset(void) {
    portENTER_CRITICAL(&s_mux);
    int16_t o = s_offset_dK;
    portEXIT_CRITICAL(&s_mux);
    return o;
}

bool raumtemp_lokal_vorhanden(void) {
    portENTER_CRITICAL(&s_mux);
    const bool da = s_lokal.gueltig;
    portEXIT_CRITICAL(&s_mux);
    return da;
}

bool raumtemp_korrektur_setzen(const char *id, int16_t offset_dK) {
    if (!id || !*id) return false;
    if (offset_dK < -RAUMTEMP_KORREKTUR_DK) offset_dK = -RAUMTEMP_KORREKTUR_DK;
    if (offset_dK >  RAUMTEMP_KORREKTUR_DK) offset_dK =  RAUMTEMP_KORREKTUR_DK;

    portENTER_CRITICAL(&s_mux);
    // Auf 0 zuruecksetzen darf nie scheitern: Wer aufraeumt, soll nicht an
    // einer vollen Tabelle scheitern — und aufzuraeumen gibt es nichts, wenn
    // der Fuehler ohnehin keinen Eintrag hat.
    int i = (offset_dK == 0) ? cfg_finden(id) : cfg_platz(id);
    const bool ok = (i >= 0) || (offset_dK == 0);
    if (i >= 0) {
        s_cfg[i].offset_dK = offset_dK;
        cfg_aufraeumen(i);
    }
    portEXIT_CRITICAL(&s_mux);

    if (!ok) {
        ESP_LOGW(TAG, "Korrektur fuer %s: kein Platz frei (%d belegt)",
                 id, RAUMTEMP_KORREKTUR_MAX);
        return false;
    }
    cfg_speichern();
    ESP_LOGI(TAG, "Korrektur %s -> %d.%d K", id, offset_dK / 10,
             (offset_dK < 0 ? -offset_dK : offset_dK) % 10);
    return true;
}

int16_t raumtemp_korrektur(const char *id) {
    portENTER_CRITICAL(&s_mux);
    const int16_t k = korrektur_holen(id);
    portEXIT_CRITICAL(&s_mux);
    return k;
}

bool raumtemp_name_setzen(const char *id, const char *name) {
    if (!id || !*id) return false;
    const bool loeschen = !name || !*name;

    portENTER_CRITICAL(&s_mux);
    int i = loeschen ? cfg_finden(id) : cfg_platz(id);
    const bool ok = (i >= 0) || loeschen;
    if (i >= 0) {
        if (loeschen) {
            s_cfg[i].name[0] = '\0';
        } else {
            strlcpy(s_cfg[i].name, name, sizeof(s_cfg[i].name));
            utf8_stutzen(s_cfg[i].name);
        }
        cfg_aufraeumen(i);
    }
    portEXIT_CRITICAL(&s_mux);

    if (!ok) {
        ESP_LOGW(TAG, "Name fuer %s: kein Platz frei (%d belegt)",
                 id, RAUMTEMP_KORREKTUR_MAX);
        return false;
    }
    cfg_speichern();
    // Der Name steckt in der HA-Entitaet — die Bruecke muss ihn neu ankuendigen,
    // sonst hiesse der Fuehler dort weiter wie vorher.
    mqtt_discovery_neu();
    ESP_LOGI(TAG, "Fuehler %s heisst jetzt \"%s\"", id,
             loeschen ? "(wie gemeldet)" : name);
    return true;
}

bool raumtemp_name(const char *id, char *out, size_t len) {
    if (!out || !len) return false;
    portENTER_CRITICAL(&s_mux);
    const int i = cfg_finden(id);
    const bool da = (i >= 0) && s_cfg[i].name[0];
    if (da) strlcpy(out, s_cfg[i].name, len);
    portEXIT_CRITICAL(&s_mux);
    if (!da) *out = '\0';
    return da;
}

raumtemp_stand_t raumtemp_stand(void) {
    const int64_t jetzt = esp_timer_get_time();
    quelle_t e, l;

    portENTER_CRITICAL(&s_mux);
    e = s_extern;
    l = s_lokal;
    portEXIT_CRITICAL(&s_mux);

    raumtemp_stand_t r = { .quelle = RAUMTEMP_QUELLE_KEINE };

    const uint32_t alter_e = e.gueltig ? (uint32_t)((jetzt - e.stand_us) / 1000000) : 0;
    const uint32_t alter_l = l.gueltig ? (uint32_t)((jetzt - l.stand_us) / 1000000) : 0;

    if (e.gueltig && alter_e <= RAUMTEMP_EXTERN_MAX_ALTER_S) {
        r.quelle  = RAUMTEMP_QUELLE_EXTERN;
        r.grad_c  = e.grad_c;
        r.grad_dC = e.grad_dC;
        r.alter_s = alter_e;
        strncpy(r.name, e.name, sizeof(r.name) - 1);
    } else if (l.gueltig && alter_l <= RAUMTEMP_LOKAL_MAX_ALTER_S) {
        r.quelle  = RAUMTEMP_QUELLE_LOKAL;
        r.grad_c  = l.grad_c;
        r.grad_dC = l.grad_dC;
        r.alter_s = alter_l;
        strncpy(r.name, l.name, sizeof(r.name) - 1);
    } else {
        strcpy(r.name, "keine");
    }
    r.name[sizeof(r.name) - 1] = '\0';
    return r;
}

// --- Luftfeuchte (nur Anzeige/HA, nicht Regelung) ----------------------------

static uint8_t s_feuchte;
static int64_t s_feuchte_us;
static bool    s_feuchte_da;

// Getrennt gefuehrt, sonst wuerde der eigene Fuehler den externen Wert
// ueberschreiben und die Rangfolge waere hinfaellig.
static uint8_t s_feuchte_lokal;
static int64_t s_feuchte_lokal_us;
static bool    s_feuchte_lokal_da;

bool raumtemp_feuchte_melden(float prozent) {
    if (!(prozent >= 0.0f && prozent <= 100.0f)) return false;   // faengt NaN ab

    portENTER_CRITICAL(&s_mux);
    s_feuchte    = (uint8_t)(prozent + 0.5f);
    s_feuchte_us = esp_timer_get_time();
    s_feuchte_da = true;
    portEXIT_CRITICAL(&s_mux);
    return true;
}

bool raumtemp_feuchte_lokal_melden(float prozent) {
    if (!(prozent >= 0.0f && prozent <= 100.0f)) return false;

    portENTER_CRITICAL(&s_mux);
    s_feuchte_lokal    = (uint8_t)(prozent + 0.5f);
    s_feuchte_lokal_us = esp_timer_get_time();
    s_feuchte_lokal_da = true;
    portEXIT_CRITICAL(&s_mux);
    return true;
}

bool raumtemp_feuchte(uint8_t *prozent) {
    bool da, da_l; uint8_t p, p_l; int64_t stand, stand_l;
    portENTER_CRITICAL(&s_mux);
    da   = s_feuchte_da;       p   = s_feuchte;       stand   = s_feuchte_us;
    da_l = s_feuchte_lokal_da; p_l = s_feuchte_lokal; stand_l = s_feuchte_lokal_us;
    portEXIT_CRITICAL(&s_mux);

    const int64_t jetzt = esp_timer_get_time();
    if (da && (jetzt - stand) / 1000000 <= RAUMTEMP_EXTERN_MAX_ALTER_S) {
        if (prozent) *prozent = p;
        return true;
    }
    if (da_l && (jetzt - stand_l) / 1000000 <= RAUMTEMP_LOKAL_MAX_ALTER_S) {
        if (prozent) *prozent = p_l;
        return true;
    }
    return false;
}

raumtemp_lokalwerte_t raumtemp_lokalwerte(void) {
    portENTER_CRITICAL(&s_mux);
    const quelle_t lokal = s_lokal;
    const bool feuchte_da = s_feuchte_lokal_da;
    const int64_t feuchte_us = s_feuchte_lokal_us;
    const uint8_t feuchte = s_feuchte_lokal;
    portEXIT_CRITICAL(&s_mux);
    const int64_t now = esp_timer_get_time(); // nach Snapshot: kein scheinbar zukuenftiger Messwert
    const int64_t alter = now - lokal.stand_us;
    return (raumtemp_lokalwerte_t){
        .temperatur_ok = lokal.gueltig && alter >= 0 && alter <= RAUMTEMP_LOKAL_MAX_ALTER_S * 1000000LL,
        .temperatur_dC = lokal.grad_dC,
        .feuchte_ok = feuchte_da && now >= feuchte_us && now - feuchte_us <= RAUMTEMP_LOKAL_MAX_ALTER_S * 1000000LL,
        .feuchte = feuchte,
        .alter_s = lokal.gueltig && alter > 0 ? (uint32_t)(alter / 1000000) : 0,
    };
}

// --- Fuehler im Geraet -------------------------------------------------------
// Rueckfallebene: ohne Netz und ohne externen Fuehler haette der
// Thermostatbetrieb sonst gar keine Regelgroesse. Der Sensor sitzt neben
// Rechner und Display, seine Abwaerme gleicht der Korrekturwert aus.

#define LOKAL_TAKT_MS         10000     // deutlich unter RAUMTEMP_LOKAL_MAX_ALTER_S
#define LOKAL_SUCHE_TAKT_MS   30000
#define LOKAL_FEHLER_BIS_NEU      3     // danach gilt der Fuehler als abgezogen

static void lokal_task(void *arg) {
    (void)arg;
    int fehler = 0;
    bool feuchte_angekuendigt = false;

    while (true) {
        if (sht_sensor_typ() == SHT_TYP_KEINER) {
            // Nichts gefunden — vielleicht wird ja noch einer gesteckt.
            sht_sensor_vergessen();
            sht_sensor_init(board_i2c_bus());
            vTaskDelay(pdMS_TO_TICKS(sht_sensor_typ() == SHT_TYP_KEINER
                                       ? LOKAL_SUCHE_TAKT_MS : LOKAL_TAKT_MS));
            continue;
        }

        float grad, feuchte;
        if (sht_sensor_messen(&grad, &feuchte) == ESP_OK) {
            fehler = 0;
            if (!raumtemp_lokal_melden(grad))
                ESP_LOGW(TAG, "Fuehler meldet %.1f °C — unplausibel, verworfen",
                         (double)grad);
            if (raumtemp_feuchte_lokal_melden(feuchte) && !feuchte_angekuendigt) {
                mqtt_raumsensor_gesehen();   // Feuchte-Entitaet in HA anlegen
                feuchte_angekuendigt = true;
            }
        } else if (++fehler >= LOKAL_FEHLER_BIS_NEU) {
            ESP_LOGW(TAG, "Fuehler antwortet nicht mehr — wird neu gesucht");
            sht_sensor_vergessen();
            fehler = 0;
        }
        vTaskDelay(pdMS_TO_TICKS(LOKAL_TAKT_MS));
    }
}

void raumtemp_lokal_start(void) {
    i2c_master_bus_handle_t bus = board_i2c_bus();
    if (!bus) {
        ESP_LOGE(TAG, "I2C-Bus nicht verfuegbar — kein Fuehler im Geraet");
        return;
    }
    sht_sensor_init(bus);       // ESP_ERR_NOT_FOUND ist in Ordnung
    xTaskCreate(lokal_task, "raumtemp_lokal", 3072, NULL, 3, NULL);
}
