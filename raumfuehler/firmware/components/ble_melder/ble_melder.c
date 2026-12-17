// BLE-Melder des Raumfuehlers — siehe ble_melder.h.
#include "ble_melder.h"
#include "ble_hci.h"

#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_attr.h"
#include "esp_bt.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "nvs.h"

static const char *TAG = "ble";

#define NVS_BEREICH      "fuehler"
#define NVS_SCHLUESSEL   "ble_key"
#define NVS_RESERVE      "ble_res"
#define RESERVE_SCHRITT  1000u
#define RTC_MAGIE        0x42544831u

// 20 ms ist das kleinste Intervall fuer nicht verbindbares Advertising ab
// Bluetooth 5.0. Lehnt der Controller es ab, wird mit 100 ms (dem Minimum
// davor) und entsprechend laengerer Sendezeit weitergemacht.
#define INTERVALL_SCHNELL  0x0020
#define INTERVALL_LANGSAM  0x00A0
#define DAUER_LANGSAM_MS   1000
#define ANTWORT_FRIST_MS    300

static RTC_DATA_ATTR uint32_t s_magie, s_zaehler, s_reserve;
static RTC_DATA_ATTR uint8_t  s_mac[BTHOME_MAC_LEN];   // Anzeige-Reihenfolge
static RTC_DATA_ATTR bool     s_mac_ok;
static RTC_DATA_ATTR bool     s_langsam;

static SemaphoreHandle_t s_fertig;
static volatile uint16_t s_erwartet;
static uint8_t s_status;
static uint8_t s_rueck[8];
static size_t  s_rueck_len;

// --- HCI ueber VHCI ----------------------------------------------------------
static void sendebereit(void) {}

// Laeuft im Controller-Task: nur das passende "Command Complete" abgreifen.
static int empfangen(uint8_t *daten, uint16_t len) {
    uint16_t op;
    uint8_t st;
    const uint8_t *r;
    size_t rl;
    if (hci_befehl_fertig(daten, len, &op, &st, &r, &rl) && op == s_erwartet) {
        s_status = st;
        s_rueck_len = rl < sizeof(s_rueck) ? rl : sizeof(s_rueck);
        memcpy(s_rueck, r, s_rueck_len);
        xSemaphoreGive(s_fertig);
    }
    return 0;
}

static const esp_vhci_host_callback_t s_vhci = {
    .notify_host_send_available = sendebereit,
    .notify_host_recv = empfangen,
};

static esp_err_t befehl(uint8_t *b, size_t n, uint16_t opcode) {
    if (n == 0) return ESP_ERR_INVALID_ARG;
    xSemaphoreTake(s_fertig, 0);
    s_erwartet = opcode;
    for (int i = 0; !esp_vhci_host_check_send_available(); i++) {
        if (i >= 20) return ESP_ERR_TIMEOUT;
        vTaskDelay(1);
    }
    esp_vhci_host_send_packet(b, (uint16_t)n);
    if (xSemaphoreTake(s_fertig, pdMS_TO_TICKS(ANTWORT_FRIST_MS)) != pdTRUE)
        return ESP_ERR_TIMEOUT;
    return s_status == 0 ? ESP_OK : ESP_FAIL;
}

// --- Schluessel und Zaehler -------------------------------------------------
static esp_err_t schluessel_holen(uint8_t schluessel[BTHOME_SCHLUESSEL_LEN], bool erzeugen) {
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_BEREICH, erzeugen ? NVS_READWRITE : NVS_READONLY, &h);
    if (err != ESP_OK) return err;
    size_t len = BTHOME_SCHLUESSEL_LEN;
    err = nvs_get_blob(h, NVS_SCHLUESSEL, schluessel, &len);
    if (err == ESP_ERR_NVS_NOT_FOUND && erzeugen) {
        esp_fill_random(schluessel, BTHOME_SCHLUESSEL_LEN);   // Funk an: echter Zufall
        err = nvs_set_blob(h, NVS_SCHLUESSEL, schluessel, BTHOME_SCHLUESSEL_LEN);
        if (err == ESP_OK) err = nvs_commit(h);
        if (err == ESP_OK) ESP_LOGI(TAG, "neuer BLE-Schluessel erzeugt");
    } else if (err == ESP_OK && len != BTHOME_SCHLUESSEL_LEN) {
        err = ESP_ERR_INVALID_SIZE;
    }
    nvs_close(h);
    return err;
}

// Liefert den naechsten Zaehler. Scheitert das Fortschreiben der Reserve,
// wird NICHT gesendet: Ein Zaehler, der nach dem naechsten Kaltstart erneut
// vergeben wuerde, liesse die Heizung gueltige Pakete als Wiederholung
// verwerfen.
static esp_err_t zaehler_naechster(uint32_t *z) {
    if (s_magie != RTC_MAGIE) {                // Kaltstart: RTC-Speicher frisch
        uint32_t r = 0;
        nvs_handle_t h;
        if (nvs_open(NVS_BEREICH, NVS_READONLY, &h) == ESP_OK) {
            nvs_get_u32(h, NVS_RESERVE, &r);
            nvs_close(h);
        }
        s_zaehler = r;                         // alles darunter ist schon vergeben
        s_reserve = r;
        s_magie = RTC_MAGIE;
    }
    if (s_zaehler >= s_reserve) {
        const uint32_t neu = s_reserve + RESERVE_SCHRITT;
        nvs_handle_t h;
        esp_err_t err = nvs_open(NVS_BEREICH, NVS_READWRITE, &h);
        if (err != ESP_OK) return err;
        err = nvs_set_u32(h, NVS_RESERVE, neu);
        if (err == ESP_OK) err = nvs_commit(h);
        nvs_close(h);
        if (err != ESP_OK) return err;
        s_reserve = neu;
    }
    *z = s_zaehler++;
    return ESP_OK;
}

// --- Senden -------------------------------------------------------------------
esp_err_t ble_melder_senden(const bthome_werte_t *werte) {
    const int64_t start = esp_timer_get_time();
    if (!s_fertig) s_fertig = xSemaphoreCreateBinary();
    if (!s_fertig) return ESP_ERR_NO_MEM;

    esp_bt_controller_config_t cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    esp_err_t err = esp_bt_controller_init(&cfg);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "BT-Controller laesst sich nicht einrichten: %s", esp_err_to_name(err));
        return err;
    }
    err = esp_bt_controller_enable(ESP_BT_MODE_BLE);
    if (err == ESP_OK) err = esp_vhci_host_register_callback(&s_vhci);

    uint8_t b[HCI_PUFFER_MAX], adv[BTHOME_ADV_MAX], schluessel[BTHOME_SCHLUESSEL_LEN];
    size_t adv_len = 0;
    uint32_t zaehler = 0;
    if (err == ESP_OK) err = befehl(b, hci_reset(b), HCI_OP_RESET);
    if (err == ESP_OK) err = befehl(b, hci_bdaddr_lesen(b), HCI_OP_BDADDR_LESEN);
    if (err == ESP_OK) {
        // Die Adresse kommt wie alle HCI-Werte niederwertiges Byte zuerst.
        if (s_rueck_len < BTHOME_MAC_LEN) err = ESP_ERR_INVALID_RESPONSE;
        else {
            for (int i = 0; i < BTHOME_MAC_LEN; i++) s_mac[i] = s_rueck[BTHOME_MAC_LEN - 1 - i];
            s_mac_ok = true;
        }
    }
    if (err == ESP_OK) err = schluessel_holen(schluessel, true);
    if (err == ESP_OK) err = zaehler_naechster(&zaehler);
    if (err == ESP_OK) {
        adv_len = bthome_adv_bauen(adv, sizeof(adv), s_mac, schluessel, zaehler, werte);
        if (adv_len == 0) err = ESP_ERR_INVALID_ARG;
    }
    memset(schluessel, 0, sizeof(schluessel));

    if (err == ESP_OK) {
        err = befehl(b, hci_adv_parameter(b, s_langsam ? INTERVALL_LANGSAM : INTERVALL_SCHNELL),
                     HCI_OP_ADV_PARAMETER);
        if (err == ESP_FAIL && !s_langsam) {
            ESP_LOGW(TAG, "20-ms-Intervall abgelehnt (Status 0x%02x) — 100 ms", s_status);
            s_langsam = true;
            err = befehl(b, hci_adv_parameter(b, INTERVALL_LANGSAM), HCI_OP_ADV_PARAMETER);
        }
    }
    if (err == ESP_OK) err = befehl(b, hci_adv_daten(b, adv, (uint8_t)adv_len), HCI_OP_ADV_DATEN);
    if (err == ESP_OK) err = befehl(b, hci_adv_ein(b, true), HCI_OP_ADV_EIN);
    if (err == ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(s_langsam ? DAUER_LANGSAM_MS : BLE_MELDER_DAUER_MS));
        befehl(b, hci_adv_ein(b, false), HCI_OP_ADV_EIN);
    }

    esp_bt_controller_disable();
    esp_bt_controller_deinit();

    const long long ms = (esp_timer_get_time() - start) / 1000;
    if (err == ESP_OK)
        ESP_LOGI(TAG, "BLE gesendet: Zaehler %lu, %d Byte, %lld ms", (unsigned long)zaehler,
                 (int)adv_len, ms);
    else
        ESP_LOGW(TAG, "BLE nicht gesendet: %s (nach %lld ms)", esp_err_to_name(err), ms);
    return err;
}

bool ble_melder_anmeldedaten(char *adresse, size_t adr_len, char *schluessel, size_t schl_len) {
    if (!s_mac_ok) return false;
    uint8_t s[BTHOME_SCHLUESSEL_LEN];
    if (schluessel_holen(s, false) != ESP_OK) return false;
    const bool ok = bthome_hex_schreiben(s_mac, BTHOME_MAC_LEN, adresse, adr_len) &&
                    bthome_hex_schreiben(s, BTHOME_SCHLUESSEL_LEN, schluessel, schl_len);
    memset(s, 0, sizeof(s));
    return ok;
}
