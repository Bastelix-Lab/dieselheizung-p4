#include <stddef.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "sht_sensor.h"

static const char *TAG = "sht";

// --- Kommandos ---------------------------------------------------------
// SHT3x: 16 Bit. Einzelmessung, hohe Wiederholgenauigkeit, ohne Clock
// Stretching (der Sensor haelt sonst SCL fest, bis der Wert fertig ist —
// ein haengender Sensor legte damit den ganzen Bus lahm).
#define SHT3X_CMD_MESSEN_MSB   0x24
#define SHT3X_CMD_MESSEN_LSB   0x00
#define SHT3X_MESSDAUER_MS     20      // Datenblatt: max. 15 ms

// SHT4x: 8 Bit. 0xFD = hohe Praezision.
#define SHT4X_CMD_MESSEN       0xFD
#define SHT4X_MESSDAUER_MS     12      // Datenblatt: max. 8,3 ms

#define TIMEOUT_MS             100

// Antwortet der Sensor nach der Wartezeit noch nicht (NACK, weil er noch
// wandelt), wird so oft im Abstand von NACHLESEN_MS erneut gelesen.
#define NACHLESEN_MAX          3
#define NACHLESEN_MS           3

static i2c_master_dev_handle_t s_dev = NULL;

// Wartet MINDESTENS ms Millisekunden.
//
// vTaskDelay(pdMS_TO_TICKS(ms)) taugt dafuer nicht: Es rundet auf ganze
// Ticks ab und wartet dann nur bis zur naechsten Tickgrenze. Beim Fuehler
// laeuft FreeRTOS mit 100 Hz — aus "12 ms" wurde ein einziger Tick, und der
// endet irgendwo zwischen 0 und 10 ms. Der SHT4x braucht bis zu 8,3 ms.
// Nach dem Tiefschlaf laeuft der Start immer gleich ab, die Tickgrenze lag
// deshalb jedes Mal gleich ungluecklich: Beim kurzen Aufwachen scheiterte
// JEDE Messung (lange unbemerkt — weder BLE-Paket noch "Aenderung
// melden" kamen dann zustande). In der Heizung (1000 Hz) fiel das nie auf.
//
// Ganze Ticks werden verschlafen, der Rest aktiv abgewartet. Unter 10 ms
// bei 20 mA kosten weniger als ein einziges zusaetzliches Aufwachen.
static void warten_mindestens_ms(uint32_t ms) {
    const int64_t ende = esp_timer_get_time() + (int64_t)ms * 1000;
    for (;;) {
        const int64_t rest = ende - esp_timer_get_time();
        if (rest <= 0) return;
        // vTaskDelay(1) kehrt spaetestens nach einem Tick zurueck, kann also
        // nicht ueber das Ende hinausschiessen, solange mehr als ein Tick
        // uebrig ist.
        if (rest > (int64_t)portTICK_PERIOD_MS * 1000) vTaskDelay(1);
        else esp_rom_delay_us((uint32_t)rest);
    }
}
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
    warten_mindestens_ms(typ == SHT_TYP_SHT3X ? SHT3X_MESSDAUER_MS
                                              : SHT4X_MESSDAUER_MS);

    // Ein NACK heisst "noch nicht fertig" (oder: falsche Familie, dann
    // bleibt es dabei). Ein paar Millisekunden Nachlesen kosten nichts und
    // fangen einen Sensor ab, der am Rand seines Datenblatts arbeitet.
    uint8_t rx[6];
    err = i2c_master_receive(s_dev, rx, sizeof(rx), TIMEOUT_MS);
    for (int i = 0; err != ESP_OK && i < NACHLESEN_MAX; i++) {
        warten_mindestens_ms(NACHLESEN_MS);
        err = i2c_master_receive(s_dev, rx, sizeof(rx), TIMEOUT_MS);
    }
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
        // versteht, liefert eine Antwort mit gueltiger Pruefsumme. Hier erst
        // SHT4x — anders als in der Heizung ist das der verbaute Typ, und
        // ein Fehlversuch kostet beim Aufwachen aus dem Schlaf ~30 ms.
        uint16_t roh[2];
        const sht_typ_t kandidaten[] = { SHT_TYP_SHT4X, SHT_TYP_SHT3X };
        for (size_t k = 0; k < sizeof(kandidaten) / sizeof(kandidaten[0]); k++) {
            if (messung_holen(kandidaten[k], roh) == ESP_OK) {
                s_typ = kandidaten[k];
                ESP_LOGI(TAG, "%s auf 0x%02X erkannt",
                         sht_sensor_typ_name(), adressen[i]);
                return ESP_OK;
            }
            warten_mindestens_ms(10);        // dem Sensor Zeit zum Aufraeumen
        }

        ESP_LOGW(TAG, "0x%02X antwortet, aber weder wie ein SHT3x noch wie ein "
                      "SHT4x — vermutlich ein anderer Baustein", adressen[i]);
        i2c_master_bus_rm_device(s_dev);
        s_dev = NULL;
    }

    s_typ = SHT_TYP_KEINER;
    ESP_LOGE(TAG, "kein Fuehler auf 0x%02X/0x%02X — Verdrahtung pruefen (SDA, SCL, 3V3, GND)",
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
