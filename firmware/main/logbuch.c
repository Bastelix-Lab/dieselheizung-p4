#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <stdatomic.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "logbuch.h"

#define TEXT_ZEILEN     LOGBUCH_TEXT_ZEILEN
#define TEXT_LAENGE     LOGBUCH_ZEILE_MAX
#define FRAME_ANZAHL    LOGBUCH_FRAME_ANZAHL
#define FRAME_MAX       LOGBUCH_FRAME_MAX

typedef struct {
    uint32_t zeit_ms;
    uint8_t  len;
    bool     tx;
    uint8_t  daten[FRAME_MAX];
} frame_eintrag_t;

static char            *s_text;         // TEXT_ZEILEN * TEXT_LAENGE
static frame_eintrag_t *s_frames;
static uint32_t         s_text_nr;      // Anzahl je gesehener Eintraege
static uint32_t         s_frame_nr;
static SemaphoreHandle_t s_lock;
static vprintf_like_t    s_orig_vprintf;

// Ring im RTC-Speicher. Jeder Eintrag traegt Nummer und Pruefsumme selbst: Es
// gibt keinen gemeinsamen Zaehler, den ein Absturz mitten im Schreiben
// verderben koennte, und nach dem Einschalten (Inhalt zufaellig) passt nichts.
typedef struct {
    uint32_t nr;
    uint32_t pruefsumme;
    char     text[LOGBUCH_VORHER_LAENGE];
} rtc_zeile_t;

static RTC_NOINIT_ATTR rtc_zeile_t s_rtc[LOGBUCH_VORHER_ZEILEN];
static char       *s_vorher;            // Kopie des vorigen Laufs (PSRAM)
static size_t      s_vorher_anzahl;
static uint32_t    s_rtc_nr;            // unter s_lock
static atomic_bool s_rtc_eingefroren;

static uint32_t rtc_pruefsumme(const rtc_zeile_t *z) {
    uint32_t h = 2166136261u ^ z->nr;                   // FNV-1a
    for (size_t i = 0; i < sizeof(z->text); i++) {
        h = (h ^ (uint8_t)z->text[i]) * 16777619u;
        if (!z->text[i]) return h;
    }
    return ~h;                                          // ohne Ende: nie gueltig
}

// Kuerzt auf die RTC-Laenge, ohne ein UTF-8-Zeichen zu zerschneiden — sonst
// waere die JSON-Antwort ungueltig.
static void rtc_ablegen(const char *zeile) {
    rtc_zeile_t *z = &s_rtc[s_rtc_nr % LOGBUCH_VORHER_ZEILEN];
    size_t n = strnlen(zeile, sizeof(z->text));
    if (n == sizeof(z->text)) {
        n--;
        while (n && ((uint8_t)zeile[n] & 0xC0) == 0x80) n--;
    }
    z->nr = s_rtc_nr++;
    memcpy(z->text, zeile, n);
    z->text[n] = '\0';
    z->pruefsumme = rtc_pruefsumme(z);
}

static bool rtc_gueltig(const rtc_zeile_t *z, size_t platz) {
    return z->nr % LOGBUCH_VORHER_ZEILEN == platz && z->text[0] &&
           z->pruefsumme == rtc_pruefsumme(z);
}

// Vorigen Lauf ins PSRAM holen und den Ring fuer diesen Lauf leeren.
static void rtc_uebernehmen(void) {
    s_vorher = heap_caps_calloc(LOGBUCH_VORHER_ZEILEN, LOGBUCH_VORHER_LAENGE, MALLOC_CAP_SPIRAM);
    uint32_t letzte = 0;
    bool da = false;
    for (size_t i = 0; i < LOGBUCH_VORHER_ZEILEN; i++) {
        if (!rtc_gueltig(&s_rtc[i], i)) continue;
        if (!da || s_rtc[i].nr > letzte) letzte = s_rtc[i].nr;
        da = true;
    }
    s_vorher_anzahl = 0;
    for (uint32_t k = LOGBUCH_VORHER_ZEILEN; da && s_vorher && k-- > 0;) {
        if (letzte < k) continue;
        const uint32_t nr = letzte - k;
        const rtc_zeile_t *z = &s_rtc[nr % LOGBUCH_VORHER_ZEILEN];
        if (z->nr != nr || !rtc_gueltig(z, nr % LOGBUCH_VORHER_ZEILEN)) continue;
        strlcpy(s_vorher + s_vorher_anzahl++ * LOGBUCH_VORHER_LAENGE, z->text, LOGBUCH_VORHER_LAENGE);
    }
    memset(s_rtc, 0, sizeof(s_rtc));
    s_rtc_nr = 0;
}

// Fasst die Zeile fuer den Ring: ANSI-Farbcodes raus (die Konsole faerbt
// damit, im Browser waere es Muell), Zeilenende weg, nicht druckbares
// ersetzen — sonst zerlegt ein einzelnes Steuerzeichen das spaetere JSON.
//
// Arbeitet an Ort und Stelle: es fallen nur Zeichen weg, das Ziel laeuft dem
// Quellindex also nie voraus. Spart einen zweiten Puffer auf dem Stack des
// Aufrufers — und der kann jeder Task sein, auch einer mit knappem Stack.
static void zeile_saeubern(char *s) {
    size_t j = 0;
    for (size_t i = 0; s[i]; i++) {
        if (s[i] == '\033') {                   // ESC [ ... m
            while (s[i] && s[i] != 'm') i++;
            if (!s[i]) break;
            continue;
        }
        if (s[i] == '\r' || s[i] == '\n') continue;
        s[j++] = (s[i] >= 0x20) ? s[i] : ' ';
    }
    s[j] = '\0';
}

// Haengt im Log-Pfad JEDES Tasks — deshalb zwei Regeln: niemals warten
// (sonst haelt ein Logaufruf den Aufrufer auf) und niemals selbst loggen
// (das waere eine Endlosschleife).
// Wiederkehrendes Rauschen, das nur auf die Konsole gehoert: Der Raumfuehler
// meldet sich alle paar Minuten am AP an und ab. Im 400-Zeilen-Ring
// verdraengte das binnen Stunden genau die Zeilen, die man nach einem
// WLAN-Ausfall braucht (Befund 21.11.2026: 90 % des Rings).
static bool nur_konsole(const char *fmt) {
    return strstr(fmt, "SoftAP mode: station connected") ||
           strstr(fmt, "SoftAP mode: disconnected station") ||
           strstr(fmt, "DHCP server assigned IP to a client");
}

static int log_hook(const char *fmt, va_list ap) {
    va_list kopie;
    va_copy(kopie, ap);
    int n = s_orig_vprintf ? s_orig_vprintf(fmt, ap) : 0;

    if (s_text && s_lock && !nur_konsole(fmt) && xSemaphoreTake(s_lock, 0) == pdTRUE) {
        // Direkt in den Ring formatieren und dort saeubern: auf dem Stack des
        // Aufrufers landet nichts: der httpd-Task hat nur 4 kB.
        char *ziel = s_text + (size_t)(s_text_nr % TEXT_ZEILEN) * TEXT_LAENGE;
        vsnprintf(ziel, TEXT_LAENGE, fmt, kopie);
        zeile_saeubern(ziel);
        if (ziel[0]) {                          // leere Zeilen nicht zaehlen
            s_text_nr++;
            if (!atomic_load(&s_rtc_eingefroren)) rtc_ablegen(ziel);
        }
        xSemaphoreGive(s_lock);
    }
    va_end(kopie);
    return n;
}

void logbuch_init(void) {
    if (s_text) return;

    s_lock = xSemaphoreCreateMutex();
    s_text = heap_caps_calloc(TEXT_ZEILEN, TEXT_LAENGE, MALLOC_CAP_SPIRAM);
    s_frames = heap_caps_calloc(FRAME_ANZAHL, sizeof(frame_eintrag_t), MALLOC_CAP_SPIRAM);
    if (!s_lock || !s_text || !s_frames) {
        // Ohne Mitschnitt laeuft alles weiter — nur eben ohne Fernblick.
        ESP_LOGE("logbuch", "Ringe nicht anlegbar, Mitschnitt bleibt aus");
        s_text = NULL;
        return;
    }
    rtc_uebernehmen();
    s_orig_vprintf = esp_log_set_vprintf(log_hook);
    ESP_LOGI("logbuch", "Mitschnitt laeuft: %d Zeilen, %d Frames (PSRAM)",
             TEXT_ZEILEN, FRAME_ANZAHL);
}

// s_vorher aendert sich nach logbuch_init() nicht mehr, keine Sperre noetig.
size_t logbuch_vorher_anzahl(void) { return s_vorher_anzahl; }

bool logbuch_vorher_holen(size_t i, char *puf, size_t len) {
    if (!puf || i >= s_vorher_anzahl) return false;
    strlcpy(puf, s_vorher + i * LOGBUCH_VORHER_LAENGE, len);
    return true;
}

void logbuch_vorher_einfrieren(bool einfrieren) {
    atomic_store(&s_rtc_eingefroren, einfrieren);
}

void logbuch_frame(bool tx, const uint8_t *daten, size_t len) {
    if (!s_frames || !daten || !len) return;
    if (len > FRAME_MAX) len = FRAME_MAX;
    if (xSemaphoreTake(s_lock, 0) != pdTRUE) return;

    frame_eintrag_t *e = &s_frames[s_frame_nr % FRAME_ANZAHL];
    e->zeit_ms = (uint32_t)(esp_timer_get_time() / 1000);
    e->tx      = tx;
    e->len     = (uint8_t)len;
    memcpy(e->daten, daten, len);
    s_frame_nr++;
    xSemaphoreGive(s_lock);
}

uint32_t logbuch_text_stand(void)  { return s_text_nr; }
uint32_t logbuch_frame_stand(void) { return s_frame_nr; }

bool logbuch_text_holen(uint32_t nr, char *puf, size_t len) {
    if (!s_text || !puf) return false;
    bool ok = false;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) != pdTRUE) return false;
    // Schon ueberschrieben oder noch nicht geschrieben?
    if (nr < s_text_nr && (s_text_nr - nr) <= TEXT_ZEILEN) {
        strlcpy(puf, s_text + (size_t)(nr % TEXT_ZEILEN) * TEXT_LAENGE, len);
        ok = true;
    }
    xSemaphoreGive(s_lock);
    return ok;
}

bool logbuch_frame_holen(uint32_t nr, uint32_t *zeit_ms, bool *tx,
                         uint8_t *daten, size_t *len) {
    if (!s_frames) return false;
    bool ok = false;
    if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) != pdTRUE) return false;
    if (nr < s_frame_nr && (s_frame_nr - nr) <= FRAME_ANZAHL) {
        const frame_eintrag_t *e = &s_frames[nr % FRAME_ANZAHL];
        if (zeit_ms) *zeit_ms = e->zeit_ms;
        if (tx)      *tx      = e->tx;
        if (daten && len) {
            size_t n = (*len < e->len) ? *len : e->len;
            memcpy(daten, e->daten, n);
            *len = n;
        }
        ok = true;
    }
    xSemaphoreGive(s_lock);
    return ok;
}
