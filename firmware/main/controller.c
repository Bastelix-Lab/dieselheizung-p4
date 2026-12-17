#include <string.h>
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "driver/gpio.h"
#include "betriebslogik.h"
#include "sanftregelung.h"
#include "zeitplan.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_task_wdt.h"
#include "esp_system.h"
#include "esp_attr.h"
#include "bluewire.h"
#include "heater_state.h"
#include "controller.h"
#include "logbuch.h"
#include "app_config.h"
#include "raumtemp.h"
#include "settings.h"
#include "tankstand.h"

static const char *TAG = "ctrl";

// --- Blue-Wire-UART (Guition JC4880P443: GPIO32/33 an JP1, dort frei) ---
#define BW_UART        UART_NUM_1
#define BW_RX_PIN      33
#define BW_TX_PIN      32
#define BW_RX_BUFSIZE  1024

// --- Timing ---
#define TX_PERIOD_MS       300     // wie Drehknopf- und LED-Bedienteil; das LCD sendet etwa alle 800 ms
#define SOLL_MIN            CTRL_SOLL_MIN
#define SOLL_MAX            CTRL_SOLL_MAX

// Ein Kommando mit optionalem Wert (nur CTRL_CMD_SOLL_SET nutzt ihn).
typedef struct {
    controller_cmd_t cmd;
    uint8_t          wert;
} ctrl_msg_t;

static QueueHandle_t s_cmd_q;
static SemaphoreHandle_t s_betrieb_lock;
static betriebslogik_t s_betrieb;
static volatile uint32_t s_tx_zaehler;
static bool s_stop_angefordert;
static automatik_t s_automatik;
static bool s_auto_start_befehl;
// Stopp wirkt sofort, auch wenn das dauerhafte Abschalten im NVS fehlschlaegt.
// Dann bleibt lokal gesperrt und der Fehler wird gemeldet; nicht blind neu starten.
static bool s_automatik_stop_sperre;
static int64_t s_auto_sichern_us;
static uint32_t s_auto_stop_generation;


// Sperre umfasst Pruefung, Queue und Frame-Ausgabe: Ein Update kann sich
// nicht zwischen Startfreigabe und gesendetem Start einschieben.
static bool betrieb_sperren(void) {
    return s_betrieb_lock && xSemaphoreTake(s_betrieb_lock, pdMS_TO_TICKS(100)) == pdTRUE;
}
static void betrieb_freigeben(void) { xSemaphoreGive(s_betrieb_lock); }
static betriebsstand_t betriebsstand(void) {
    const heater_state_t s = heater_state_snapshot();
    return (betriebsstand_t){ .jetzt_us = esp_timer_get_time(),
        .bus_ok = controller_bus_state() == CTRL_BUS_OK,
        .run_state = s.run_state, .an = s.on,
        .tank_gesperrt = !tankstand_get().start_ok };
}


static void automatik_manuell_stoppen(void) {
    // Kein Flash im STOP-Pfad: zuerst STOP auf den Bus, Persistenz danach.
    s_automatik_stop_sperre = true;
    s_auto_stop_generation = settings_get().automatik_generation;
    s_auto_sichern_us = 0;
}

automatik_status_t controller_automatik_status(void) {
    automatik_status_t lage = { AUTOMATIK_WARTE_DATEN, 0 };
    if (betrieb_sperren()) {
        lage = s_automatik.status;
        betrieb_freigeben();
    }
    return lage;
}

// Kanonischer Controller-Zustand (nur im Task benutzt)
static uint8_t  s_soll = APP_SOLL_DEFAULT;
static int8_t   s_ist  = APP_IST_DEFAULT;
// Sollwert des Fest-Hz-Betriebs in 0,1 Hz. Startet auf der unteren
// Pumpengrenze — die kennt erst settings_init(), deshalb 0 als Merker.
static uint8_t  s_soll_dHz = 0;
static sanftregler_t s_sanft;
static char s_regler_quelle[24];


// Bus-Watchdog: Zeitpunkt der letzten Runde des Bus-Masters, in Millisekunden
// seit dem Start. Bewusst 32 Bit: Der Bus-Watchdog liest aus einem anderen Task,
// und ein 64-Bit-Wert wird auf diesem Kern in zwei Haelften geschrieben —
// ein Riss genau beim Ueberlauf der unteren Haelfte haette einen grundlos
// neu startenden Bus-Watchdog bedeutet. 32 Bit passen in einen Zugriff; der
// Ueberlauf nach 49 Tagen ist harmlos, weil nur die Differenz zaehlt.
static volatile uint32_t s_runde_ms = 0;
static volatile bool     s_watchdog_pause = false;
static esp_timer_handle_t s_watchdog;

static inline uint32_t jetzt_ms(void) {
    return (uint32_t)(esp_timer_get_time() / 1000);
}

// Merker ueber den Neustart hinweg. Bewusst NICHT im NVS: Der Bus-Watchdog
// schlaegt gerade dann zu, wenn der Bus-Master haengt — und der schreibt
// selbst ins NVS. Haengt er ausgerechnet dort, bliebe der Bus-Watchdog beim
// Merken am selben Schloss stehen und wuerde nie neu starten. Der
// RTC-Speicher ueberlebt einen Software-Neustart ohne Treiber und ohne
// Sperren; nach einem Kaltstart steht Muell drin, deshalb die Kennung.
#define WATCHDOG_MAGIE   0x57414348u    // "WACH"
// Danach wird nicht mehr neu gestartet. Ein Fehler, der sich durch Neustarts
// nicht beheben laesst, wuerde das Geraet sonst alle 20 s zuruecksetzen und
// damit auch Anzeige, Webseite und Mitschnitt unbrauchbar machen — genau die
// drei Dinge, mit denen man die Ursache findet.
#define WATCHDOG_MAX_NEUSTARTS   3
// So lange muss der Bus-Master am Stueck gelaufen sein, damit die Zaehlung
// als ueberstanden gilt.
#define WATCHDOG_STABIL_MS   (10 * 60 * 1000)

static RTC_NOINIT_ATTR uint32_t s_wd_magie;
static RTC_NOINIT_ATTR uint32_t s_wd_flag;      // letzter Neustart kam vom Bus-Watchdog
static RTC_NOINIT_ATTR uint32_t s_wd_zaehler;   // wie viele in Folge

uint32_t controller_bus_watchdog_neustarts(void) {
    if (s_wd_magie != WATCHDOG_MAGIE) {         // Kaltstart: Speicher ist Muell
        s_wd_magie   = WATCHDOG_MAGIE;
        s_wd_flag    = 0;
        s_wd_zaehler = 0;
        return 0;
    }
    if (!s_wd_flag) return 0;
    s_wd_flag = 0;                              // quittiert, zaehlt aber weiter
    return s_wd_zaehler;
}

// Sollwert-Sicherung: was zuletzt im NVS steht und wann es sich zuletzt
// geaendert hat. Geschrieben wird erst, wenn eine Weile Ruhe ist — sonst
// kostet jeder Tastendruck einen Schreibzyklus.
#define SOLL_SICHERN_NACH_MS   10000
static uint8_t s_soll_gesichert = 0;
static uint8_t s_hz_gesichert   = 0;
static int64_t s_soll_dirty_us  = 0;

// Damit ein dauerhaft unplausibler Frame nicht 3x pro Sekunde ins Log schreibt.
static bool s_frame_gemeldet = false;
static bool s_notbetrieb_gemeldet = false;
static bool s_tx_gemeldet = false;

// --- Startbyte-Strategie ---------------------------------------------------
// Byte 0 entscheidet, ob die Heizung die mitgeschickten Betriebsparameter
// UEBERNIMMT und dauerhaft in ihr EEPROM schreibt:
//   0x76 (LCD-Bedienteil)  -> Bytes 5..11 werden angenommen und gespeichert
//   0x78 (Drehknopf)       -> sie werden ignoriert, die Heizung bleibt bei
//                             dem, was ihr Original-Bedienteil hinterlegt hat
// Das sind Pumpen- und Geblaesegrenzen und die Betriebsspannung. Fuer den
// Drehzahlsensor (Byte 12, SN) und die Gluehkerzenstufe (Byte 16, PF) nennt
// die Protokollbeschreibung keine solche Ausnahme: Sie koennen auch mit 0x78
// wirken und muessen deshalb immer zur Heizung passen.
// Deshalb laeuft der Normalbetrieb mit 0x78. Erst wenn jemand die Parameter
// bewusst aendert, gehen ein paar Frames mit 0x76 raus. Das hat zwei
// Vorteile: das EEPROM wird nicht bei jedem Frame beschrieben (begrenzte
// Schreibzyklen), und falsche Grenzen aus app_config.h verstellen die
// Heizung nicht — sie laeuft weiter mit ihren eigenen.
#define UEBERNAHME_FRAMES   10

static int        s_uebernahme_rest = 0;
static settings_t s_letzte_params;
static bool       s_params_bekannt = false;

// Nur die Felder, die tatsaechlich an die Heizung gehen.
static bool params_verschieden(const settings_t *a, const settings_t *b) {
    return a->pump_min_dHz != b->pump_min_dHz ||
           a->pump_max_dHz != b->pump_max_dHz ||
           a->fan_min_rpm  != b->fan_min_rpm  ||
           a->fan_max_rpm  != b->fan_max_rpm  ||
           a->voltage_dV   != b->voltage_dV   ||
           a->fan_sensor   != b->fan_sensor   ||
           a->glow_power   != b->glow_power;
}

bool controller_uebernahme_anstossen(void) {
    return controller_post_cmd(CTRL_CMD_UEBERNAHME);
}

bool controller_uebernahme_laeuft(void) {
    if (!betrieb_sperren()) return false;
    const bool aktiv = s_uebernahme_rest > 0;
    betrieb_freigeben();
    return aktiv;
}

static void uart_init(void) {
    uart_config_t cfg = {
        .baud_rate  = BLUEWIRE_BAUD,
        .data_bits  = UART_DATA_8_BITS,
        .parity     = UART_PARITY_DISABLE,
        .stop_bits  = UART_STOP_BITS_1,
        .flow_ctrl  = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(BW_UART, BW_RX_BUFSIZE, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(BW_UART, &cfg));
    // Zuerst High (= Bus freigeben) und Open-Drain, DANACH UART verbinden.
    // gpio_set_direction() setzt die GPIO-Matrix auf einen einfachen GPIO
    // zurueck. Hinter uart_set_pin() wuerde es deshalb UART-TX abtrennen.
    ESP_ERROR_CHECK(gpio_set_level(BW_TX_PIN, 1));
    ESP_ERROR_CHECK(gpio_set_direction(BW_TX_PIN, GPIO_MODE_OUTPUT_OD));
    ESP_ERROR_CHECK(uart_set_pin(BW_UART, BW_TX_PIN, BW_RX_PIN,
                                 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    // Einmaliger Registerdump auf USB: OpenDrain=1 und UART1 SigOut ID=13
    // muessen am GPIO32 gemeinsam aktiv sein (keine reale Busmessung).
    gpio_dump_io_configuration(stdout, (1ULL << BW_TX_PIN) | (1ULL << BW_RX_PIN));
    ESP_LOGI(TAG, "Bus-UART: %d Baud, RX=GPIO%d, TX=GPIO%d (Open-Drain, UART verbunden)",
             BLUEWIRE_BAUD, BW_RX_PIN, BW_TX_PIN);
}

// Begrenzt den Fest-Hz-Sollwert auf die eingestellten Pumpengrenzen.
static uint8_t hz_begrenzen(uint8_t dHz) {
    settings_t cfg = settings_get();
    if (dHz < cfg.pump_min_dHz) return cfg.pump_min_dHz;
    if (dHz > cfg.pump_max_dHz) return cfg.pump_max_dHz;
    return dHz;
}

// Eine Stufe hoch oder runter. Bewusst NICHT in 0,1-Hz-Schritten: das
// Protokoll traegt den Sollwert auf der Skala 8..35, also in 28 Stufen.
// Bei Grenzen von 1,1 bis 5,4 Hz entspricht eine Stufe rund 0,16 Hz —
// zaehlte man in Zehnteln, fiele jeder zweite Tastendruck auf dieselbe
// Stufe und schiene wirkungslos. So bewegt sich bei jedem Druck etwas.
static void hz_stufe(int richtung) {
    settings_t cfg = settings_get();
    int sb = bluewire_hz_zu_sollbyte(s_soll_dHz, cfg.pump_min_dHz, cfg.pump_max_dHz);
    sb += richtung;
    if (sb < BLUEWIRE_TEMP_MIN_C) sb = BLUEWIRE_TEMP_MIN_C;
    if (sb > BLUEWIRE_TEMP_MAX_C) sb = BLUEWIRE_TEMP_MAX_C;
    s_soll_dHz = hz_begrenzen(bluewire_sollbyte_zu_hz((uint8_t)sb,
                              cfg.pump_min_dHz, cfg.pump_max_dHz));
}

// Ersatzfrequenz getrennt vom manuellen Fest-Hz-Soll verstellen.
static void notbetrieb_stufe(int richtung) {
    const settings_t c = settings_get();
    int sb = bluewire_hz_zu_sollbyte(c.notbetrieb_dHz, c.pump_min_dHz, c.pump_max_dHz);
    sb += richtung;
    if (sb < BLUEWIRE_TEMP_MIN_C) sb = BLUEWIRE_TEMP_MIN_C;
    if (sb > BLUEWIRE_TEMP_MAX_C) sb = BLUEWIRE_TEMP_MAX_C;
    settings_set_notbetrieb(bluewire_sollbyte_zu_hz((uint8_t)sb, c.pump_min_dHz, c.pump_max_dHz));
}

// Alle Bedienwege werden hier im Bus-Task verarbeitet.
static void drain_cmd_queue(void) {
    ctrl_msg_t msg;
    while (xQueueReceive(s_cmd_q, &msg, 0) == pdTRUE) {
        // Im Fest-Hz-Betrieb verstellen die Pfeiltasten die Pumpenfrequenz,
        // nicht die Temperatur — genau wie am Original-Bedienteil.
        // Massgeblich ist die WIRKSAME Betriebsart (wie im Sendepfad), nicht
        // nur die gewaehlte: im Notbetrieb (Thermostat gewaehlt, aber keine
        // Raumtemperatur) zeigen Display, Web und App Hz an — dann muessen
        // die Tasten auch Hz verstellen. Vorher lief dabei unsichtbar die
        // Solltemperatur ans Maximum (auf der Hardware passiert, 27.07.).
        const bool fest_hz = settings_get().heiz_modus == HEIZ_MODUS_FEST_HZ;
        const bool ersatz = !fest_hz && raumtemp_stand().quelle == RAUMTEMP_QUELLE_KEINE;
        const bool lokal = settings_get().automatik_aktiv;
        // Auch bereits vor dem Moduswechsel eingereihte externe Befehle blockieren.
        if (lokal && msg.cmd != CTRL_CMD_STOP && msg.cmd != CTRL_CMD_PRIME_OFF &&
            msg.cmd != CTRL_CMD_UEBERNAHME) {
            ESP_LOGW(TAG, "Befehl %d ignoriert: lokale Automatik fuehrt", msg.cmd);
            if (msg.cmd == CTRL_CMD_STOP_PLAN) s_stop_angefordert = false;
            continue;
        }
        switch (msg.cmd) {
            case CTRL_CMD_SOLL_UP:
                if (ersatz) { notbetrieb_stufe(+1); break; }
                if (fest_hz) {
                    hz_stufe(+1);
                    ESP_LOGI(TAG, "Pumpe -> %u.%u Hz", s_soll_dHz / 10, s_soll_dHz % 10);
                } else {
                    if (s_soll < SOLL_MAX) s_soll++;
                    ESP_LOGI(TAG, "Soll -> %u", s_soll);
                }
                break;
            case CTRL_CMD_SOLL_DOWN:
                if (ersatz) { notbetrieb_stufe(-1); break; }
                if (fest_hz) {
                    hz_stufe(-1);
                    ESP_LOGI(TAG, "Pumpe -> %u.%u Hz", s_soll_dHz / 10, s_soll_dHz % 10);
                } else {
                    if (s_soll > SOLL_MIN) s_soll--;
                    ESP_LOGI(TAG, "Soll -> %u", s_soll);
                }
                break;
            case CTRL_CMD_SOLL_SET:
                if (msg.wert >= SOLL_MIN && msg.wert <= SOLL_MAX) s_soll = msg.wert;
                ESP_LOGI(TAG, "Soll -> %u", s_soll); break;
            case CTRL_CMD_HZ_SET:
                s_soll_dHz = hz_begrenzen(msg.wert);
                ESP_LOGI(TAG, "Pumpe -> %u.%u Hz", s_soll_dHz / 10, s_soll_dHz % 10);
                break;
            case CTRL_CMD_START:
                if (betrieb_starten(&s_betrieb, betriebsstand())) {
                    zeitplan_manuell_uebersteuern();
                    ESP_LOGI(TAG, "START angefordert (Soll bleibt %u)", s_soll);
                } else ESP_LOGW(TAG, "START abgelehnt: Zustand geaendert");
                break;
            case CTRL_CMD_START_PLAN: {
                const betriebsstand_t stand = betriebsstand();
                const bool laeuft = stand.bus_ok && stand.run_state >= BLUEWIRE_RS_START &&
                                    stand.run_state <= BLUEWIRE_RS_RUN;
                if (!s_betrieb.wartung && s_betrieb.befehl != BETRIEB_STOP &&
                    (laeuft || betrieb_starten(&s_betrieb, stand))) {
                    if (msg.wert >= SOLL_MIN && msg.wert <= SOLL_MAX) s_soll = msg.wert;
                    ESP_LOGI(TAG, "Zeitplan: Soll %u, Start/Weiterbetrieb", s_soll);
                } else ESP_LOGW(TAG, "Zeitplan-Start abgelehnt: Zustand geaendert");
                break;
            }
            case CTRL_CMD_STOP:
                automatik_manuell_stoppen();
                zeitplan_manuell_uebersteuern();
                // fall through
            case CTRL_CMD_STOP_PLAN:
                betrieb_stoppen(&s_betrieb);
                s_stop_angefordert = false;
                ESP_LOGI(TAG, "STOP angefordert, Priming beendet");
                break;
            case CTRL_CMD_PRIME_ON:
                if (!betrieb_priming(&s_betrieb, betriebsstand(), true))
                    ESP_LOGW(TAG, "Priming abgelehnt: Zustand geaendert");
                break;
            case CTRL_CMD_PRIME_OFF:
                betrieb_priming(&s_betrieb, betriebsstand(), false);
                break;
            case CTRL_CMD_UEBERNAHME:
                if (!s_betrieb.wartung) s_uebernahme_rest = UEBERNAHME_FRAMES;
                break;
        }
    }
}

// Verbindungszustand aus dem Zeitstempel der letzten Antwort. Bewusst ueber
// heater_state_snapshot(): dort liegt last_resp_us schon mutex-geschuetzt, und
// so rechnen Web, Display und MQTT nicht jeder fuer sich eine eigene Frist aus.
bool controller_pruefstand_ohne_bus(void) {
#ifdef PRUEFSTAND_OHNE_HEIZUNG
    return controller_bus_state() == CTRL_BUS_UNBEKANNT;
#else
    return false;
#endif
}

controller_bus_t controller_bus_state(void) {
    const heater_state_t s = heater_state_snapshot();
    if (s.last_resp_us <= 0) return CTRL_BUS_UNBEKANNT;
    return (esp_timer_get_time() - s.last_resp_us
                < (int64_t)CONTROLLER_BUS_TIMEOUT_MS * 1000)
           ? CTRL_BUS_OK : CTRL_BUS_STILL;
}

bool controller_start_moeglich(void) {
    if (!betrieb_sperren()) return false;
    const bool ok = !settings_get().automatik_aktiv && !s_stop_angefordert &&
                    betrieb_start_moeglich(&s_betrieb, betriebsstand());
    betrieb_freigeben();
    return ok;
}

// Kommando-Byte fuer den naechsten Frame bestimmen (mit Quittungs-/Timeout-Logik)
static uint8_t current_cmd_byte(void) {
    return betrieb_kommando(&s_betrieb, betriebsstand());
}

// Sammelt fuer die Dauer eines Zyklus Antwort-Frames ein (Echo verworfen).
// last_tx == NULL heisst: in diesem Zyklus wurde nichts gesendet, es kann
// also auch kein Echo zurueckkommen — dann zaehlt jeder gueltige Frame als
// Antwort der Heizung.
static void collect_responses(const uint8_t *last_tx, uint32_t window_ms) {
    static uint8_t buf[256];
    static size_t  len = 0;
    int64_t t_end = esp_timer_get_time() + (int64_t)window_ms * 1000;

    while (esp_timer_get_time() < t_end) {
        uint8_t chunk[64];
        int n = uart_read_bytes(BW_UART, chunk, sizeof(chunk), pdMS_TO_TICKS(10));
        if (n > 0) {
            if (len + n > sizeof(buf)) len = 0;         // Notbremse
            memcpy(&buf[len], chunk, n);
            len += n;
        }
        while (len >= BLUEWIRE_FRAME_LEN) {
            if (!bluewire_looks_like_frame(buf) || !bluewire_crc_ok(buf)) {
                memmove(buf, buf + 1, --len);
                continue;
            }
            if (!last_tx || memcmp(buf, last_tx, BLUEWIRE_FRAME_LEN) != 0) {
                // Fremdframe = Antwort der Heizung. Der P4 ist einziger
                // Controller am Bus und das eigene Echo ist oben bereits
                // verworfen. Byte 2 taugt NICHT zur Richtungsunterscheidung:
                // RS_RUN (5) kollidiert mit CMD_STOP (0x05).
                bluewire_resp_t r;
                bluewire_decode_resp(buf, &r);
                heater_state_set_resp(&r);
                logbuch_frame(false, buf, BLUEWIRE_FRAME_LEN);
            }
            memmove(buf, buf + BLUEWIRE_FRAME_LEN, len - BLUEWIRE_FRAME_LEN);
            len -= BLUEWIRE_FRAME_LEN;
        }
    }
}

// --- Priming und Wartung: dieselbe Sperre wie Befehle und Frame-Ausgabe ---
bool controller_set_priming(bool an) {
    return controller_post_cmd(an ? CTRL_CMD_PRIME_ON : CTRL_CMD_PRIME_OFF);
}

bool controller_priming_aktiv(void) {
    if (!betrieb_sperren()) return true;  // unbekannt ist keine Wartungsfreigabe
    const bool aktiv = s_betrieb.priming;
    betrieb_freigeben();
    return aktiv;
}

bool controller_wartung_beginnen(void) {
    if (!betrieb_sperren()) return false;
    betriebsstand_t stand = betriebsstand();
    if (controller_pruefstand_ohne_bus()) {     // nur Pruefstand-Build, nie ein Bus
        stand.bus_ok = true;
        stand.run_state = BLUEWIRE_RS_OFF;
        stand.an = false;
    }
    const bool ok = uxQueueMessagesWaiting(s_cmd_q) == 0 &&
                    !s_stop_angefordert &&
                    betrieb_wartung_beginnen(&s_betrieb, stand);
    betrieb_freigeben();
    return ok;
}

void controller_wartung_beenden(void) {
    if (!s_betrieb_lock) return;
    xSemaphoreTake(s_betrieb_lock, portMAX_DELAY);
    betrieb_wartung_beenden(&s_betrieb);
    betrieb_freigeben();
}

bool controller_wartung_aktiv(void) {
    if (!betrieb_sperren()) return true;
    const bool aktiv = s_betrieb.wartung;
    betrieb_freigeben();
    return aktiv;
}

bool controller_bereit(void) {
    return s_cmd_q && s_tx_zaehler >= 3 && jetzt_ms() - s_runde_ms < 2000;
}

// --- Bus-Watchdog ----------------------------------------------------------
// Prueft im Sekundentakt, ob der Bus-Master seine Runde noch dreht. Laeuft
// im Timer-Task, also unabhaengig davon, ob der Bus-Master ueberhaupt noch
// drankommt — genau darum geht es ja.
static void bus_watchdog_cb(void *arg) {
    (void)arg;
    if (s_watchdog_pause) return;
    const uint32_t still_ms = jetzt_ms() - s_runde_ms;

    if (still_ms < CONTROLLER_HANG_MS) {
        // Laeuft lange genug rund: die Neustarts von vorhin gelten als
        // ueberstanden, sonst zaehlte ein Vorfall von gestern noch mit.
        if (s_wd_zaehler && jetzt_ms() > WATCHDOG_STABIL_MS) {
            ESP_LOGI(TAG, "Bus-Master laeuft stabil — Watchdog-Zaehler zurueckgesetzt");
            s_wd_zaehler = 0;
        }
        return;
    }

    // Ab hier ist das Geraet nicht mehr in der Lage, eine laufende Heizung
    // zu stoppen. Ein Neustart kostet ein paar Sekunden Anzeige und stellt
    // genau das wieder her; die Heizung selbst laeuft derweil unbeirrt
    // weiter, sie braucht den Controller dafuer nicht.
    if (s_wd_zaehler >= WATCHDOG_MAX_NEUSTARTS) {
        static bool gemeldet = false;
        if (!gemeldet) {
            ESP_LOGE(TAG, "Bus-Master haengt (%lu ms) — nach %d Neustarts wird "
                          "nicht mehr neu gestartet, Geraet bleibt zur Diagnose stehen",
                     (unsigned long)still_ms, WATCHDOG_MAX_NEUSTARTS);
            gemeldet = true;
        }
        return;
    }

    ESP_LOGE(TAG, "Bus-Master meldet sich seit %lu ms nicht — Neustart",
             (unsigned long)still_ms);
    s_wd_zaehler++;
    s_wd_flag = 1;
    esp_restart();
}

void controller_bus_watchdog_pausieren(bool pause) {
    // Beim Fortsetzen die Frist neu anlaufen lassen: waehrend der Pause hat
    // der Bus-Master womoeglich lange nichts gemeldet, und das darf nicht
    // nachtraeglich als Stillstand gelten.
    if (!pause) s_runde_ms = jetzt_ms();
    s_watchdog_pause = pause;
    // Der Task-Watchdog der IDF laeuft weiter und meldet den Bus-Master
    // waehrend eines Updates alle paar Sekunden als saeumig. Das steht so im
    // Mitschnitt und sieht nach Defekt aus, ist aber richtig: Er kommt
    // waehrend des Schreibens tatsaechlich nicht dran.
    ESP_LOGI(TAG, "Bus-Watchdog %s", pause ? "pausiert" : "wieder scharf");
}

// --- Sollwert ueber den Neustart retten --------------------------------
// Geschrieben wird fruehestens SOLL_SICHERN_NACH_MS nach der ersten
// Aenderung. Wer am Display zehnmal auf "+" tippt, loest damit einen
// Schreibvorgang aus, nicht zehn.
static void soll_sichern_pruefen(void) {
    static bool fehler_gemeldet = false;
    const int64_t jetzt = esp_timer_get_time();

    if (s_soll == s_soll_gesichert && s_soll_dHz == s_hz_gesichert) {
        s_soll_dirty_us = 0;
        return;
    }
    if (s_soll_dirty_us == 0) {
        s_soll_dirty_us = jetzt;
        return;
    }
    if (jetzt - s_soll_dirty_us < (int64_t)SOLL_SICHERN_NACH_MS * 1000) return;

    const esp_err_t err = settings_soll_sichern(s_soll, s_soll_dHz);
    s_soll_dirty_us = 0;
    if (err == ESP_OK) {
        s_soll_gesichert = s_soll;
        s_hz_gesichert   = s_soll_dHz;
        fehler_gemeldet  = false;
        ESP_LOGI(TAG, "Sollzustand gesichert: %u °C / %u.%u Hz",
                 s_soll, s_soll_dHz / 10, s_soll_dHz % 10);
    } else if (!fehler_gemeldet) {
        ESP_LOGW(TAG, "Sollzustand nicht gesichert: %s", esp_err_to_name(err));
        fehler_gemeldet = true;
    }
}

static void controller_task(void *arg) {
    uint8_t frame[BLUEWIRE_FRAME_LEN];

    // Sollwert von vor dem Neustart zurueckholen. Was die Heizung gerade
    // TUT, fragen wir nicht ab — das meldet sie im RunState von selbst.
    const bool geladen = settings_soll_laden(&s_soll, &s_soll_dHz);
    // Auf die aktuellen Pumpengrenzen ziehen: Der gespeicherte Wert kann von
    // frueheren Grenzen stammen. Auf den Bus kaeme er ohnehin nicht, aber die
    // Anzeige zeigte sonst eine Frequenz, die die Heizung nie bekommt.
    // Ohne gespeicherten Wert gilt die untere Grenze — hier und nicht erst in
    // der Schleife, sonst sichert der erste Durchlauf eine 0 als Frequenz.
    s_soll_dHz = hz_begrenzen(s_soll_dHz ? s_soll_dHz : settings_get().pump_min_dHz);
    if (geladen)
        ESP_LOGI(TAG, "Sollzustand aus dem Speicher: %u °C / %u.%u Hz",
                 s_soll, s_soll_dHz / 10, s_soll_dHz % 10);
    s_soll_gesichert = s_soll;
    s_hz_gesichert   = s_soll_dHz;

    // Beim Task-Watchdog anmelden. Er startet nichts neu (Panic ist bewusst
    // aus), aber ein haengender Bus-Master steht damit im Mitschnitt, bevor
    // der eigene Bus-Watchdog die Reissleine zieht.
    const bool wdt = (esp_task_wdt_add(NULL) == ESP_OK);
    if (!wdt) ESP_LOGW(TAG, "Bus-Master nicht beim Task-Watchdog angemeldet");

    ESP_LOGI(TAG, "Bus-Master laeuft — sende Controller-Frames alle %d ms", TX_PERIOD_MS);
#ifdef PRUEFSTAND_OHNE_HEIZUNG
    ESP_LOGW(TAG, "PRUEFSTAND-BUILD: Wartung ohne Heizungsbus erlaubt — nicht an eine Heizung anschliessen");
#endif
    for (;;) {
        // Lebenszeichen fuer beide Wachen. Am Anfang der Runde, damit auch
        // der Abbruchpfad weiter unten (unplausibler Frame) davon erfasst ist.
        s_runde_ms = jetzt_ms();
        if (wdt) esp_task_wdt_reset();

        soll_sichern_pruefen();
        tankstand_sichern(); // ausserhalb der Controller-Sperre, nicht pro Pumpenhub schreiben
        // Seltene Wiederholung bei NVS-Fehler; die Bus-Sperre bleibt dabei frei.
        if (s_automatik_stop_sperre && esp_timer_get_time() >= s_auto_sichern_us) {
            const settings_t stop_cfg = settings_get();
            if (stop_cfg.automatik_generation != s_auto_stop_generation)
                s_automatik_stop_sperre = false; // Bewusst erneut aktiviert.
            else if (stop_cfg.automatik_aktiv &&
                     settings_automatik_stop_sichern(s_auto_stop_generation) != ESP_OK)
                ESP_LOGE(TAG, "Automatik lokal gestoppt, NVS-Abschaltung fehlgeschlagen");
            s_auto_sichern_us = esp_timer_get_time() + 30LL * 1000000;
        }
        xSemaphoreTake(s_betrieb_lock, portMAX_DELAY);
        drain_cmd_queue();

        // Limits bei jedem Frame frisch lesen — sie sind ueber die
        // Einstellungen zur Laufzeit aenderbar.
        const bool auto_guard = settings_automatik_rahmen_begin();
        settings_t cfg = settings_get();

        // Erst die Konstanten setzen, die jedes Original-Bedienteil sendet,
        // dann die geraetespezifischen Werte darueber. So bleibt kein Byte
        // versehentlich null — die Heizung uebernimmt Teile des Frames in
        // ihr EEPROM, dort duerfen keine Fantasiewerte landen.
        bluewire_ctrl_t c;
        bluewire_ctrl_defaults(&c);

        // Regelgroesse holen. Ohne gueltigen Messwert wird NICHT geraten:
        // dann faellt der Thermostatbetrieb aus und die Heizung laeuft mit
        // fester Foerderrate weiter. Eine erfundene Raumtemperatur waere
        // schlimmer — die Heizung wuerde entweder dauerhaft volle Leistung
        // fahren oder abregeln, je nachdem in welche Richtung man raet.
        const raumtemp_stand_t rt = raumtemp_stand();
        const bool thermostat_moeglich = (rt.quelle != RAUMTEMP_QUELLE_KEINE);
        if (!cfg.automatik_aktiv || cfg.automatik_generation != s_auto_stop_generation)
            s_automatik_stop_sperre = false;
        const bool auto_aktiv = cfg.automatik_aktiv && !s_automatik_stop_sperre &&
                                cfg.heiz_modus == HEIZ_MODUS_THERMOSTAT;
        if (auto_aktiv) {
            s_soll = cfg.automatik_aus_c;
            s_betrieb.priming = false;
        }
        if (s_auto_start_befehl && s_automatik.generation != cfg.automatik_generation) {
            if (s_betrieb.befehl == BETRIEB_START) s_betrieb.befehl = BETRIEB_RUHE;
            s_auto_start_befehl = false;
        }
        const heater_state_t auto_hz = heater_state_snapshot();
        const betriebsstand_t auto_bus = betriebsstand();
        const automatik_phase_t vorher_auto = s_automatik.status.phase;
        const automatik_aktion_t aktion = auto_guard ? automatik_schritt(&s_automatik,
            (automatik_eingang_t){ .jetzt_us = auto_bus.jetzt_us,
                .generation = cfg.automatik_generation,
                .aktiv = auto_aktiv, .bus_ok = auto_bus.bus_ok,
                .temp_gueltig = thermostat_moeglich, .temp_dC = rt.grad_dC,
                .tank_gesperrt = auto_bus.tank_gesperrt,
                .wartung = s_betrieb.wartung, .start_erlaubt = !s_stop_angefordert &&
                    betrieb_start_moeglich(&s_betrieb, auto_bus),
                .an = auto_bus.an, .run_state = auto_bus.run_state, .error = auto_hz.error,
                .ein_c = cfg.automatik_ein_c, .aus_c = cfg.automatik_aus_c }) : AUTOMATIK_KEINE;
        if (aktion == AUTOMATIK_START) {
            if (betrieb_starten(&s_betrieb, betriebsstand())) {
                s_auto_start_befehl = true;
                zeitplan_manuell_uebersteuern();
                ESP_LOGI(TAG, "Automatik START: Raum %d/10 C <= %u C", rt.grad_dC, cfg.automatik_ein_c);
            } else automatik_start_abgelehnt(&s_automatik);
        } else if (aktion == AUTOMATIK_STOP) {
            betrieb_stoppen(&s_betrieb); // Nicht manueller STOP: Automatik bleibt scharf.
            ESP_LOGI(TAG, "Automatik STOP: Raum %d/10 C >= %u C", rt.grad_dC, cfg.automatik_aus_c);
        }
        if (vorher_auto != s_automatik.status.phase)
            ESP_LOGI(TAG, "Automatik Zustand %d -> %d", vorher_auto, s_automatik.status.phase);
        if (thermostat_moeglich) {
            // Anzeige behaelt Minusgrade; nur das vorzeichenlose Bus-Byte
            // wird weiter unten auf 0 begrenzt.
            s_ist = rt.grad_c;
        }
        const bool notbetrieb = cfg.heiz_modus == HEIZ_MODUS_THERMOSTAT && !thermostat_moeglich;
        const bool fest_hz = cfg.heiz_modus == HEIZ_MODUS_FEST_HZ || notbetrieb;
        s_soll_dHz = hz_begrenzen(s_soll_dHz);
        uint8_t wirksam_dHz = notbetrieb ? hz_begrenzen(cfg.notbetrieb_dHz) : s_soll_dHz;
        const heater_state_t stand = heater_state_snapshot();
        const bool sanft = !fest_hz && cfg.regel_sanft && stand.run_state == BLUEWIRE_RS_RUN;
        // Beim Wechsel der Quelle/bei Neustart an der gemeldeten Leistung
        // ansetzen. Weder Startablauf noch Nachlauf wird hier beeinflusst.
        if (!sanft || strcmp(s_regler_quelle, rt.name)) s_sanft.bereit = false;
        snprintf(s_regler_quelle, sizeof(s_regler_quelle), "%s", rt.name);
        if (sanft) wirksam_dHz = sanftregler_schritt(&s_sanft, esp_timer_get_time(),
            rt.grad_dC, s_soll, cfg.pump_min_dHz, cfg.pump_max_dHz, stand.pump_dHz,
            controller_bus_state() == CTRL_BUS_OK);
        if (!thermostat_moeglich && cfg.heiz_modus == HEIZ_MODUS_THERMOSTAT &&
            !s_notbetrieb_gemeldet) {
            ESP_LOGW(TAG, "Keine Raumtemperatur — Frostschutz mit eigener Ersatzfrequenz");
            s_notbetrieb_gemeldet = true;
        } else if (thermostat_moeglich) {
            s_notbetrieb_gemeldet = false;
        }

        // Beim ersten Durchlauf nur merken — ein Neustart darf NICHT als
        // Aenderung gelten, sonst schreibt jeder Boot ins EEPROM.
        if (!s_params_bekannt) {
            s_letzte_params  = cfg;
            s_params_bekannt = true;
        } else if (params_verschieden(&cfg, &s_letzte_params)) {
            s_letzte_params   = cfg;
            s_uebernahme_rest = UEBERNAHME_FRAMES;
            ESP_LOGW(TAG, "Parameter geaendert — %d Frames mit Uebernahme-Kennung",
                     UEBERNAHME_FRAMES);
        }

        if (s_auto_start_befehl && (!auto_aktiv || !thermostat_moeglich || auto_hz.error > 1)) {
            if (s_betrieb.befehl == BETRIEB_START) s_betrieb.befehl = BETRIEB_RUHE;
            s_auto_start_befehl = false;
        }
        c.cmd          = current_cmd_byte();
        // Ein gerade schreibender Settings-Request darf nicht von einem alten
        // Auto-START ueberholt werden. STOP/IDLE bleiben jederzeit moeglich.
        if (s_auto_start_befehl && !auto_guard && c.cmd == BLUEWIRE_CMD_START)
            c.cmd = BLUEWIRE_CMD_IDLE;
        if (s_betrieb.befehl != BETRIEB_START) s_auto_start_befehl = false;
        c.ist_temp     = s_ist > 0 ? (uint8_t)s_ist : 0;
        // Im Fest-Hz-Betrieb reist der Sollwert auf der Temperaturskala:
        // Byte 4 waehlt ueber 8..35 die Pumpenfrequenz, Byte 3 geht als 0
        // raus (erledigt bluewire_build_ctrl anhand der Betriebsart).
        if (fest_hz || sanft) {
            c.mode      = BLUEWIRE_MODE_FIXED_HZ;
            c.soll_temp = bluewire_hz_zu_sollbyte(wirksam_dHz,
                                                  cfg.pump_min_dHz, cfg.pump_max_dHz);
        } else {
            c.mode      = BLUEWIRE_MODE_THERMOSTAT;
            c.soll_temp = s_soll;
        }
        c.min_pump_dHz = cfg.pump_min_dHz;
        c.max_pump_dHz = cfg.pump_max_dHz;
        c.min_fan_rpm  = cfg.fan_min_rpm;
        c.max_fan_rpm  = cfg.fan_max_rpm;
        c.voltage_dV   = cfg.voltage_dV;
        c.fan_sensor   = cfg.fan_sensor;
        c.glow_power   = cfg.glow_power;
        c.priming      = s_betrieb.priming;
        c.start        = (s_uebernahme_rest > 0) ? BLUEWIRE_START_LCD
                                                 : BLUEWIRE_START_ROTARY;

        // Letzte Reissleine vor dem Bus. Schlaegt sie an, ist die
        // Konfiguration kaputt — dann lieber gar nichts senden, als der
        // Heizung dauerhaft falsche Werte einzuschreiben.
        const char *grund = bluewire_ctrl_pruefen(&c);
        if (grund) {
            if (!s_frame_gemeldet) {
                ESP_LOGE(TAG, "Frame NICHT gesendet: %s", grund);
                s_frame_gemeldet = true;
            }
            heater_state_set_soll_ist(s_ist, s_soll);
            // Nichts gesendet -> kein Echo zu erwarten, und frame ist in
            // diesem Durchlauf gar nicht erst gebaut worden.
            if (auto_guard) settings_automatik_rahmen_ende();
            betrieb_freigeben();
            collect_responses(NULL, TX_PERIOD_MS - 10);
            continue;
        }
        s_frame_gemeldet = false;

        bluewire_build_ctrl(&c, frame);
        const int gesendet = uart_write_bytes(BW_UART, frame, BLUEWIRE_FRAME_LEN);
        if (gesendet != BLUEWIRE_FRAME_LEN) {
            // Ein halber Frame auf dem Bus ist kein Drama — die Heizung
            // verwirft ihn an der CRC. Gemeldet werden muss es trotzdem,
            // sonst sucht man den Fehler bei der Verkabelung.
            if (!s_tx_gemeldet) {
                ESP_LOGE(TAG, "UART sendete %d von %d Bytes", gesendet, BLUEWIRE_FRAME_LEN);
                s_tx_gemeldet = true;
            }
        } else {
            s_tx_gemeldet = false;
            if (s_tx_zaehler < 3) s_tx_zaehler++;
        }
        logbuch_frame(true, frame, BLUEWIRE_FRAME_LEN);
        if (gesendet == BLUEWIRE_FRAME_LEN && controller_bus_state() == CTRL_BUS_OK &&
            s_uebernahme_rest > 0 && --s_uebernahme_rest == 0)
            ESP_LOGI(TAG, "Parameter uebertragen — wieder im Normalbetrieb (0x78)");
        heater_state_set_soll_ist(s_ist, s_soll);
        heater_state_set_modus(fest_hz, wirksam_dHz);
        heater_state_set_regler(sanft, rt.grad_dC);
        heater_state_set_temp_quelle(rt.quelle != RAUMTEMP_QUELLE_KEINE,
                                     rt.name, rt.alter_s);

        // Bei START auch die UART-Ausgabe abschliessen, bevor eine Aenderung
        // "Automatik aus" bestaetigt werden kann (24 Byte brauchen knapp 10 ms).
        if (auto_guard && s_auto_start_befehl && c.cmd == BLUEWIRE_CMD_START)
            uart_wait_tx_done(BW_UART, pdMS_TO_TICKS(20));
        if (auto_guard) settings_automatik_rahmen_ende();
        betrieb_freigeben();

        // Rest der Periode: Antwort(en) einsammeln (Echo wird verworfen)
        collect_responses(frame, TX_PERIOD_MS - 10);
    }
}

bool controller_start(void) {
    // Reihenfolge mit Absicht: erst die Queue, dann der UART. Scheitert die
    // Queue, ist der Bus-Master nicht bedienbar — dann soll auch kein
    // Treiber installiert sein und erst recht kein Task laufen, der gleich
    // mit einem NULL-Handle in xQueueReceive() liefe.
    s_betrieb_lock = xSemaphoreCreateMutex();
    if (!s_betrieb_lock) return false;
    s_cmd_q = xQueueCreate(8, sizeof(ctrl_msg_t));
    if (!s_cmd_q) {
        ESP_LOGE(TAG, "Kommando-Queue nicht angelegt — Bus-Master startet nicht");
        return false;
    }

    uart_init();

    if (xTaskCreate(controller_task, "bus_master", 4096, NULL, 12, NULL) != pdPASS) {
        ESP_LOGE(TAG, "Bus-Master-Task nicht angelegt — kein Frame geht auf den Bus");
        uart_driver_delete(BW_UART);
        vQueueDelete(s_cmd_q);
        s_cmd_q = NULL;         // laesst die post-Funktionen sauber ablehnen
        return false;
    }

    // Bus-Watchdog zuletzt: Er darf erst laufen, wenn es einen Bus-Master gibt,
    // den er ueberwachen kann. Scheitert er, laeuft alles weiter — dann fehlt
    // nur der Neustart im Haengefall, und das ist kein Grund, den Bus
    // stillzulegen.
    // Erst stempeln, dann scharf machen. Sonst zaehlte die Frist ab einem
    // Zeitpunkt, an dem es den Bus-Master noch gar nicht gab — und bliebe der
    // Task vor seiner ersten Runde stehen, wuerde das nie auffallen.
    s_runde_ms = jetzt_ms();
    const esp_timer_create_args_t ta = { .callback = bus_watchdog_cb, .name = "bus_wdt" };
    if (esp_timer_create(&ta, &s_watchdog) != ESP_OK ||
        esp_timer_start_periodic(s_watchdog, 1000000) != ESP_OK)
        ESP_LOGW(TAG, "Bus-Watchdog nicht gestartet — haengender Bus-Master bliebe liegen");
    else
        ESP_LOGI(TAG, "Bus-Watchdog scharf: Neustart, wenn der Bus-Master %d s schweigt",
                 CONTROLLER_HANG_MS / 1000);
    return true;
}

static bool nachricht_senden(controller_cmd_t cmd, uint8_t wert) {
    if (!s_cmd_q || !betrieb_sperren()) return false;
    bool erlaubt = !s_betrieb.wartung;
    if (settings_get().automatik_aktiv && cmd != CTRL_CMD_STOP &&
        cmd != CTRL_CMD_PRIME_OFF && cmd != CTRL_CMD_UEBERNAHME) erlaubt = false;
    const betriebsstand_t stand = betriebsstand();
    if (cmd == CTRL_CMD_START)
        erlaubt = erlaubt && !s_stop_angefordert && betrieb_start_moeglich(&s_betrieb, stand);
    if (cmd == CTRL_CMD_START_PLAN)
        erlaubt = erlaubt && !s_stop_angefordert && !s_betrieb.priming &&
                  s_betrieb.befehl != BETRIEB_STOP && stand.bus_ok &&
                  stand.run_state <= BLUEWIRE_RS_RUN &&
                  (stand.run_state != BLUEWIRE_RS_OFF || !stand.tank_gesperrt);
    if (cmd == CTRL_CMD_PRIME_ON) {
        betriebslogik_t probe = s_betrieb;
        erlaubt = erlaubt && !s_stop_angefordert && betrieb_priming(&probe, stand, true);
    }
    const bool stopp = cmd == CTRL_CMD_STOP || cmd == CTRL_CMD_STOP_PLAN;
    if (cmd == CTRL_CMD_STOP || cmd == CTRL_CMD_PRIME_OFF) erlaubt = true;
    else if (cmd == CTRL_CMD_STOP_PLAN && !settings_get().automatik_aktiv) erlaubt = true;
    const ctrl_msg_t msg = { .cmd = cmd, .wert = wert };
    bool ok = false;
    if (erlaubt) {
        // STOP hat Vorrang vor allen noch nicht ausgefuehrten Befehlen.
        if (stopp) { xQueueReset(s_cmd_q); s_stop_angefordert = true; }
        ok = xQueueSend(s_cmd_q, &msg, 0) == pdTRUE;
    }
    betrieb_freigeben();
    return ok;
}

bool controller_post_cmd(controller_cmd_t cmd) {
    if (cmd < CTRL_CMD_START || cmd > CTRL_CMD_UEBERNAHME) return false;
    return nachricht_senden(cmd, 0);
}

bool controller_post_soll(uint8_t grad_c) {
    if (grad_c < SOLL_MIN || grad_c > SOLL_MAX) return false;
    return nachricht_senden(CTRL_CMD_SOLL_SET, grad_c);
}

bool controller_post_start_plan(uint8_t grad_c) {
    if (grad_c < SOLL_MIN || grad_c > SOLL_MAX) return false;
    return nachricht_senden(CTRL_CMD_START_PLAN, grad_c);
}

bool controller_post_hz(uint8_t dHz) {
    return nachricht_senden(CTRL_CMD_HZ_SET, dHz);
}
