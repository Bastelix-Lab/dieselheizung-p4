#include "hx711.h"
#include "scale_core.h"
#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp8266/gpio_struct.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define DATA_GPIO GPIO_NUM_4
#define CLOCK_GPIO GPIO_NUM_5

esp_err_t tw_hx711_init(void) {
    // Set output latch LOW before switching its direction. Never auto-zero.
    gpio_set_level(CLOCK_GPIO, 0);
    gpio_config_t clock = {.pin_bit_mask = UINT64_C(1) << CLOCK_GPIO,
        .mode = GPIO_MODE_OUTPUT, .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE, .intr_type = GPIO_INTR_DISABLE};
    gpio_config_t data = {.pin_bit_mask = UINT64_C(1) << DATA_GPIO,
        .mode = GPIO_MODE_INPUT, .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE, .intr_type = GPIO_INTR_DISABLE};
    esp_err_t err = gpio_config(&clock);
    if (err == ESP_OK) err = gpio_config(&data);
    return err;
}
bool tw_hx711_ready(void) { return gpio_get_level(DATA_GPIO) == 0; }
static inline __attribute__((always_inline)) void wait_one_us(void) {
    uint32_t start, now;
    __asm__ __volatile__("rsr %0, ccount" : "=a"(start));
    do {
        __asm__ __volatile__("rsr %0, ccount" : "=a"(now));
    } while ((uint32_t)(now - start) < CONFIG_ESP8266_DEFAULT_CPU_FREQ_MHZ);
}
static uint32_t IRAM_ATTR clock_read(bool *valid) {
    uint32_t bits = 0;
    // The SDK GPIO helpers live in flash. Keep the whole pulse train in IRAM,
    // use direct register writes and an inlined cycle delay. The SDK's
    // ets_delay_us resolves to flash on v3.4, so must not be used here.
    // A scheduler critical section
    // bounds ordinary interrupts; a rare long NMI is detected by cycle count
    // and invalidates the reading instead of accepting a shifted ADC word.
    // 25 pulses select channel A / gain128 for the following conversion.
    *valid = true;
    taskENTER_CRITICAL();
    for (unsigned i = 0; i < 25; ++i) {
        uint32_t start, end;
        __asm__ __volatile__("rsr %0, ccount" : "=a"(start));
        GPIO.out_w1ts = 1U << CLOCK_GPIO;
        wait_one_us();
        if (i < 24) bits = (bits << 1) | ((GPIO.in >> DATA_GPIO) & 1U);
        GPIO.out_w1tc = 1U << CLOCK_GPIO;
        __asm__ __volatile__("rsr %0, ccount" : "=a"(end));
        if ((uint32_t)(end - start) > CONFIG_ESP8266_DEFAULT_CPU_FREQ_MHZ * 50U) *valid = false;
        wait_one_us();
    }
    if (!(GPIO.in & (1U << DATA_GPIO))) *valid = false;
    taskEXIT_CRITICAL();
    return bits;
}
bool tw_hx711_read(int32_t *raw) {
    if (!raw || !tw_hx711_ready()) return false;
    bool valid;
    uint32_t bits = clock_read(&valid);
    if (!valid) return false; // Disconnected/stuck-low data is not 0 kg.
    *raw = tw_decode24(bits);
    return true;
}
