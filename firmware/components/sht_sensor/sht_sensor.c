#include <stddef.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "sht_sensor.h"

static const char *TAG = "sht";

// --- Kommandos ---------------------------------------------------------
// SHT3x: 16 Bit. Einzelmessung, hohe Wiederholgenauigkeit, ohne Clock
// Stretching (der Sensor haelt sonst SCL fest — das wuerde den Bus fuer
// Touch und Uhr blockieren).
#define SHT3X_CMD_MESSEN_MSB   0x24
#define SHT3X_CMD_MESSEN_LSB   0x00
#define SHT3X_MESSDAUER_MS     20      // Datenblatt: max. 15 ms

// SHT4x: 8 Bit. 0xFD = hohe Praezision.
#define SHT4X_CMD_MESSEN       0xFD
#define SHT4X_MESSDAUER_MS     12      // Datenblatt: max. 8,3 ms

#define TIMEOUT_MS             100

static i2c_master_dev_handle_t s_dev = NULL;
static sht_typ_t               s_typ = SHT_TYP_KEINER;

// CRC-8 nach Sensirion: Polynom 0x31 (x^8+x^5+x^4+1), Startwert 0xFF,
// kein Abschluss-XOR. Sichert je zwei Datenbytes.
static uint8_t crc8(const uint8_t *daten, size_t len) {
    uint8_t crc = 0xFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= daten[i];
        for (int bit = 0; bit < 8; bit++)
            crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x31) : (uint8_t)(crc << 1);
    }
    return crc;
}

// Kommando senden, warten, 6 Byte holen und beide CRCs pruefen.
// roh[0] = Temperatur, roh[1] = Feuchte (jeweils 16 Bit).
static esp_err_t messung_holen(sht_typ_t typ, uint16_t roh[2]) {
    if (!s_dev) return ESP_ERR_INVALID_STATE;

    esp_err_t err;
    if (typ == SHT_TYP_SHT3X) {
        const uint8_t cmd[2] = { SHT3X_CMD_MESSEN_MSB, SHT3X_CMD_MESSEN_LSB };
        err = i2c_master_transmit(s_dev, cmd, sizeof(cmd), TIMEOUT_MS);
    } else {
        const uint8_t cmd = SHT4X_CMD_MESSEN;
        err = i2c_master_transmit(s_dev, &cmd, 1, TIMEOUT_MS);
    }
    if (err != ESP_OK) return err;

    // Getrennte Transaktion statt transmit_receive: der Sensor quittiert
    // waehrend der Wandlung nicht, ein sofortiges Lesen liefe ins Leere.
    vTaskDelay(pdMS_TO_TICKS(typ == SHT_TYP_SHT3X ? SHT3X_MESSDAUER_MS
                                                  : SHT4X_MESSDAUER_MS));

    uint8_t rx[6];
    err = i2c_master_receive(s_dev, rx, sizeof(rx), TIMEOUT_MS);
    if (err != ESP_OK) return err;

    if (crc8(&rx[0], 2) != rx[2] || crc8(&rx[3], 2) != rx[5]) {
        ESP_LOGW(TAG, "Pruefsumme passt nicht — Messwert verworfen");
        return ESP_ERR_INVALID_CRC;
    }

    roh[0] = (uint16_t)((rx[0] << 8) | rx[1]);
    roh[1] = (uint16_t)((rx[3] << 8) | rx[4]);
    return ESP_OK;
}

static void geraet_anlegen(i2c_master_bus_handle_t bus, uint8_t addr) {
    // 100 kHz wie beim Uhrenmodul: der Fuehler haengt an Steckkabeln, und
    // schnell muss hier nichts sein.
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address  = addr,
        .scl_speed_hz    = 100000,
    };
    if (i2c_master_bus_add_device(bus, &cfg, &s_dev) != ESP_OK) s_dev = NULL;
}

esp_err_t sht_sensor_init(i2c_master_bus_handle_t bus) {
    if (!bus) return ESP_ERR_INVALID_ARG;
    if (s_dev) return ESP_OK;

    const uint8_t adressen[] = { SHT_I2C_ADDR_A, SHT_I2C_ADDR_B };
    for (size_t i = 0; i < sizeof(adressen); i++) {
        if (i2c_master_probe(bus, adressen[i], TIMEOUT_MS) != ESP_OK) continue;

        geraet_anlegen(bus, adressen[i]);
        if (!s_dev) {
            ESP_LOGE(TAG, "Geraet auf 0x%02X nicht anlegbar", adressen[i]);
            return ESP_FAIL;
        }

        // Welche Familie? Der Messversuch entscheidet: nur wer das Kommando
        // versteht, liefert eine Antwort mit gueltiger Pruefsumme. Erst
        // SHT3x, das ist der haeufigere Fall im Bastelbestand.
        uint16_t roh[2];
        const sht_typ_t kandidaten[] = { SHT_TYP_SHT3X, SHT_TYP_SHT4X };
        for (size_t k = 0; k < sizeof(kandidaten) / sizeof(kandidaten[0]); k++) {
            if (messung_holen(kandidaten[k], roh) == ESP_OK) {
                s_typ = kandidaten[k];
                ESP_LOGI(TAG, "%s auf 0x%02X erkannt",
                         sht_sensor_typ_name(), adressen[i]);
                return ESP_OK;
            }
            vTaskDelay(pdMS_TO_TICKS(10));   // dem Sensor Zeit zum Aufraeumen
        }

        ESP_LOGW(TAG, "0x%02X antwortet, aber weder wie ein SHT3x noch wie ein "
                      "SHT4x — vermutlich ein anderer Baustein", adressen[i]);
        i2c_master_bus_rm_device(s_dev);
        s_dev = NULL;
    }

    s_typ = SHT_TYP_KEINER;
    ESP_LOGI(TAG, "kein Fuehler auf 0x%02X/0x%02X — Raumtemperatur nur von aussen",
             SHT_I2C_ADDR_A, SHT_I2C_ADDR_B);
    return ESP_ERR_NOT_FOUND;
}

sht_typ_t sht_sensor_typ(void) { return s_typ; }

const char *sht_sensor_typ_name(void) {
    switch (s_typ) {
        case SHT_TYP_SHT3X: return "SHT3x";
        case SHT_TYP_SHT4X: return "SHT4x";
        default:            return "keiner";
    }
}

esp_err_t sht_sensor_messen(float *grad_c, float *feuchte_prozent) {
    if (s_typ == SHT_TYP_KEINER) return ESP_ERR_INVALID_STATE;

    uint16_t roh[2];
    esp_err_t err = messung_holen(s_typ, roh);
    if (err != ESP_OK) return err;

    // Temperatur ist bei beiden Familien gleich skaliert.
    if (grad_c) *grad_c = -45.0f + 175.0f * (float)roh[0] / 65535.0f;

    if (feuchte_prozent) {
        float rh = (s_typ == SHT_TYP_SHT3X)
                     ? 100.0f * (float)roh[1] / 65535.0f
                     : -6.0f + 125.0f * (float)roh[1] / 65535.0f;
        // Die SHT4x-Formel darf rechnerisch knapp unter 0 und ueber 100
        // laufen; das Datenblatt schreibt das Begrenzen ausdruecklich vor.
        if (rh < 0.0f)   rh = 0.0f;
        if (rh > 100.0f) rh = 100.0f;
        *feuchte_prozent = rh;
    }
    return ESP_OK;
}

void sht_sensor_vergessen(void) {
    if (s_dev) {
        i2c_master_bus_rm_device(s_dev);
        s_dev = NULL;
    }
    s_typ = SHT_TYP_KEINER;
}
