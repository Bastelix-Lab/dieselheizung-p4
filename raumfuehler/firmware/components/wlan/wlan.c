#include <string.h>
#include <ctype.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_attr.h"
#include "esp_timer.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "wlan.h"

static const char *TAG = "wlan";

// Ein Namensraum fuer alles Geraetespezifische. Der Geraetename liegt
// auch darin, deshalb nicht "wlan" als Namen nehmen.
#define NVS_BEREICH   "fuehler"
#define NVS_SSID      "ssid"
#define NVS_PASS      "pass"

#define BIT_VERBUNDEN   BIT0
#define BIT_GESCHEITERT BIT1    // ein Anlauf innerhalb eines Versuchs ist gescheitert
#define BIT_ANGEMELDET  BIT2    // am Netz angemeldet, die IP-Adresse fehlt noch

// Laeuft die Frist ab, waehrend die Station schon am Netz haengt und nur noch
// auf ihre Adresse wartet (DHCP am Hotspot der Heizung: gemessen 1,0-1,5 s),
// waere Verwerfen und neu Suchen teurer als kurz weiterzuwarten.
#define NACHFRIST_ADRESSE_MS 2500

// Wie lange auf eine Verbindung gewartet wird. Am Kabel grosszuegig, am
// Akku knapp — dort ist Wartezeit unmittelbar Ladung.
//
// Die 10 s sind gemessen begruendet: Ein geglueckter Aufbau brauchte am
// 11.08.2026 rund 2,9 s (Kanal 6, -86 dBm, also schon schwaches Signal).
// Das ist mehr als dreifache Reserve. Laeuft eine Verbindung doch einmal
// in die Frist, faellt eine Meldung aus — die Heizung verwirft ihren
// Wert aber erst nach 600 s, das kostet also nichts.
#define VERSUCH_MS          20000
#define VERSUCH_SPARSAM_MS  10000

// Schnellanmeldung am Akku: Kanal und BSSID des Heizungs-Hotspots aus
// dem letzten geglueckten Aufbau. Ohne sie muss die Station den
// versteckten Hotspot auf allen Kanaelen aktiv erfragen, und das ist
// der teuerste Teil des Verbindungsaufbaus. Mit ihnen fragt sie gezielt
// auf einem Kanal nach genau einem Geraet.
//
// Der Kanal ist trotzdem NICHT festgenagelt (siehe verbinden()): Scheitert
// der schnelle Versuch, weil die Heizung mit ihrem Heimnetz den Kanal
// gewechselt hat, wird der Merker verworfen und wie bisher ueber alle
// Kanaele gesucht. Das kostet einmal die kurze Frist unten, dann ist
// der neue Kanal wieder gemerkt.
#define VERSUCH_SCHNELL_MS   4000

typedef struct {
    bool    gueltig;
    uint8_t kanal;
    uint8_t bssid[6];
} schnellzugang_t;

static RTC_DATA_ATTR schnellzugang_t s_schnell;

// true = am USB-Kabel. Dort darf es langsam und gespraechig zugehen; am
// Akku wird jede Sekunde gespart, die nichts einbringt.
static bool s_am_kabel = true;

static EventGroupHandle_t s_bits;
static char s_ip[16]      = "0.0.0.0";
static char s_gateway[16] = "0.0.0.0";
static char s_id[WLAN_ID_MAX];
static wlan_lage_t s_lage = WLAN_LAGE_AUS;

// Waehrend eines Verbindungsversuchs darf sich nichts von selbst neu
// verbinden: Sonst kaempft der Ereignis-Handler gegen den naechsten
// Versuch, und man sieht im Log zwei Netze abwechselnd scheitern.
static bool s_will_verbinden = false;

// Grund der letzten Trennung waehrend eines Versuchs (fuers Log).
static volatile uint8_t s_letzter_grund;

static void schreiben(const char *text);

// Wiederverbinden aus dem Timer-Task statt aus dem Ereignis-Task.
static esp_timer_handle_t s_neu_timer;

static void neu_verbinden(void *arg) { esp_wifi_connect(); }

// ---------------------------------------------------------------------
// Notweg: Ersteinrichtung ueber die serielle Konsole
// ---------------------------------------------------------------------
// Der C3 haengt mit seinem eigenen USB-Serial-JTAG am Kabel; ohne
// installierten Treiber liefert ein Lesen auf stdin nichts zurueck, und
// man sitzt vor einer Eingabeaufforderung, die keine Eingabe annimmt.
static void konsole_bereit(void) {
    static bool schon = false;
    if (schon) return;
    usb_serial_jtag_driver_config_t cfg = {
        .tx_buffer_size = 256,
        .rx_buffer_size = 256,
    };
    if (usb_serial_jtag_driver_install(&cfg) != ESP_OK) return;
    // Ausgabe auf denselben Treiber umstellen. Sonst schreibt das Log
    // weiter ueber die ROM-Ausgabe, waehrend der Treiber die Schnittstelle
    // bereits uebernommen hat — die Zeilen verschwinden dann einfach, und
    // das Geraet wirkt abgestuerzt, obwohl es nur auf eine Eingabe wartet.
    usb_serial_jtag_vfs_use_driver();
    schon = true;
}

// Liest eine Zeile. Das Getippte wird im Klartext zurueckgeschickt, auch
// das Passwort: Ein Vertipper ist der haeufigste Grund, warum eine
// Verbindung nicht zustande kommt, und hinter Sternchen sucht man den
// Fehler ueberall sonst. Die Leitung ist ein Kabel zum eigenen Rechner.
static void zeile_lesen(const char *aufforderung, char *puffer, size_t len) {
    size_t n = 0;
    puffer[0] = '\0';
    schreiben(aufforderung);
    int64_t gezeigt_us = esp_timer_get_time();

    while (1) {
        uint8_t c;
        if (usb_serial_jtag_read_bytes(&c, 1, pdMS_TO_TICKS(500)) != 1) {
            // Die Aufforderung kam beim Start — wer den Monitor erst
            // danach oeffnet, sieht eine leere Zeile und haelt das Geraet
            // fuer abgestuerzt. Also solange wiederholen, bis jemand
            // anfaengt zu tippen.
            if (n == 0 && esp_timer_get_time() - gezeigt_us > 8000000) {
                schreiben("\r\n");
                schreiben(aufforderung);
                gezeigt_us = esp_timer_get_time();
            }
            continue;
        }

        if (c == '\r' || c == '\n') {
            if (n == 0) continue;              // Leerzeile ignorieren
            schreiben("\r\n");
            puffer[n] = '\0';
            return;
        }
        if (c == 0x08 || c == 0x7F) {          // Rueckschritt
            if (n > 0) { n--; schreiben("\b \b"); }
            continue;
        }
        if (c < 0x20 || n + 1 >= len) continue;

        puffer[n++] = (char)c;
        usb_serial_jtag_write_bytes(&c, 1, pdMS_TO_TICKS(100));
    }
}

static void schreiben(const char *text) {
    usb_serial_jtag_write_bytes(text, strlen(text), pdMS_TO_TICKS(200));
}

// ---------------------------------------------------------------------
// Gespeichertes Heimnetz
// ---------------------------------------------------------------------
static esp_err_t zugang_speichern(const char *ssid, const char *pass) {
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_BEREICH, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    err = nvs_set_str(h, NVS_SSID, ssid);
    if (err == ESP_OK) err = nvs_set_str(h, NVS_PASS, pass);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

static esp_err_t zugang_lesen(char *ssid, size_t ssid_len,
                              char *pass, size_t pass_len) {
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_BEREICH, NVS_READONLY, &h);
    if (err != ESP_OK) return err;
    size_t l1 = ssid_len, l2 = pass_len;
    err = nvs_get_str(h, NVS_SSID, ssid, &l1);
    if (err == ESP_OK) err = nvs_get_str(h, NVS_PASS, pass, &l2);
    nvs_close(h);
    return err;
}

bool wlan_heimnetz_bekannt(void) {
    char s[WLAN_SSID_MAX], p[WLAN_PASS_MAX];
    return zugang_lesen(s, sizeof(s), p, sizeof(p)) == ESP_OK;
}

esp_err_t wlan_zugang_loeschen(void) {
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_BEREICH, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    nvs_erase_key(h, NVS_SSID);
    nvs_erase_key(h, NVS_PASS);
    err = nvs_commit(h);
    nvs_close(h);
    return err;
}

// ---------------------------------------------------------------------
// Verbindung
// ---------------------------------------------------------------------
static void ereignis(void *arg, esp_event_base_t base, int32_t id, void *daten) {
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
        xEventGroupSetBits(s_bits, BIT_ANGEMELDET);
        return;
    }
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *e = daten;
        xEventGroupClearBits(s_bits, BIT_VERBUNDEN | BIT_ANGEMELDET);
        strcpy(s_ip, "0.0.0.0");
        if (!s_will_verbinden) {
            // Laeuft gerade ein Versuch: verbinden_mit() startet innerhalb
            // seiner Frist den naechsten Anlauf. Die eigene Trennung vor
            // einem Versuch (ASSOC_LEAVE) zaehlt nicht als Fehlschlag.
            if (e->reason != WIFI_REASON_ASSOC_LEAVE) {
                s_letzter_grund = e->reason;
                xEventGroupSetBits(s_bits, BIT_GESCHEITERT);
            }
            return;
        }
        // Unbegrenzt weiterversuchen, aber nicht im Sekundentakt: Der
        // Router kann neu starten, die Heizung kann kurz stromlos sein.
        // Ein Geraet, das nach drei Versuchen aufgibt, muesste von Hand
        // zurueckgesetzt werden — genau das soll ein Fuehler nicht.
        ESP_LOGW(TAG, "Verbindung weg (Grund %d), neuer Versuch in 5 s", e->reason);
        // NICHT hier warten: Diese Funktion laeuft im Ereignis-Task, und
        // ein vTaskDelay darin haelt die gesamte Ereignisverteilung an —
        // auch die Meldung ueber die neue IP-Adresse, auf die nebenan
        // jemand wartet. Stattdessen einen Wecker stellen und zurueck.
        esp_timer_start_once(s_neu_timer, 5000000);
        return;
    }
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = daten;
        snprintf(s_ip,      sizeof(s_ip),      IPSTR, IP2STR(&e->ip_info.ip));
        snprintf(s_gateway, sizeof(s_gateway), IPSTR, IP2STR(&e->ip_info.gw));
        ESP_LOGI(TAG, "verbunden, IP %s (Gateway %s)", s_ip, s_gateway);
        xEventGroupSetBits(s_bits, BIT_VERBUNDEN);
    }
}

// Ein Verbindungsversuch mit fester Frist. Der Kanal wird nur vorgegeben,
// wenn ein Schnellzugang aus dem letzten Aufwachen vorliegt: Der Hotspot
// der Heizung liegt zwar nominell auf Kanal 6, laeuft er aber neben ihrer
// Heimnetz-Verbindung, folgt er zwangsweise deren Kanal. Ein dauerhaft
// festgenagelter Kanal fuende ihn dann nie.
static bool verbinden_mit(const char *ssid, const char *pass, const char *zweck,
                          const schnellzugang_t *schnell, uint32_t frist_ms) {
    ESP_LOGI(TAG, "versuche %s (\"%s\")%s", zweck, ssid,
             schnell ? " — schnell auf gemerktem Kanal" : "");

    wifi_config_t wc = { 0 };
    strncpy((char *)wc.sta.ssid, ssid, sizeof(wc.sta.ssid) - 1);
    strncpy((char *)wc.sta.password, pass, sizeof(wc.sta.password) - 1);
    if (schnell) {
        wc.sta.channel   = schnell->kanal;
        wc.sta.bssid_set = true;
        memcpy(wc.sta.bssid, schnell->bssid, sizeof(wc.sta.bssid));
    }

    s_will_verbinden = false;                 // waehrenddessen kein Auto-Reconnect
    esp_wifi_disconnect();
    xEventGroupClearBits(s_bits, BIT_VERBUNDEN | BIT_GESCHEITERT | BIT_ANGEMELDET);
    if (esp_wifi_set_config(WIFI_IF_STA, &wc) != ESP_OK) return false;

    // Ein esp_wifi_connect() ist genau EIN Suchlauf. Der Hotspot der Heizung
    // ist versteckt und antwortet nur auf gezielte Anfragen — und sein C6
    // hoert ein Viertel der Zeit nach BLE-Paketen statt nach WLAN. Geht
    // eine Anfrage dabei verloren, endet der Lauf mit "nicht gefunden".
    // Wartete der Fuehler dann untaetig den Rest der Frist ab, fiele etwa
    // jede siebte Meldung ganz aus (gemessen: 3 von 21). Deshalb geht es
    // innerhalb der Frist gleich wieder los; die Frist selbst und damit der
    // hoechste Verbrauch bleiben gleich.
    int64_t ende_us = esp_timer_get_time() + (int64_t)frist_ms * 1000;
    unsigned anlaeufe = 0;
    bool gut = false, anlaufen = true, nachfrist = false;
    for (;;) {
        if (anlaufen) {
            if (esp_wifi_connect() != ESP_OK) break;
            anlaeufe++;
            anlaufen = false;
        }
        const int64_t rest_ms = (ende_us - esp_timer_get_time()) / 1000;
        EventBits_t b = 0;
        if (rest_ms > 0)
            b = xEventGroupWaitBits(s_bits, BIT_VERBUNDEN | BIT_GESCHEITERT,
                                    pdFALSE, pdFALSE, pdMS_TO_TICKS(rest_ms));
        if (b & BIT_VERBUNDEN) { gut = true; break; }
        if (b & BIT_GESCHEITERT) {
            xEventGroupClearBits(s_bits, BIT_GESCHEITERT);
            ESP_LOGI(TAG, "Anlauf %u gescheitert (Grund %u) — gleich der naechste",
                     anlaeufe, (unsigned)s_letzter_grund);
            if (esp_timer_get_time() + 50000 >= ende_us) break;
            vTaskDelay(pdMS_TO_TICKS(50));
            anlaufen = true;
            continue;
        }
        // Frist um. Haengt die Station schon am Netz, fehlt nur die Adresse.
        if (!nachfrist && (xEventGroupGetBits(s_bits) & BIT_ANGEMELDET)) {
            nachfrist = true;
            ende_us = esp_timer_get_time() + (int64_t)NACHFRIST_ADRESSE_MS * 1000;
            ESP_LOGI(TAG, "angemeldet, warte noch bis %d ms auf die Adresse",
                     NACHFRIST_ADRESSE_MS);
            continue;
        }
        break;
    }

    if (gut) {
        if (anlaeufe > 1) ESP_LOGI(TAG, "verbunden im %u. Anlauf", anlaeufe);
        s_will_verbinden = true;              // ab jetzt Verbindung halten
    } else {
        ESP_LOGW(TAG, "%u Anlauf/Anlaeufe in %lu ms ohne Verbindung (zuletzt Grund %u)",
                 anlaeufe, (unsigned long)frist_ms, (unsigned)s_letzter_grund);
        esp_wifi_disconnect();
    }
    return gut;
}

static bool verbinden(const char *ssid, const char *pass, const char *zweck) {
    return verbinden_mit(ssid, pass, zweck, NULL,
                         s_am_kabel ? VERSUCH_MS : VERSUCH_SPARSAM_MS);
}

// Kanal und BSSID des eben verbundenen Hotspots fuer das naechste
// Aufwachen merken.
static void schnellzugang_merken(void) {
    wifi_ap_record_t ap = { 0 };
    if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK || ap.primary == 0) {
        s_schnell.gueltig = false;
        return;
    }
    s_schnell.kanal = ap.primary;
    memcpy(s_schnell.bssid, ap.bssid, sizeof(s_schnell.bssid));
    s_schnell.gueltig = true;
}

// Ist der Hotspot der Heizung in Reichweite? Der Scan vorweg spart den
// langen Fehlversuch und liefert vor allem eine brauchbare Auskunft:
// "nicht in Reichweite" ist etwas anderes als "Passwort falsch".
bool wlan_heizungs_ap_da(void) {
    wifi_scan_config_t cfg = {
        .ssid        = (uint8_t *)WLAN_HEIZUNG_SSID,
        .show_hidden = false,
        .scan_type   = WIFI_SCAN_TYPE_ACTIVE,
    };
    if (esp_wifi_scan_start(&cfg, true) != ESP_OK) return false;

    uint16_t anzahl = 0;
    esp_wifi_scan_get_ap_num(&anzahl);
    if (anzahl == 0) {
        ESP_LOGI(TAG, "Hotspot \"%s\" nicht in Reichweite — Kopplungsfenster "
                      "an der Heizung offen?", WLAN_HEIZUNG_SSID);
        return false;
    }

    wifi_ap_record_t treffer = { 0 };
    uint16_t eins = 1;
    if (esp_wifi_scan_get_ap_records(&eins, &treffer) == ESP_OK)
        ESP_LOGI(TAG, "Hotspot \"%s\" gefunden (Kanal %d, %d dBm)",
                 WLAN_HEIZUNG_SSID, treffer.primary, treffer.rssi);
    else
        esp_wifi_clear_ap_list();
    return true;
}

bool wlan_zum_heizungs_ap(void) {
    // Der Scan ist NUR Diagnose, kein Tor zum Verbindungsversuch: Eine
    // versteckte SSID sendet keine Beacons mit Namen und taucht in keiner
    // Scanliste auf — verbinden kann man sich trotzdem, weil die Station
    // aktiv nach dem Namen fragt. Wer den Versuch vom Scan abhaengig
    // macht, sperrt sich genau den Fall aus, in dem der Hotspot dauerhaft
    // und deshalb unsichtbar laeuft.
    //
    // Und weil er nur Diagnose ist, entfaellt er am Akku ersatzlos: Er
    // kostete gemessene 2,9 s je Aufwachen — bei 7,4 s Wachzeit also
    // deutlich mehr als ein Drittel, fuer eine Logzeile, die niemand
    // liest, solange kein Kabel steckt.
    if (s_am_kabel) wlan_heizungs_ap_da();

    // Am Akku zuerst der schnelle Weg ueber den gemerkten Kanal. Scheitert
    // er, ist der Merker veraltet und wird verworfen — danach wie immer.
    bool gut = false;
    if (!s_am_kabel && s_schnell.gueltig) {
        const schnellzugang_t merker = s_schnell;
        gut = verbinden_mit(WLAN_HEIZUNG_SSID, WLAN_HEIZUNG_PASS,
                            "Hotspot der Heizung", &merker, VERSUCH_SCHNELL_MS);
        if (!gut) {
            ESP_LOGW(TAG, "gemerkter Kanal %u passt nicht mehr — suche auf allen",
                     merker.kanal);
            s_schnell.gueltig = false;
        }
    }
    if (!gut)
        gut = verbinden(WLAN_HEIZUNG_SSID, WLAN_HEIZUNG_PASS, "Hotspot der Heizung");
    if (!gut) return false;

    schnellzugang_merken();
    s_lage = WLAN_LAGE_HEIZUNGS_AP;
    return true;
}

esp_err_t wlan_heimnetz_uebernehmen(const char *ssid, const char *pass) {
    if (!ssid || !*ssid) return ESP_ERR_INVALID_ARG;

    // Erst verbinden, dann speichern. Andersherum ueberschriebe eine
    // falsche Angabe den bisher funktionierenden Zugang, und das Geraet
    // kaeme beim naechsten Start nirgends mehr hin.
    if (!verbinden(ssid, pass, "uebergebenes Heimnetz")) {
        ESP_LOGW(TAG, "uebergebenes Netz \"%s\" nicht erreichbar — "
                      "der bisherige Zugang bleibt stehen", ssid);
        return ESP_ERR_NOT_FOUND;
    }
    s_lage = WLAN_LAGE_HEIMNETZ;
    return zugang_speichern(ssid, pass);
}

static void id_bilden(void) {
    uint8_t mac[6] = {0};
    // Die MAC der WLAN-Station, nicht die Basis-MAC: Genau die sieht die
    // Heizung, und genau die steht auch im Router. Das erspart Ratespiele,
    // wenn man den Fuehler dort wiederfinden will.
    if (esp_wifi_get_mac(WIFI_IF_STA, mac) != ESP_OK)
        esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(s_id, sizeof(s_id), "%02x%02x%02x%02x%02x%02x",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

esp_err_t wlan_start(bool am_kabel) {
    s_am_kabel = am_kabel;

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    if (err != ESP_OK) return err;

    s_bits = xEventGroupCreate();
    if (!s_bits) return ESP_ERR_NO_MEM;

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t icfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&icfg));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &ereignis, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, &ereignis, NULL, NULL));

    const esp_timer_create_args_t targs = {
        .callback = &neu_verbinden,
        .name     = "wlan_neu",
    };
    ESP_ERROR_CHECK(esp_timer_create(&targs, &s_neu_timer));

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    // Kein Modem-Sleep: Am Kabel soll der Fuehler gut erreichbar sein, und
    // am Akku ist er nur wenige Sekunden am Stueck wach — dort spart der
    // Tiefschlaf zwischen den Meldungen, nicht das Modem waehrend der
    // Meldung. Abgeschaltet wird der Funk dort mit wlan_stoppen().
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
    ESP_ERROR_CHECK(esp_wifi_start());

    id_bilden();
    ESP_LOGI(TAG, "eigene ID (MAC): %s", s_id);

    // --- Weg 1: Hotspot der Heizung -----------------------------------
    // Der vorgesehene Weg, und deshalb der erste: Die Heizung laesst
    // ihren AP seit dem 10.08.2026 in jeder Betriebsart laufen, im
    // Heimnetz-Betrieb mit versteckter SSID. Er ist also immer da,
    // solange die Heizung Strom hat — und ist sie stromlos, gaebe es
    // ohnehin niemanden, dem der Fuehler etwas melden koennte.
    if (wlan_zum_heizungs_ap()) return ESP_OK;

    // --- Weg 2: von Hand eingetragenes Heimnetz -----------------------
    // Nur der Rueckfall des Notwegs unten: Im Normalbetrieb wird hier nie
    // etwas gespeichert sein, weil der Fuehler das Heimnetz gar nicht
    // kennt und nie hineinwechselt.
    char ssid[WLAN_SSID_MAX] = {0}, pass[WLAN_PASS_MAX] = {0};
    if (zugang_lesen(ssid, sizeof(ssid), pass, sizeof(pass)) == ESP_OK) {
        if (verbinden(ssid, pass, "eingetragenes Heimnetz")) {
            s_lage = WLAN_LAGE_HEIMNETZ;
            return ESP_OK;
        }
        ESP_LOGW(TAG, "Heimnetz \"%s\" nicht erreichbar", ssid);
    }

    // Am Akku endet die Suche hier. Weiterzusuchen hiesse, auf einen
    // Menschen am Terminal zu warten, der nicht da ist — und jede
    // Sekunde davon geht auf die Zelle. Der Fuehler misst und zeigt
    // stattdessen weiter an, was er auch ohne Netz kann, und versucht es
    // beim naechsten Aufwachen erneut.
    if (!am_kabel) {
        ESP_LOGW(TAG, "kein Netz gefunden — es wird ohne Verbindung "
                      "weitergemessen");
        return ESP_ERR_NOT_FOUND;
    }

    // --- Weg 3: warten, und dabei die Konsole anbieten ----------------
    //
    // Entscheidend ist hier das Warten, nicht die Konsole: Der uebliche
    // Ablauf ist, dass jemand an der Heizung das Kopplungsfenster
    // oeffnet, WAEHREND der Fuehler schon laeuft. Wer sich stattdessen
    // in einer blockierenden Eingabeaufforderung festsetzt, verpasst
    // genau diesen Moment — und der Fuehler muesste nach jedem
    // Knopfdruck neu gestartet werden.
    //
    // Also weiter im Takt nach dem Hotspot suchen und die Handeingabe
    // nur als Angebot danebenstellen.
    konsole_bereit();
    schreiben("\r\n"
              "=====================================================\r\n"
              " Raumfuehler: noch kein Netz.\r\n"
              "\r\n"
              " Ich suche weiter nach dem Hotspot der Heizung\r\n"
              " (\"" WLAN_HEIZUNG_SSID "\"). Er laeuft dauerhaft, ist im\r\n"
              " Heimnetz-Betrieb aber versteckt — steht die Heizung\r\n"
              " unter Strom und in Reichweite, finde ich sie von selbst.\r\n"
              "\r\n"
              " Ersatzweise ein Heimnetz von Hand eintragen: ENTER\r\n"
              "=====================================================\r\n");

    while (1) {
        if (wlan_zum_heizungs_ap()) {
            schreiben("\r\nHotspot gefunden — verbunden.\r\n\r\n");
            return ESP_OK;
        }

        // Hat jemand getippt? Das erste Zeichen ist verbraucht, deshalb
        // steht oben ausdruecklich "ENTER" — dann geht nichts verloren.
        uint8_t taste;
        if (usb_serial_jtag_read_bytes(&taste, 1, pdMS_TO_TICKS(5000)) != 1) {
            ESP_LOGI(TAG, "warte auf das Kopplungsfenster an der Heizung ...");
            continue;
        }

        zeile_lesen("\r\nName des WLAN (SSID): ", ssid, sizeof(ssid));
        zeile_lesen("Passwort: ", pass, sizeof(pass));

        if (strlen(pass) < 8) {
            // WPA2 verlangt mindestens acht Zeichen. Ohne diese Pruefung
            // scheitert erst die Verbindung, und der Grund steht nirgends.
            schreiben("\r\nDas Passwort ist zu kurz — WPA2 braucht "
                      "mindestens 8 Zeichen.\r\n");
            continue;
        }
        if (wlan_heimnetz_uebernehmen(ssid, pass) == ESP_OK) {
            schreiben("\r\nVerbunden und gespeichert.\r\n\r\n");
            return ESP_OK;
        }
        schreiben("\r\nVerbindung gescheitert — SSID oder Passwort falsch, "
                  "oder das Netz ist nicht in Reichweite.\r\n"
                  "Ich suche weiter nach dem Hotspot.\r\n");
    }
}

void wlan_stoppen(void) {
    if (!s_bits) return;
    // Erst das Wiederverbinden abstellen, sonst stellt der Ereignis-Handler
    // auf das Trennen hin sofort einen Wecker fuer den naechsten Versuch.
    s_will_verbinden = false;
    if (s_neu_timer) esp_timer_stop(s_neu_timer);
    esp_wifi_disconnect();
    esp_wifi_stop();
    xEventGroupClearBits(s_bits, BIT_VERBUNDEN);
}

bool wlan_warten(uint32_t frist_ms) {
    if (!s_bits) return false;
    return (xEventGroupWaitBits(s_bits, BIT_VERBUNDEN, pdFALSE, pdTRUE,
                                pdMS_TO_TICKS(frist_ms)) & BIT_VERBUNDEN) != 0;
}

bool wlan_verbunden(void) {
    return s_bits && (xEventGroupGetBits(s_bits) & BIT_VERBUNDEN);
}

wlan_lage_t wlan_lage(void)     { return s_lage; }
const char *wlan_ip(void)       { return s_ip; }
const char *wlan_gateway(void)  { return s_gateway; }
const char *wlan_id(void) {
    // Vor wlan_start (kurzes Aufwachen, Bild ohne Funk) steht die ID noch
    // nicht. Die MAC der WLAN-Station liegt aber fest im eFuse — dieselbe,
    // die esp_wifi_get_mac spaeter liefert.
    if (!s_id[0]) {
        uint8_t mac[6];
        if (esp_read_mac(mac, ESP_MAC_WIFI_STA) == ESP_OK)
            snprintf(s_id, sizeof(s_id), "%02x%02x%02x%02x%02x%02x",
                     mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    }
    return s_id;
}
