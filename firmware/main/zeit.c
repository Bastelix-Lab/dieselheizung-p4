#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_netif_sntp.h"
#include "board_i2c.h"
#include "ds3231.h"
#include "zeit.h"

static const char *TAG = "zeit";

// Europe/Berlin: MEZ = UTC+1, MESZ ab letztem Sonntag im Maerz 02:00 bis
// letztem Sonntag im Oktober 03:00.
#define TZ_DEUTSCHLAND      "CET-1CEST,M3.5.0,M10.5.0/3"

#define NTP_SERVER          "pool.ntp.org"

// Alles vor 2025 kann nur der Zaehlerstand seit dem Einschalten sein.
#define PLAUSIBEL_AB        1735689600L     // 2025-01-01 00:00 UTC
// Obergrenze gegen Datenmuell aus der RTC und gegen Unsinn ueber /api/zeit.
#define PLAUSIBEL_BIS       4102444800L     // 2100-01-01 00:00 UTC

// Ab dieser Abweichung wird nachgestellt. Kleiner waere Unsinn: Lesen und
// Schreiben der Uhr dauert selbst schon Millisekunden.
#define TOLERANZ_S          2

#define ABGLEICH_MS         30000

// Nach so vielen erfolglosen Zugriffen gilt das Modul als abgezogen.
#define RTC_FEHLER_GRENZE   3

static volatile zeit_quelle_t s_quelle = ZEIT_QUELLE_KEINE;
static volatile float s_temp = 0.0f;
static volatile bool  s_temp_ok = false;
static bool s_sntp_laeuft = false;
static TaskHandle_t s_task = NULL;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

static bool systemzeit_plausibel(time_t t) {
    return t > PLAUSIBEL_AB && t < PLAUSIBEL_BIS;
}

// Quelle nur "nach oben" (keine < RTC < NTP) und unteilbar: sie wird aus drei
// Tasks angefasst (Pflege-Task, NTP-Rueckruf im lwIP-Task, Webserver). Sonst
// faellt die Anzeige nach einem NTP-Sync wieder auf "Uhrenmodul" zurueck,
// wenn der Pflege-Task ungluecklich dazwischenfunkt.
static void quelle_setzen(zeit_quelle_t q) {
    portENTER_CRITICAL(&s_mux);
    if (q > s_quelle) s_quelle = q;
    portEXIT_CRITICAL(&s_mux);
}

// struct tm (UTC) -> Unix-Zeit. Newlib kennt kein timegm(), und mktime()
// waere falsch: das rechnet die Ortszeit-Regeln ein, die Uhr laeuft aber
// in UTC. Tagesberechnung nach dem ueblichen Zivilkalender-Verfahren
// (Howard Hinnant, "chrono-Compatible Low-Level Date Algorithms").
static time_t utc_aus_tm(const struct tm *t) {
    int y = t->tm_year + 1900;
    unsigned m = (unsigned)t->tm_mon + 1;
    unsigned d = (unsigned)t->tm_mday;

    y -= (m <= 2);
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);                  // 0..399
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;      // 0..146096
    const long long tage = (long long)era * 146097 + (long long)doe - 719468;

    return (time_t)(tage * 86400LL + t->tm_hour * 3600 + t->tm_min * 60 + t->tm_sec);
}

// Systemzeit und RTC gegeneinander abgleichen. Wer wen stellt, haengt an
// der Quelle: NTP ist genauer als der DS3231, der DS3231 genauer als der
// freilaufende Zaehler des ESP32.
static void abgleich(void) {
    // Zaehlt aufeinanderfolgende Fehlversuche. Das Modul haengt an
    // Steckkabeln — wird es im Betrieb abgezogen, soll die Firmware das
    // einmal melden und dann Ruhe geben, statt alle 30 s dieselbe Warnung
    // zu loggen und eine eingefrorene Temperatur weiterzuzeigen.
    static int fehler = 0;

    if (!ds3231_present()) return;

    struct tm rtc_tm;
    bool rtc_ok = ds3231_get_time(&rtc_tm) == ESP_OK;
    time_t rtc_t = rtc_ok ? utc_aus_tm(&rtc_tm) : 0;
    time_t sys_t = time(NULL);
    bool sys_ok  = systemzeit_plausibel(sys_t);
    bool gestellt_ok = true;

    if (s_quelle == ZEIT_QUELLE_NTP && sys_ok) {
        if (!rtc_ok || llabs((long long)(rtc_t - sys_t)) > TOLERANZ_S) {
            struct tm utc;
            gmtime_r(&sys_t, &utc);
            gestellt_ok = ds3231_set_time(&utc) == ESP_OK;
            if (gestellt_ok && fehler == 0) ESP_LOGI(TAG, "RTC nach NTP gestellt");
        }
    } else if (rtc_ok) {
        if (!sys_ok || llabs((long long)(sys_t - rtc_t)) > TOLERANZ_S) {
            struct timeval tv = { .tv_sec = rtc_t, .tv_usec = 0 };
            settimeofday(&tv, NULL);
            ESP_LOGI(TAG, "Systemzeit aus der RTC gestellt");
        }
        quelle_setzen(ZEIT_QUELLE_RTC);
    }

    float t;
    bool temp_ok = ds3231_read_temperature(&t) == ESP_OK;
    if (temp_ok) {
        s_temp = t;
        s_temp_ok = true;
    }

    // Bilanz dieses Durchgangs: Hat ueberhaupt noch etwas geantwortet?
    if (temp_ok && (rtc_ok || gestellt_ok)) {
        if (fehler >= RTC_FEHLER_GRENZE)
            ESP_LOGI(TAG, "Uhrenmodul antwortet wieder");
        fehler = 0;
    } else if (++fehler == RTC_FEHLER_GRENZE) {
        ESP_LOGW(TAG, "Uhrenmodul antwortet nicht mehr — abgezogen? "
                      "Zeit laeuft ohne Puffer weiter");
        s_temp_ok = false;      // keine eingefrorene Temperatur anzeigen
    }
}

static void pflege_task(void *arg) {
    (void)arg;
    for (;;) {
        // Erst arbeiten, dann warten: sonst steht die Modultemperatur die
        // ersten 30 s nach dem Start auf "unbekannt".
        abgleich();
        // Wecken durch den NTP-Rueckruf, sonst alle 30 s von selbst.
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(ABGLEICH_MS));
    }
}

static void sntp_sync_cb(struct timeval *tv) {
    (void)tv;
    quelle_setzen(ZEIT_QUELLE_NTP);
    ESP_LOGI(TAG, "Zeit per NTP synchronisiert");
    if (s_task) xTaskNotifyGive(s_task);     // RTC sofort nachziehen
}

void zeit_init(void) {
    setenv("TZ", TZ_DEUTSCHLAND, 1);
    tzset();

    esp_err_t err = ds3231_init(board_i2c_bus());
    if (err == ESP_OK) {
        struct tm utc;
        if (ds3231_get_time(&utc) == ESP_OK) {
            time_t t = utc_aus_tm(&utc);
            if (systemzeit_plausibel(t)) {
                struct timeval tv = { .tv_sec = t, .tv_usec = 0 };
                settimeofday(&tv, NULL);
                quelle_setzen(ZEIT_QUELLE_RTC);
            } else {
                ESP_LOGW(TAG, "RTC laeuft, Datum aber unplausibel — ignoriert");
            }
        } else {
            ESP_LOGW(TAG, "RTC hat keine gueltige Zeit — warte auf NTP");
        }
    }

    char jetzt[32];
    if (zeit_text(jetzt, sizeof(jetzt), "%d.%m.%Y %H:%M:%S"))
        ESP_LOGI(TAG, "Ortszeit: %s (%s)", jetzt, zeit_quelle_name(s_quelle));
    else
        ESP_LOGW(TAG, "Uhrzeit unbekannt — Zeitschaltuhr bleibt aus");

    if (ds3231_present())
        xTaskCreate(pflege_task, "zeit", 3072, NULL, 3, &s_task);
}

void zeit_sntp_start(void) {
    if (s_sntp_laeuft) return;

    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG(NTP_SERVER);
    cfg.sync_cb = sntp_sync_cb;
    cfg.wait_for_sync = false;      // niemand wartet — spart das Semaphor
    esp_err_t err = esp_netif_sntp_init(&cfg);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "NTP-Start: %s", esp_err_to_name(err));
        return;
    }
    s_sntp_laeuft = true;
    ESP_LOGI(TAG, "NTP laeuft gegen %s", NTP_SERVER);
}

bool zeit_gueltig(void) {
    return systemzeit_plausibel(time(NULL));
}

zeit_quelle_t zeit_quelle(void) {
    return s_quelle;
}

const char *zeit_quelle_name(zeit_quelle_t q) {
    switch (q) {
        case ZEIT_QUELLE_RTC: return "Uhrenmodul";
        case ZEIT_QUELLE_NTP: return "Zeitserver";
        default:              return "unbekannt";
    }
}

bool zeit_jetzt(struct tm *lokal) {
    time_t t = time(NULL);
    if (!systemzeit_plausibel(t)) return false;
    localtime_r(&t, lokal);
    return true;
}

bool zeit_text(char *buf, size_t n, const char *format) {
    struct tm lokal;
    // Auch wenn strftime scheitert (zu kleiner Puffer) muss etwas Gueltiges
    // im Puffer stehen — Aufrufer geben ihn sonst uninitialisiert aus.
    if (!zeit_jetzt(&lokal) || strftime(buf, n, format, &lokal) == 0) {
        strlcpy(buf, "--:--", n);
        return false;
    }
    return true;
}

const char *zeit_wochentag_kurz(int tm_wday) {
    static const char *tage[] = { "So", "Mo", "Di", "Mi", "Do", "Fr", "Sa" };
    return (tm_wday >= 0 && tm_wday <= 6) ? tage[tm_wday] : "--";
}

esp_err_t zeit_setzen(time_t utc) {
    if (!systemzeit_plausibel(utc)) return ESP_ERR_INVALID_ARG;

    struct timeval tv = { .tv_sec = utc, .tv_usec = 0 };
    settimeofday(&tv, NULL);

    if (ds3231_present()) {
        struct tm g;
        gmtime_r(&utc, &g);
        if (ds3231_set_time(&g) != ESP_OK)
            ESP_LOGW(TAG, "RTC liess sich nicht stellen");
    }
    quelle_setzen(ZEIT_QUELLE_RTC);

    char jetzt[32];
    zeit_text(jetzt, sizeof(jetzt), "%d.%m.%Y %H:%M:%S");
    ESP_LOGI(TAG, "Uhr von Hand gestellt: %s", jetzt);
    return ESP_OK;
}

bool zeit_rtc_vorhanden(void) {
    return ds3231_present();
}

bool zeit_rtc_temperatur(float *grad_c) {
    if (!grad_c || !s_temp_ok) return false;
    *grad_c = s_temp;
    return true;
}
