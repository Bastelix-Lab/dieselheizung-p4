#include "esp_log.h"
#include "board_i2c.h"

static const char *TAG = "i2c";
static i2c_master_bus_handle_t s_bus = NULL;

i2c_master_bus_handle_t board_i2c_bus(void) {
    if (s_bus) return s_bus;

    const i2c_master_bus_config_t cfg = {
        .i2c_port          = I2C_NUM_0,
        .sda_io_num        = BOARD_I2C_SDA_PIN,
        .scl_io_num        = BOARD_I2C_SCL_PIN,
        .clk_source        = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        // Das Board hat eigene Pull-ups fuer den Touch; die internen sind nur
        // die Rueckfallebene, falls einmal nichts anderes am Bus haengt.
        .flags.enable_internal_pullup = true,
    };
    if (i2c_new_master_bus(&cfg, &s_bus) != ESP_OK) {
        ESP_LOGE(TAG, "Bus anlegen fehlgeschlagen (SDA=%d, SCL=%d)",
                 BOARD_I2C_SDA_PIN, BOARD_I2C_SCL_PIN);
        s_bus = NULL;
        return NULL;
    }
    ESP_LOGI(TAG, "Bus bereit (SDA=%d, SCL=%d)", BOARD_I2C_SDA_PIN, BOARD_I2C_SCL_PIN);
    return s_bus;
}
