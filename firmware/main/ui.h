// LVGL-Oberflaeche auf dem 4,3"-Panel. Zeigt denselben Zustand wie die
// Webseite und nutzt dieselben Kommandos (controller_post_cmd).
#pragma once

#include "esp_err.h"
#include <stdint.h>

// LVGL starten und die Oberflaeche aufbauen. Erst nach display_init()
// aufrufen. Die Werte aktualisiert ein LVGL-Timer selbsttaetig.
esp_err_t ui_start(void);

// Zaehlt fertig ausgefuehrte 500-ms-LVGL-Ticks. Atomarer Snapshot ohne
// LVGL-Sperre, damit die OTA-Probe auch einen haengenden Render-Task erkennt.
uint32_t ui_fortschritt(void);
