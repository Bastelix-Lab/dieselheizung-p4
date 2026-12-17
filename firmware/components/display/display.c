// =====================================================================
// Display-Treiber fuer das Guition JC4880P443:
// 4,3" IPS 480x800, ST7701 ueber MIPI-DSI (2 Lanes), Touch GT911.
//
// Achtung: Das Board ist NICHT baugleich mit dem Waveshare
// ESP32-P4-WIFI6-Touch-LCD-4.3 — Reset-Pin, Backlight-Pin, vertikales
// Timing, Pixeltakt und die Gamma-Register weichen ab. Parameter aus der
// Python-Paneldefinition des ESPHome-Projekts (JC4880P443, MIT-Lizenz;
// hier Registerwerte und Timings uebernommen, kein ESPHome-Laufzeitcode):
// esphome/components/mipi_dsi/models/guition.py
// Referenz: ESPHome 9f62cf924338addcb1f677e58c41720d135216b2 (11.07.2026).
// Copyright (c) 2019 ESPHome. MIT-Hinweis: docs/licenses/ESPHome-MIT.txt.
// Herkunft und Abgleich: docs/ESPHome-HERKUNFT.md im Projektstamm.
//
// Der Panel-Init laeuft bewusst ohne die Komponente esp_lcd_st7701:
// deren panel_init liest die Panel-ID (Kommando 0x04) zurueck. Dieses
// Panel antwortet darauf nicht, und die DSI-HAL pollt das Read-FIFO ohne
// Timeout — der Boot bleibt dort stehen (reproduziert mit Treiber 1.1.3
// und 2.0.2 auf ESP-IDF 5.4 und 5.5).
// =====================================================================
#include "display.h"

#include "board_i2c.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_check.h"
#include "esp_lcd_touch_gt911.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_ldo_regulator.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "disp";

// --- Board-Pins (Guition JC4880P443) ---
#define DISP_BACKLIGHT_PIN      23
#define DISP_RST_PIN            5
// I2C (Touch) liegt auf dem gemeinsamen Board-Bus, siehe components/board_i2c

// --- MIPI-DSI ---
#define DISP_DSI_LANES          2
#define DISP_DSI_LANE_MBPS      500
#define DISP_DPI_CLK_MHZ        34
#define DISP_PHY_LDO_CHAN       3       // LDO_VO3 versorgt VDD_MIPI_DPHY
#define DISP_PHY_LDO_MV         2500

// --- Backlight-PWM ---
#define DISP_LEDC_TIMER         LEDC_TIMER_1
#define DISP_LEDC_CHANNEL       LEDC_CHANNEL_1
#define DISP_LEDC_DUTY_MAX      1023    // 10 bit

// --- ST7701-Kommandos ---
#define ST7701_CMD_BKxSEL       0xFF    // Command2-Bank waehlen
#define LCD_CMD_MADCTL          0x36
#define LCD_CMD_COLMOD          0x3A
#define LCD_CMD_SLPOUT          0x11
#define LCD_CMD_DISPON          0x29
#define COLMOD_RGB565           0x55
#define MADCTL_RGB              0x00

static esp_lcd_panel_handle_t s_panel = NULL;
static esp_lcd_panel_io_handle_t s_io = NULL;
static esp_lcd_dsi_bus_handle_t s_dsi_bus = NULL;

typedef struct {
    int cmd;
    const void *data;
    size_t data_bytes;
    unsigned delay_ms;
} lcd_cmd_t;

// Init-Sequenz des JC4880P443-Panels.
static const lcd_cmd_t s_init_cmds[] = {
    {0xFF, (uint8_t[]){0x77, 0x01, 0x00, 0x00, 0x13}, 5, 0},
    {0xEF, (uint8_t[]){0x08}, 1, 0},
    {0xFF, (uint8_t[]){0x77, 0x01, 0x00, 0x00, 0x10}, 5, 0},
    {0xC0, (uint8_t[]){0x63, 0x00}, 2, 0},
    {0xC1, (uint8_t[]){0x0D, 0x02}, 2, 0},
    {0xC2, (uint8_t[]){0x10, 0x08}, 2, 0},
    {0xCC, (uint8_t[]){0x10}, 1, 0},
    {0xB0, (uint8_t[]){0x80, 0x09, 0x53, 0x0C, 0xD0, 0x07, 0x0C, 0x09, 0x09, 0x28, 0x06, 0xD4, 0x13, 0x69, 0x2B, 0x71}, 16, 0},
    {0xB1, (uint8_t[]){0x80, 0x94, 0x5A, 0x10, 0xD3, 0x06, 0x0A, 0x08, 0x08, 0x25, 0x03, 0xD3, 0x12, 0x66, 0x6A, 0x0D}, 16, 0},
    {0xFF, (uint8_t[]){0x77, 0x01, 0x00, 0x00, 0x11}, 5, 0},
    {0xB0, (uint8_t[]){0x5D}, 1, 0},
    {0xB1, (uint8_t[]){0x58}, 1, 0},
    {0xB2, (uint8_t[]){0x87}, 1, 0},
    {0xB3, (uint8_t[]){0x80}, 1, 0},
    {0xB5, (uint8_t[]){0x4E}, 1, 0},
    {0xB7, (uint8_t[]){0x85}, 1, 0},
    {0xB8, (uint8_t[]){0x21}, 1, 0},
    {0xB9, (uint8_t[]){0x10, 0x1F}, 2, 0},
    {0xBB, (uint8_t[]){0x03}, 1, 0},
    {0xBC, (uint8_t[]){0x00}, 1, 0},
    {0xC1, (uint8_t[]){0x78}, 1, 0},
    {0xC2, (uint8_t[]){0x78}, 1, 0},
    {0xD0, (uint8_t[]){0x88}, 1, 0},
    {0xE0, (uint8_t[]){0x00, 0x3A, 0x02}, 3, 0},
    {0xE1, (uint8_t[]){0x04, 0xA0, 0x00, 0xA0, 0x05, 0xA0, 0x00, 0xA0, 0x00, 0x40, 0x40}, 11, 0},
    {0xE2, (uint8_t[]){0x30, 0x00, 0x40, 0x40, 0x32, 0xA0, 0x00, 0xA0, 0x00, 0xA0, 0x00, 0xA0, 0x00}, 13, 0},
    {0xE3, (uint8_t[]){0x00, 0x00, 0x33, 0x33}, 4, 0},
    {0xE4, (uint8_t[]){0x44, 0x44}, 2, 0},
    {0xE5, (uint8_t[]){0x09, 0x2E, 0xA0, 0xA0, 0x0B, 0x30, 0xA0, 0xA0, 0x05, 0x2A, 0xA0, 0xA0, 0x07, 0x2C, 0xA0, 0xA0}, 16, 0},
    {0xE6, (uint8_t[]){0x00, 0x00, 0x33, 0x33}, 4, 0},
    {0xE7, (uint8_t[]){0x44, 0x44}, 2, 0},
    {0xE8, (uint8_t[]){0x08, 0x2D, 0xA0, 0xA0, 0x0A, 0x2F, 0xA0, 0xA0, 0x04, 0x29, 0xA0, 0xA0, 0x06, 0x2B, 0xA0, 0xA0}, 16, 0},
    {0xEB, (uint8_t[]){0x00, 0x00, 0x4E, 0x4E, 0x00, 0x00, 0x00}, 7, 0},
    {0xEC, (uint8_t[]){0x08, 0x01}, 2, 0},
    {0xED, (uint8_t[]){0xB0, 0x2B, 0x98, 0xA4, 0x56, 0x7F, 0xFF, 0xFF, 0xFF, 0xFF, 0xF7, 0x65, 0x4A, 0x89, 0xB2, 0x0B}, 16, 0},
    {0xEF, (uint8_t[]){0x08, 0x08, 0x08, 0x45, 0x3F, 0x54}, 6, 0},
    {0xFF, (uint8_t[]){0x77, 0x01, 0x00, 0x00, 0x00}, 5, 0},
    // Zurueck auf Bank 0: Farbformat, Ausleserichtung, dann aufwecken.
    {LCD_CMD_MADCTL, (uint8_t[]){MADCTL_RGB}, 1, 0},
    {LCD_CMD_COLMOD, (uint8_t[]){COLMOD_RGB565}, 1, 0},
    {LCD_CMD_SLPOUT, NULL, 0, 120},
    {LCD_CMD_DISPON, NULL, 0, 20},
};

// Backlight auf GPIO23. Die PWM invertiert den Ausgang nicht — bei diesem
// Board ist der Pin aktiv-high.
static esp_err_t backlight_init(void) {
    const ledc_timer_config_t timer = {
        .speed_mode      = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num       = DISP_LEDC_TIMER,
        .freq_hz         = 5000,
        .clk_cfg         = LEDC_AUTO_CLK,
    };
    const ledc_channel_config_t channel = {
        .gpio_num   = DISP_BACKLIGHT_PIN,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel    = DISP_LEDC_CHANNEL,
        .intr_type  = LEDC_INTR_DISABLE,
        .timer_sel  = DISP_LEDC_TIMER,
        .duty       = 0,
        .hpoint     = 0,
    };
    gpio_reset_pin(DISP_BACKLIGHT_PIN);
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer), TAG, "LEDC-Timer");
    ESP_RETURN_ON_ERROR(ledc_channel_config(&channel), TAG, "LEDC-Kanal");
    return ESP_OK;
}

// Zuletzt gesetzte Helligkeit. Gebraucht wird sie, um sie voruebergehend
// wegnehmen und danach wiederherstellen zu koennen, ohne den Wert an der
// aufrufenden Stelle fest einzutragen — sonst stuende dort eine 80, die
// falsch wird, sobald die Helligkeit woanders verstellt wird.
static int s_backlight_pct;

esp_err_t display_backlight_set(int percent) {
    if (percent < 0)   percent = 0;
    if (percent > 100) percent = 100;

    uint32_t duty = (DISP_LEDC_DUTY_MAX * percent) / 100;
    ESP_RETURN_ON_ERROR(ledc_set_duty(LEDC_LOW_SPEED_MODE, DISP_LEDC_CHANNEL, duty),
                        TAG, "Duty setzen");
    const esp_err_t err = ledc_update_duty(LEDC_LOW_SPEED_MODE, DISP_LEDC_CHANNEL);
    if (err == ESP_OK) s_backlight_pct = percent;
    return err;
}

int display_backlight_get(void) {
    return s_backlight_pct;
}

esp_lcd_panel_handle_t display_panel(void) {
    return s_panel;
}

esp_lcd_panel_io_handle_t display_io(void) {
    return s_io;
}

esp_lcd_touch_handle_t display_touch_init(void) {
    esp_lcd_touch_handle_t touch = NULL;

    // Bus gehoert dem Board, nicht dem Display — die RTC haengt am selben.
    i2c_master_bus_handle_t i2c_bus = board_i2c_bus();
    if (!i2c_bus) {
        ESP_LOGE(TAG, "I2C-Bus fuer Touch nicht verfuegbar");
        return NULL;
    }

    // GT911 meldet sich je nach Board auf 0x5D oder 0x14.
    esp_lcd_panel_io_i2c_config_t io_cfg = ESP_LCD_TOUCH_IO_I2C_GT911_CONFIG();
    if (i2c_master_probe(i2c_bus, ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS, 100) != ESP_OK) {
        if (i2c_master_probe(i2c_bus, ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS_BACKUP, 100) != ESP_OK) {
            ESP_LOGE(TAG, "GT911 nicht gefunden (weder 0x%02X noch 0x%02X)",
                     ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS,
                     ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS_BACKUP);
            return NULL;
        }
        io_cfg.dev_addr = ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS_BACKUP;
    }
    ESP_LOGI(TAG, "GT911 gefunden auf 0x%02X", (unsigned)io_cfg.dev_addr);

    esp_lcd_panel_io_handle_t tp_io = NULL;
    if (esp_lcd_new_panel_io_i2c(i2c_bus, &io_cfg, &tp_io) != ESP_OK) {
        ESP_LOGE(TAG, "Touch-IO fehlgeschlagen");
        return NULL;
    }

    // Koordinaten im Panel-System (hochkant); die Drehung ins Querformat
    // macht der LVGL-Port anhand der Display-Rotation.
    const esp_lcd_touch_config_t tp_cfg = {
        .x_max        = DISPLAY_H_RES,
        .y_max        = DISPLAY_V_RES,
        .rst_gpio_num = GPIO_NUM_NC,
        .int_gpio_num = GPIO_NUM_NC,
    };
    if (esp_lcd_touch_new_i2c_gt911(tp_io, &tp_cfg, &touch) != ESP_OK) {
        ESP_LOGE(TAG, "GT911-Init fehlgeschlagen");
        return NULL;
    }
    return touch;
}

esp_err_t display_test_pattern(void) {
    ESP_RETURN_ON_FALSE(s_panel, ESP_ERR_INVALID_STATE, TAG, "Panel nicht initialisiert");
    return esp_lcd_dpi_panel_set_pattern(s_panel, MIPI_DSI_PATTERN_BAR_VERTICAL);
}

// Hardware-Reset des Panels ueber GPIO5 (aktiv-low).
static esp_err_t panel_reset(void) {
    gpio_reset_pin(DISP_RST_PIN);
    gpio_config_t rst_cfg = {
        .mode         = GPIO_MODE_OUTPUT,
        .pin_bit_mask = 1ULL << DISP_RST_PIN,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&rst_cfg), TAG, "Reset-GPIO");

    gpio_set_level(DISP_RST_PIN, 1);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(DISP_RST_PIN, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(DISP_RST_PIN, 1);
    vTaskDelay(pdMS_TO_TICKS(120));
    return ESP_OK;
}

static esp_err_t panel_send_init_cmds(void) {
    for (size_t i = 0; i < sizeof(s_init_cmds) / sizeof(s_init_cmds[0]); i++) {
        ESP_RETURN_ON_ERROR(esp_lcd_panel_io_tx_param(s_io, s_init_cmds[i].cmd,
                                                      s_init_cmds[i].data,
                                                      s_init_cmds[i].data_bytes),
                            TAG, "Init-Kommando %02X", s_init_cmds[i].cmd);
        if (s_init_cmds[i].delay_ms)
            vTaskDelay(pdMS_TO_TICKS(s_init_cmds[i].delay_ms));
    }
    ESP_LOGI(TAG, "Init-Sequenz gesendet (%d Kommandos)",
             (int)(sizeof(s_init_cmds) / sizeof(s_init_cmds[0])));
    return ESP_OK;
}

esp_err_t display_init(void) {
    esp_err_t ret = ESP_OK;     // von ESP_GOTO_ON_ERROR gesetzt

    ESP_RETURN_ON_ERROR(backlight_init(), TAG, "Backlight-Init");

    // MIPI-DSI-PHY mit Strom versorgen (interner LDO), sonst bleibt der
    // DSI-Block im Zustand "No Power".
    static esp_ldo_channel_handle_t phy_pwr = NULL;
    esp_ldo_channel_config_t ldo_cfg = {
        .chan_id    = DISP_PHY_LDO_CHAN,
        .voltage_mv = DISP_PHY_LDO_MV,
    };
    ESP_RETURN_ON_ERROR(esp_ldo_acquire_channel(&ldo_cfg, &phy_pwr), TAG, "DSI-PHY-LDO");
    ESP_RETURN_ON_ERROR(panel_reset(), TAG, "Panel-Reset");

    esp_lcd_dsi_bus_config_t bus_cfg = {
        .bus_id             = 0,
        .num_data_lanes     = DISP_DSI_LANES,
        .phy_clk_src        = MIPI_DSI_PHY_CLK_SRC_DEFAULT,
        .lane_bit_rate_mbps = DISP_DSI_LANE_MBPS,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_dsi_bus(&bus_cfg, &s_dsi_bus), TAG, "DSI-Bus");

    // Kommandos/Parameter laufen ueber die DBI-Schnittstelle des DSI-Busses.
    esp_lcd_dbi_io_config_t dbi_cfg = {
        .virtual_channel = 0,
        .lcd_cmd_bits    = 8,
        .lcd_param_bits  = 8,
    };
    ESP_GOTO_ON_ERROR(esp_lcd_new_panel_io_dbi(s_dsi_bus, &dbi_cfg, &s_io),
                      err, TAG, "DBI-IO");

    esp_lcd_dpi_panel_config_t dpi_cfg = {
        .dpi_clk_src        = MIPI_DSI_DPI_CLK_SRC_DEFAULT,
        .dpi_clock_freq_mhz = DISP_DPI_CLK_MHZ,
        .virtual_channel    = 0,
        .pixel_format       = LCD_COLOR_PIXEL_FORMAT_RGB565,
        .num_fbs            = 1,
        .video_timing = {
            .h_size            = DISPLAY_H_RES,
            .v_size            = DISPLAY_V_RES,
            .hsync_back_porch  = 42,
            .hsync_pulse_width = 12,
            .hsync_front_porch = 42,
            .vsync_back_porch  = 8,
            .vsync_pulse_width = 2,
            .vsync_front_porch = 166,
        },
        .flags.use_dma2d = true,
    };
    ESP_GOTO_ON_ERROR(esp_lcd_new_panel_dpi(s_dsi_bus, &dpi_cfg, &s_panel),
                      err, TAG, "DPI-Panel");
    ESP_GOTO_ON_ERROR(panel_send_init_cmds(), err, TAG, "Panel-Init-Sequenz");
    ESP_GOTO_ON_ERROR(esp_lcd_panel_init(s_panel), err, TAG, "Panel-Init");

    ESP_LOGI(TAG, "Panel bereit: %dx%d, RGB565, %d Lanes @ %d Mbps, PCLK %d MHz",
             DISPLAY_H_RES, DISPLAY_V_RES, DISP_DSI_LANES, DISP_DSI_LANE_MBPS,
             DISP_DPI_CLK_MHZ);
    return ESP_OK;

err:
    if (s_panel)   { esp_lcd_panel_del(s_panel);      s_panel = NULL; }
    if (s_io)      { esp_lcd_panel_io_del(s_io);      s_io = NULL; }
    if (s_dsi_bus) { esp_lcd_del_dsi_bus(s_dsi_bus);  s_dsi_bus = NULL; }
    return ret;
}
