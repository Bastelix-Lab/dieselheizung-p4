#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "esp_log.h"
#include "ds3231.h"

static const char *TAG = "ds3231";

// Registerkarte (Datenblatt DS3231, Table 1)
#define REG_SECONDS     0x00        // 0x00-0x06: Zeit/Datum, BCD
#define REG_CONTROL     0x0E
#define REG_STATUS      0x0F
#define REG_TEMP_MSB    0x11        // 0x11/0x12: Temperatur, 10 Bit

#define CTRL_EOSC       0x80        // 1 = Oszillator im Batteriebetrieb AUS
#define CTRL_INTCN      0x04        // 1 = SQW-Pin still (Interrupt statt Rechteck)
#define STAT_OSF        0x80        // 1 = Uhr stand — Zeit ungueltig
#define STAT_EN32KHZ    0x08        // 32-kHz-Ausgang (brauchen wir nicht)

#define TIMEOUT_MS      100

static i2c_master_dev_handle_t s_dev = NULL;

static inline uint8_t bcd2dec(uint8_t b) { return (b >> 4) * 10 + (b & 0x0F); }
static inline uint8_t dec2bcd(uint8_t d) { return ((d / 10) << 4) | (d % 10); }

static esp_err_t reg_read(uint8_t reg, uint8_t *buf, size_t len) {
    if (!s_dev) return ESP_ERR_INVALID_STATE;
    return i2c_master_transmit_receive(s_dev, &reg, 1, buf, len, TIMEOUT_MS);
}

static esp_err_t reg_write(uint8_t reg, const uint8_t *buf, size_t len) {
    if (!s_dev) return ESP_ERR_INVALID_STATE;
    uint8_t tx[8];
    if (len + 1 > sizeof(tx)) return ESP_ERR_INVALID_SIZE;
    tx[0] = reg;
    memcpy(&tx[1], buf, len);
    return i2c_master_transmit(s_dev, tx, len + 1, TIMEOUT_MS);
}

esp_err_t ds3231_init(i2c_master_bus_handle_t bus) {
    if (!bus) return ESP_ERR_INVALID_ARG;
    if (s_dev) return ESP_OK;

    if (i2c_master_probe(bus, DS3231_I2C_ADDR, TIMEOUT_MS) != ESP_OK) {
        ESP_LOGW(TAG, "keine Uhr auf 0x%02X — Zeit kommt nur ueber NTP", DS3231_I2C_ADDR);
        return ESP_ERR_NOT_FOUND;
    }

    // 100 kHz statt der moeglichen 400: Das Modul haengt an Steckkabeln,
    // und schnell muss hier nichts sein.
    const i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = DS3231_I2C_ADDR,
        .scl_speed_hz    = 100000,
    };
    esp_err_t err = i2c_master_bus_add_device(bus, &dev_cfg, &s_dev);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Geraet anlegen: %s", esp_err_to_name(err));
        s_dev = NULL;
        return err;
    }

    // Oszillator laeuft auch auf Batterie (EOSC=0), SQW-Pin still, Alarme aus.
    uint8_t ctrl = CTRL_INTCN;
    if ((err = reg_write(REG_CONTROL, &ctrl, 1)) != ESP_OK) {
        ESP_LOGE(TAG, "Control schreiben: %s", esp_err_to_name(err));
        i2c_master_bus_rm_device(s_dev);
        s_dev = NULL;
        return err;
    }

    // 32-kHz-Ausgang und Alarm-Flags abschalten, dabei nur das
    // Oscillator-Stop-Flag stehen lassen — sonst ginge die Information
    // "Zeit ist ungueltig" verloren. Geloescht wird OSF erst beim Stellen
    // der Uhr. Wichtig: Dass es erhalten bleibt, leistet dieses
    // Read-Modify-Write; das Datenblatt sichert fuer OSF (anders als fuer
    // die Alarm-Flags) NICHT zu, dass eine geschriebene 1 ignoriert wird.
    uint8_t status = 0;
    if (reg_read(REG_STATUS, &status, 1) == ESP_OK) {
        uint8_t neu = status & STAT_OSF;    // BSY ist read-only, nicht zurueckschreiben
        if (neu != status) reg_write(REG_STATUS, &neu, 1);
        if (status & STAT_OSF)
            ESP_LOGW(TAG, "Uhr stand still (Knopfzelle leer oder erstmals bestromt)");
    }

    ESP_LOGI(TAG, "gefunden auf 0x%02X", DS3231_I2C_ADDR);
    return ESP_OK;
}

bool ds3231_present(void) {
    return s_dev != NULL;
}

esp_err_t ds3231_get_time(struct tm *utc) {
    if (!utc) return ESP_ERR_INVALID_ARG;

    uint8_t status = 0;
    esp_err_t err = reg_read(REG_STATUS, &status, 1);
    if (err != ESP_OK) return err;
    if (status & STAT_OSF) return ESP_ERR_INVALID_STATE;

    uint8_t r[7];
    if ((err = reg_read(REG_SECONDS, r, sizeof(r))) != ESP_OK) return err;

    memset(utc, 0, sizeof(*utc));
    utc->tm_sec  = bcd2dec(r[0] & 0x7F);
    utc->tm_min  = bcd2dec(r[1] & 0x7F);

    // Stunde: normalerweise 24-Stunden-Format. Bit 6 zeigt 12-Stunden-Betrieb
    // an — den stellt kein Code von uns ein, aber ein Modul kann vorher an
    // einem Arduino gehangen haben.
    if (r[2] & 0x40) {
        int h = bcd2dec(r[2] & 0x1F) % 12;
        utc->tm_hour = (r[2] & 0x20) ? h + 12 : h;
    } else {
        utc->tm_hour = bcd2dec(r[2] & 0x3F);
    }

    utc->tm_wday = (r[3] & 0x07) - 1;               // Uhr zaehlt 1-7, tm 0-6
    utc->tm_mday = bcd2dec(r[4] & 0x3F);
    utc->tm_mon  = bcd2dec(r[5] & 0x1F) - 1;        // Uhr zaehlt 1-12, tm 0-11

    // Century-Bit (Bit 7 des Monatsregisters) wird bewusst ignoriert. Es ist
    // laut Datenblatt ein UMSCHALT-Bit (kippt beim Ueberlauf 99->00), kein
    // absoluter Jahrhundertzeiger, und sein Zustand nach dem ersten
    // Batterieeinlegen ist undefiniert. Ein Modul, das vorher an einem
    // Arduino hing, lieferte damit sonst 2126 statt 2026 — und das faellt
    // nicht auf, weil der Rest der Zeit stimmt. Das Geraet lebt im
    // 21. Jahrhundert; erst 2100 waere die Annahme falsch.
    utc->tm_year = 100 + bcd2dec(r[6]);
    utc->tm_isdst = 0;

    // Gegen Klemmer auf der Leitung: unmoegliche Werte lieber melden, als
    // die Systemzeit damit zu verstellen.
    if (utc->tm_sec > 59 || utc->tm_min > 59 || utc->tm_hour > 23 ||
        utc->tm_mday < 1 || utc->tm_mday > 31 ||
        utc->tm_mon < 0 || utc->tm_mon > 11 ||
        utc->tm_year < 100 || utc->tm_year > 199) {
        ESP_LOGW(TAG, "unplausible Registerwerte gelesen");
        return ESP_ERR_INVALID_RESPONSE;
    }
    if (utc->tm_wday < 0 || utc->tm_wday > 6) utc->tm_wday = 0;
    return ESP_OK;
}

esp_err_t ds3231_set_time(const struct tm *utc) {
    if (!utc) return ESP_ERR_INVALID_ARG;

    // Passend zum Lesen: Century-Bit bleibt 0, Jahre 2000-2099.
    int jahr = utc->tm_year - 100;                  // tm_year zaehlt ab 1900
    if (jahr < 0 || jahr > 99) return ESP_ERR_INVALID_ARG;

    const uint8_t r[7] = {
        dec2bcd(utc->tm_sec),
        dec2bcd(utc->tm_min),
        dec2bcd(utc->tm_hour),                      // Bit 6 = 0 -> 24-Stunden
        (uint8_t)(utc->tm_wday + 1),
        dec2bcd(utc->tm_mday),
        dec2bcd(utc->tm_mon + 1),
        dec2bcd((uint8_t)jahr),
    };
    esp_err_t err = reg_write(REG_SECONDS, r, sizeof(r));
    if (err != ESP_OK) return err;

    // Jetzt darf das Oscillator-Stop-Flag weg: die Zeit stimmt wieder.
    uint8_t status = 0;
    if (reg_read(REG_STATUS, &status, 1) == ESP_OK && (status & STAT_OSF)) {
        uint8_t neu = status & ~STAT_OSF;
        reg_write(REG_STATUS, &neu, 1);
    }
    return ESP_OK;
}

esp_err_t ds3231_read_temperature(float *grad_c) {
    if (!grad_c) return ESP_ERR_INVALID_ARG;

    uint8_t r[2];
    esp_err_t err = reg_read(REG_TEMP_MSB, r, sizeof(r));
    if (err != ESP_OK) return err;

    *grad_c = (float)(int8_t)r[0] + (float)(r[1] >> 6) * 0.25f;
    return ESP_OK;
}
