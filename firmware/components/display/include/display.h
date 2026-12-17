// =====================================================================
// Display-Treiber fuer das Guition JC4880P443
// (4,3" IPS, 480x800, ST7701 ueber MIPI-DSI, Backlight auf GPIO23).
//
// Bewusst schlank: nur Panel + Backlight, kein Audio/SD/Kamera-BSP.
// =====================================================================
#pragma once

#include "esp_err.h"
#include "esp_lcd_touch.h"
#include "esp_lcd_types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DISPLAY_H_RES   480
#define DISPLAY_V_RES   800

// Panel hochfahren: DSI-PHY-LDO, DSI-Bus, ST7701-Init, Backlight-PWM (aus).
esp_err_t display_init(void);

// Helligkeit 0-100 %. Der Backlight-Pin ist aktiv-low, das erledigt die PWM.
esp_err_t display_backlight_set(int percent);

// Zuletzt gesetzte Helligkeit — zum Wiederherstellen nach einem Dunkelschalten
// auf Zeit, ohne den Wert beim Aufrufer fest einzutragen.
int display_backlight_get(void);

// Panel- und IO-Handle fuer den LVGL-Anschluss (NULL vor display_init).
esp_lcd_panel_handle_t display_panel(void);
esp_lcd_panel_io_handle_t display_io(void);

// Farbbalken aus der DSI-Hardware — Selbsttest fuer Panel und Verkabelung.
esp_err_t display_test_pattern(void);

// Kapazitiven Touch (GT911 am I2C) hochfahren. Liefert das Handle fuer die
// LVGL-Anbindung; NULL, wenn der Controller nicht gefunden wurde.
esp_lcd_touch_handle_t display_touch_init(void);

#ifdef __cplusplus
}
#endif
