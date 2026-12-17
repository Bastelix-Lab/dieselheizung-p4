#include "scale_config.h"
#include "hx711.h"
#include "transport.h"
#include "web.h"
#include "scale_mqtt.h"
#include "wifi_manager.h"
#include "ota.h"
#include <stdio.h>
#include <string.h>
#include "esp_event.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "nvs_flash.h"
#include "tcpip_adapter.h"
#include "freertos/task.h"
#include "lwip/inet.h"

static const char *TAG = "tankwaage";

void app_main(void) {
    const esp_err_t nvs = nvs_flash_init();
    // A calibration/configuration error must never trigger a silent erase.
    if (nvs != ESP_OK) { ESP_LOGE(TAG, "NVS failure %d; not erased", nvs); return; }
    const esp_err_t config = tw_config_init();
    if (config != ESP_OK) { ESP_LOGE(TAG, "Configuration failure %d; no automatic reset", config); return; }
    tw_measure_init();
    ESP_ERROR_CHECK(tw_hx711_init());
    tw_wifi_start();
    ESP_ERROR_CHECK(tw_web_start());
    if (xTaskCreate(tw_sender_task, "tank_sender", 4096, NULL, 3, NULL) != pdPASS) {
        ESP_LOGE(TAG, "Not enough memory for sender; no measurements transmitted");
    }
    int64_t last_adc = esp_timer_get_time(), last_mqtt_check = 0;
    for (;;) {
        tw_ota_poll();
        const int64_t now = esp_timer_get_time();
        if (now-last_mqtt_check >= INT64_C(1000000)) { tw_wifi_poll(); tw_mqtt_start_if_enabled(); last_mqtt_check=now; }
        if (tw_hx711_ready()) {
            int32_t raw;
            if (tw_hx711_read(&raw)) { tw_measure_push(raw, now); last_adc = now; }
            else tw_measure_fault();
        } else if (now - last_adc > TW_SAMPLE_MAX_AGE_US) tw_measure_fault();
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}
