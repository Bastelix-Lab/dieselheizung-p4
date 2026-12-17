// =====================================================================
// Dieselheizung-Steuerung — Firmware (Meilenstein 2)
//
// Der ESP32-P4 ist Bus-Master (Ersatz-Controller): sendet Controller-Frames
// auf den 25000-Baud-Blue-Wire-Bus, liest die Antworten der Heizung (bzw. am
// Tisch: des Emulator-ESP), verbindet sich per WLAN ueber den C6 und serviert
// eine Glass-Webseite als Display-Ersatz.
// =====================================================================
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "esp_log.h"
#include "esp_chip_info.h"
#include "esp_system.h"
#include "esp_mac.h"
#include "esp_ota_ops.h"
#include "bluewire.h"
#include "heater_state.h"
#include "controller.h"
#include "wifi.h"
#include "display.h"
#include "boot_video.h"
#include "settings.h"
#include "tankstand.h"
#include "raumtemp.h"
#include "ui.h"
#include "zeit.h"
#include "zeitplan.h"
#include "logbuch.h"
#include "webserver.h"
#include "c6_update.h"
#include "ble_empfang.h"
#include "esp_timer.h"

int bluewire_selftest(void);

static const char *TAG = "main";

// Klartext statt Zahl: "Zustand 2" muesste man nachschlagen, und nachschlagen
// tut es niemand, der eine Woche spaeter in den Mitschnitt schaut.
static const char *ota_lage_name(esp_ota_img_states_t z) {
    switch (z) {
    case ESP_OTA_IMG_NEW:            return "NEU (Bootloader hat noch nicht uebernommen)";
    case ESP_OTA_IMG_PENDING_VERIFY: return "AUF PROBE (Bestaetigung faellig)";
    case ESP_OTA_IMG_VALID:          return "GUELTIG";
    case ESP_OTA_IMG_INVALID:        return "UNGUELTIG";
    case ESP_OTA_IMG_ABORTED:        return "ABGEBROCHEN";
    case ESP_OTA_IMG_UNDEFINED:      return "UNBESTIMMT (per Kabel geflasht, kein Rueckfall noetig)";
    default:                         return "unbekannt";
    }
}

static esp_timer_handle_t s_ota_probe;
static void ota_probe_abgelaufen(void *arg) {
    (void)arg;
    ESP_LOGE(TAG, "Update-Probe nicht innerhalb von 60 s bestaetigt — Neustart zum Rueckfall");
    esp_restart();
}

// Nur nach einem OTA-Start aus PENDING_VERIFY. Kein Zugriff auf LVGL-Objekte
// und keine LVGL-Sperre: deren Task muss waehrend der Probe selbst fortschreiten.
static bool ota_probe_gesund(bool protokoll_ok, bool bus_gestartet, bool ui_bereit) {
    if (!protokoll_ok || !bus_gestartet || !ui_bereit) return false;
    const bool netz_noetig = settings_get().net_mode != NET_MODE_OFF;
    for (int i = 0; i < 100 &&
         (!controller_bereit() || (netz_noetig && !webserver_bereit())); i++)
        vTaskDelay(pdMS_TO_TICKS(100));
    if (!controller_bereit() || (netz_noetig && !webserver_bereit())) return false;

    const uint32_t anfang = ui_fortschritt();
    uint32_t zuletzt = anfang;
    int64_t letzter_tick_us = esp_timer_get_time();
    const int64_t bis_us = letzter_tick_us + 10000000;
    while (esp_timer_get_time() < bis_us) {
        vTaskDelay(pdMS_TO_TICKS(100));
        const int64_t jetzt_us = esp_timer_get_time();
        const uint32_t ticks = ui_fortschritt();
        if (ticks != zuletzt) {
            zuletzt = ticks;
            letzter_tick_us = jetzt_us;
        }
        // Tickperiode 500 ms, mit 1,5 s Spielraum. Auch der 2-s-DMA-Timeout
        // kann so nicht unmittelbar nach einer zu fruehen VALID-Freigabe liegen.
        if (jetzt_us - letzter_tick_us >= 1500000 || !controller_bereit() ||
            (netz_noetig && !webserver_bereit())) return false;
    }
    return zuletzt != anfang;
}

void app_main(void) {
    // Ganz zuerst: ab hier haelt der Mitschnitt alles fest, was geloggt wird.
    // Stand er weiter unten, fehlten im Fernzugriff genau die Zeilen, auf die
    // es ankommt — der Geraetekopf und ein fehlgeschlagener Selbsttest.
    logbuch_init();
    const esp_partition_t *probe_partition = esp_ota_get_running_partition();
    esp_ota_img_states_t probe_lage;
    const bool auf_probe = probe_partition &&
        esp_ota_get_state_partition(probe_partition, &probe_lage) == ESP_OK &&
        probe_lage == ESP_OTA_IMG_PENDING_VERIFY;
    if (auf_probe) {
        const esp_timer_create_args_t timer = { .callback = ota_probe_abgelaufen, .name = "ota_probe" };
        if (esp_timer_create(&timer, &s_ota_probe) != ESP_OK ||
            esp_timer_start_once(s_ota_probe, 60LL * 1000000) != ESP_OK) {
            ESP_LOGE(TAG, "Update-Probe kann nicht ueberwacht werden — Rueckfall");
            esp_ota_mark_app_invalid_rollback_and_reboot();
            return;
        }
    }

    // Warum lief das Geraet gerade neu an? Das ROM schreibt seinen Grund
    // ("rst:0xc" und dergleichen) heraus, BEVOR der Mitschnitt existiert — er
    // landet also nur auf der seriellen Konsole. Ohne angeschlossenes Kabel
    // ist der Neustartgrund damit unsichtbar, und genau das hat am 10.08.2026
    // zweimal Zeit gekostet: einmal bei einem Brownout, einmal bei einem
    // Rueckfall nach einem missglueckten Update.
    const char *grund;
    switch (esp_reset_reason()) {
    case ESP_RST_POWERON:   grund = "Strom eingeschaltet";                  break;
    case ESP_RST_SW:        grund = "Neustart aus der Software";            break;
    case ESP_RST_PANIC:     grund = "ABSTURZ (Panic) — vorige Fassung geprüft?"; break;
    case ESP_RST_INT_WDT:   grund = "Interrupt-Watchdog";                   break;
    case ESP_RST_TASK_WDT:  grund = "Task-Watchdog";                        break;
    case ESP_RST_WDT:       grund = "Watchdog";                             break;
    case ESP_RST_BROWNOUT:  grund = "BROWNOUT — Versorgung brach ein";      break;
    case ESP_RST_DEEPSLEEP: grund = "aus dem Tiefschlaf";                   break;
    case ESP_RST_EXT:       grund = "Reset-Leitung von aussen";             break;
    // Beim Flashen und Debuggen ueber das USB-JTAG des Chips — der Normalfall
    // am Basteltisch. Ohne diese Faelle stand hier "unbekannt", und eine
    // Auskunft, die im haeufigsten Fall nichts sagt, taugt nichts.
    case ESP_RST_USB:       grund = "USB (geflasht oder zurueckgesetzt)";   break;
    case ESP_RST_JTAG:      grund = "JTAG";                                 break;
    case ESP_RST_SDIO:      grund = "ueber SDIO";                           break;
    case ESP_RST_CPU_LOCKUP: grund = "ABSTURZ (CPU haengt, Doppelfehler)";  break;
    case ESP_RST_PWR_GLITCH: grund = "Spannungseinbruch (Glitch)";          break;
    case ESP_RST_EFUSE:     grund = "eFuse-Fehler";                         break;
    default:                grund = "unbekannt";                            break;
    }
    ESP_LOGI(TAG, "Neustartgrund: %s", grund);
    if (logbuch_vorher_anzahl())
        ESP_LOGI(TAG, "%u Logzeilen vom vorigen Lauf erhalten: /api/log?was=vorher",
                 (unsigned)logbuch_vorher_anzahl());

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    // Der Bus-Watchdog ueber dem Bus-Master hinterlaesst vor seinem Neustart eine
    // Notiz im RTC-Speicher — ohne sie waere er im Mitschnitt von jedem
    // anderen Software-Neustart nicht zu unterscheiden. Nur einmal abfragen:
    // das Abholen quittiert den Merker.
    const uint32_t wh = controller_bus_watchdog_neustarts();
    if (wh)
        ESP_LOGE(TAG, "Der vorige Lauf wurde vom Bus-Watchdog beendet: Bus-Master hing"
                      " (%lu. Mal in Folge)", (unsigned long)wh);

    esp_chip_info_t chip;
    esp_chip_info(&chip);
    uint8_t mac[6] = {0};
    // Der P4 hat kein eigenes WLAN-MAC-Interface; der Funk sitzt auf dem C6.
    // Fuer die Geraetekennung gilt dieselbe eFuse-MAC wie in mqtt.c.
    esp_efuse_mac_get_default(mac);
    ESP_LOGI(TAG, "=====================================================");
    ESP_LOGI(TAG, " Dieselheizung-FW — Meilenstein 2 (Bus-Master + Web)");
    ESP_LOGI(TAG, " Chip: ESP32-P4, %d Core(s), Rev v%d.%d",
             chip.cores, chip.revision / 100, chip.revision % 100);
    ESP_LOGI(TAG, " MAC:  %02x:%02x:%02x:%02x:%02x:%02x",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    ESP_LOGI(TAG, "=====================================================");

    // Der Selbsttest prueft CRC, Frame-Aufbau und die Umrechnungen gegen
    // mitgeschnittene Original-Frames. Schlaegt er fehl, stimmt der
    // Protokollkern nicht — dann darf nichts auf den Bus, denn die Heizung
    // uebernimmt Teile jedes Frames dauerhaft in ihr EEPROM.
    const bool protokoll_ok = (bluewire_selftest() == 0);
    if (!protokoll_ok)
        ESP_LOGE(TAG, "Protokoll-Kern FEHLERHAFT — Bus bleibt stumm, nur Diagnose");

    settings_init();        // Betriebsart + Pumpengrenzen aus NVS
    c6_update_init();       // Nur Status laden; niemals selbststaendig updaten
    tankstand_init();       // Vorrat laden; unbekannter Tank darf nicht starten
    zeit_init();            // DS3231 am I2C; NTP kommt spaeter ueber wifi.c
    raumtemp_init();        // Regelgroesse: Quellen und Korrekturwert
    raumtemp_lokal_start(); // Fuehler im Geraet am selben I2C wie die Uhr
    heater_state_init();    // vor der Oberflaeche: sie liest diesen Zustand

    // Bus, Zeitschaltuhr und Funk ZUERST — die Boot-Animation gleich dauert
    // ein paar Sekunden, und die Heizung soll solange nicht ohne
    // Controller-Frames dastehen. Alles davon laeuft in eigenen Tasks.
    // Ohne bestandenen Selbsttest laeuft das Geraet als reines Diagnosegeraet
    // weiter: Web, Display und Mitschnitt arbeiten, nur der Bus-Master bleibt
    // aus. Die Kommando-Funktionen lehnen dann alles ab (keine Queue), und
    // der Verbindungszustand bleibt "unbekannt" — Start und Priming sind
    // damit ohnehin gesperrt.
    bool bus_gestartet = false;
    if (protokoll_ok) {
        bus_gestartet = controller_start(); // UART + Bus-Master-Task
    } else {
        ESP_LOGE(TAG, "Bus-Master NICHT gestartet — Selbsttest fehlgeschlagen");
    }
    zeitplan_init();        // Zeitschaltuhr — braucht Uhrzeit und Kommando-Queue
    wifi_start();           // WLAN ueber C6; startet bei GOT_IP den Webserver
    ble_empfang_start();    // BLE-Raumfuehler empfangen und regeln lassen, Controller im C6

    // Panel hochfahren. Faellt es aus, laeuft die Heizungssteuerung trotzdem
    // weiter — Web und Bus sind wichtiger als die Anzeige.
    bool ui_bereit = false;
    if (display_init() == ESP_OK) {
        display_backlight_set(80);
        boot_video_abspielen();     // blockiert; endet auf Schwarz (Ausblende)
        display_backlight_set(0);   // dunkel halten, waehrend die UI aufbaut
        ui_bereit = ui_start() == ESP_OK;
        if (!ui_bereit) {
            ESP_LOGE(TAG, "Oberflaeche fehlgeschlagen — zeige Testbild");
            display_test_pattern();
        }
        // Sanft einblenden: erst im Dunkeln fertig rendern lassen (sonst
        // blitzt der allererste Bildaufbau in die Rampe), dann langsam hoch.
        vTaskDelay(pdMS_TO_TICKS(300));
        for (int b = 0; b <= 80; b += 2) {
            display_backlight_set(b);
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    } else {
        ESP_LOGE(TAG, "Display-Init fehlgeschlagen — weiter ohne Panel");
    }

    // Ganz zum Schluss: Diese Fassung hat sich bewaehrt.
    //
    // Nach einem Update laeuft die neue App auf Probe. Kommt sie bis hierher,
    // stehen Bus, WLAN, Webserver und Anzeige — dann darf sie bleiben. Bleibt
    // die Bestaetigung aus, weil sie vorher abstuerzt oder haengt, startet der
    // Bootloader beim naechsten Mal wieder die alte Partition.
    //
    // Absichtlich hier und nicht frueher: Eine App, die nur bis zur Haelfte
    // kommt, hat den Rueckfall noetiger als eine, die gar nicht erst startet —
    // letztere faellt von selbst zurueck, erstere waere ohne diese Stelle
    // dauerhaft installiert und das Geraet nur noch per Kabel zu retten.
    const esp_partition_t *lauf = esp_ota_get_running_partition();
    esp_ota_img_states_t lage;
    const esp_err_t lerr = lauf ? esp_ota_get_state_partition(lauf, &lage)
                                : ESP_ERR_INVALID_ARG;

    // Bedingungslos protokollieren, auch wenn nichts zu tun ist. Vorher stand
    // hier nur eine Meldung INNERHALB des PENDING_VERIFY-Zweigs — und als am
    // 10.08.2026 nach einem Update weder die eine noch die andere Zeile im
    // Mitschnitt stand, war nicht zu unterscheiden, ob der Bootloader den
    // Zustand nicht setzt oder ob das Auslesen fehlschlug. Ein Zustand, den
    // man nur beim Wechsel sieht, ist praktisch unsichtbar.
    if (lerr != ESP_OK) {
        ESP_LOGW(TAG, "Partitionszustand nicht lesbar: %s — Rueckfall ungeprueft",
                 esp_err_to_name(lerr));
    } else {
        ESP_LOGI(TAG, "Laeuft aus %s, Zustand %s", lauf->label, ota_lage_name(lage));
        if (lage == ESP_OTA_IMG_PENDING_VERIFY) {
            // Keine Heizungsantwort erforderlich: Updates bleiben am Tisch moeglich.
            // UI ist AUCH bei aktivem WLAN zwingend. Vor VALID werden zehn
            // Sekunden echte LVGL-Fortschritte beobachtet; der 60-s-Timer bleibt aktiv.
            const bool gesund = ota_probe_gesund(protokoll_ok, bus_gestartet, ui_bereit);
            if (!gesund) {
                ESP_LOGE(TAG, "Update-Probe fehlgeschlagen: Protokoll/Bus/Web/UI nicht gesund — Rueckfall");
                esp_ota_mark_app_invalid_rollback_and_reboot();
                return;
            }
            if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK)
            {
                if (s_ota_probe) { esp_timer_stop(s_ota_probe); esp_timer_delete(s_ota_probe); s_ota_probe = NULL; }
                ESP_LOGI(TAG, "Update bestaetigt — %s bleibt", lauf->label);
            }
            else
                ESP_LOGE(TAG, "Update NICHT bestaetigt — faellt beim Neustart zurueck");
        }
    }
}
