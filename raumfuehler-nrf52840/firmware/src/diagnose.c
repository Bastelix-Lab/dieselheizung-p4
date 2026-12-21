// Nur im Diagnoseabbild: Wer den USB-Port mit 1200 Baud oeffnet, schickt das
// Board in den UF2-Bootloader. Dann muss niemand RST zweimal an GND tippen.
#include <hal/nrf_power.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/reboot.h>

#define UF2_MAGIC 0x57                  // Adafruit-Bootloader: DFU_MAGIC_UF2_RESET

static void bootloader_wache(void *a, void *b, void *c) {
    ARG_UNUSED(a); ARG_UNUSED(b); ARG_UNUSED(c);
    const struct device *const usb = DEVICE_DT_GET(DT_CHOSEN(zephyr_console));
    k_msleep(300);                      // nach den Startmeldungen
    // REGOUT0 legt die GPIO-Spannung fest, wenn der Chip an VDDH haengt. VOUT 7 = 1,8 V, 5 = 3,3 V.
    printk("Diagnose: REGOUT0 0x%08x (VOUT %u), Hauptregler %s\n", (unsigned)NRF_UICR->REGOUT0,
           (unsigned)(NRF_UICR->REGOUT0 & UICR_REGOUT0_VOUT_Msk),
           nrf_power_mainregstatus_get(NRF_POWER) == NRF_POWER_MAINREGSTATUS_HIGH ? "VDDH" : "VDD");
    for (;;) {
        uint32_t baud = 0;
        if (device_is_ready(usb) && !uart_line_ctrl_get(usb, UART_LINE_CTRL_BAUD_RATE, &baud) &&
            baud == 1200) {
            printk("Diagnose: 1200 Baud, starte in den Bootloader\n");
            k_msleep(100);
            nrf_power_gpregret_set(NRF_POWER, 0, UF2_MAGIC);
            sys_reboot(SYS_REBOOT_COLD);
        }
        k_msleep(200);
    }
}

K_THREAD_DEFINE(diagnose_wache, 768, bootloader_wache, NULL, NULL, NULL,
                K_LOWEST_APPLICATION_THREAD_PRIO, 0, 500);

#if CONFIG_RAUM_LEITUNGSTEST
// Haelt die Leitungen zum Display auf festen Pegeln, zum Nachmessen am HAT.
#define NUTZER DT_PATH(zephyr_user)
static const struct gpio_dt_spec s_leitung[] = {
    GPIO_DT_SPEC_GET(NUTZER, epd_clk_gpios), GPIO_DT_SPEC_GET(NUTZER, epd_din_gpios),
    GPIO_DT_SPEC_GET(NUTZER, epd_cs_gpios),  GPIO_DT_SPEC_GET(NUTZER, epd_dc_gpios),
    GPIO_DT_SPEC_GET(NUTZER, epd_rst_gpios),
};
static const char *const s_name[] = { "CLK (022)", "DIN (008)", "CS (006)", "DC (011)", "RST (104)" };
static const struct gpio_dt_spec s_vcc_pin = GPIO_DT_SPEC_GET(NUTZER, vcc_gpios);
static const struct gpio_dt_spec s_busy_pin = GPIO_DT_SPEC_GET(NUTZER, epd_busy_gpios);

// Muster 4: jeder Pin am Stiftsockel einmal mit Pull-up, einmal mit Pull-down.
static void pins_absuchen(void) {
    static const struct { uint8_t port, pin; } kopf[] = {
        {0, 2}, {0, 6}, {0, 8}, {0, 11}, {0, 17}, {0, 20}, {0, 22}, {0, 24}, {0, 29}, {0, 31},
        {1, 0}, {1, 4}, {1, 6}, {1, 11}, {1, 13}, {1, 15},
    };
    const struct device *const port[] = { DEVICE_DT_GET(DT_NODELABEL(gpio0)), DEVICE_DT_GET(DT_NODELABEL(gpio1)) };
    printk("Pinsuche:");
    for (size_t i = 0; i < ARRAY_SIZE(kopf); i++) {
        const struct device *d = port[kopf[i].port];
        gpio_pin_configure(d, kopf[i].pin, GPIO_INPUT | GPIO_PULL_UP);
        k_busy_wait(2000);
        const int hoch = gpio_pin_get_raw(d, kopf[i].pin);
        gpio_pin_configure(d, kopf[i].pin, GPIO_INPUT | GPIO_PULL_DOWN);
        k_busy_wait(2000);
        const int tief = gpio_pin_get_raw(d, kopf[i].pin);
        gpio_pin_configure(d, kopf[i].pin, GPIO_DISCONNECTED);
        printk(" %u%02u=%s", kopf[i].port, kopf[i].pin, hoch && !tief ? "offen" : hoch ? "HIGH" : "LOW");
    }
    printk("\n");
}

void diagnose_leitungstest(void) {
    static const uint8_t muster1[] = { 1, 0, 1, 0, 1 };
    gpio_pin_configure_dt(&s_vcc_pin, GPIO_OUTPUT_ACTIVE);
    if (CONFIG_RAUM_LEITUNGSTEST == 4) {
        for (;;) { k_msleep(3000); pins_absuchen(); }
    }
    if (CONFIG_RAUM_LEITUNGSTEST == 5) {  // Ersatzpads 006, 008, 031, 029 auf 3,3 V
        const struct device *const p0 = DEVICE_DT_GET(DT_NODELABEL(gpio0));
        static const uint8_t ersatz[] = { 6, 8, 31, 29 };
        for (size_t i = 0; i < ARRAY_SIZE(ersatz); i++) {
            gpio_pin_configure(p0, ersatz[i], GPIO_INPUT | GPIO_OUTPUT_HIGH);
        }
        for (;;) {
            k_msleep(3000);
            printk("Leitungstest Muster 5:");
            for (size_t i = 0; i < ARRAY_SIZE(ersatz); i++) {
                printk(" 0%02u 3,3 V (liest %d)", ersatz[i], gpio_pin_get_raw(p0, ersatz[i]));
            }
            printk("\n");
        }
    }
    gpio_pin_configure_dt(&s_busy_pin, GPIO_INPUT);
    for (size_t i = 0; i < ARRAY_SIZE(s_leitung); i++) {
        const int pegel = CONFIG_RAUM_LEITUNGSTEST == 1 ? muster1[i] : CONFIG_RAUM_LEITUNGSTEST == 2 ? !muster1[i] : 1;
        gpio_pin_configure_dt(&s_leitung[i], GPIO_INPUT | (pegel ? GPIO_OUTPUT_ACTIVE : GPIO_OUTPUT_INACTIVE));
    }
    for (;;) {
        k_msleep(3000);
        printk("Leitungstest Muster %d:", CONFIG_RAUM_LEITUNGSTEST);
        for (size_t i = 0; i < ARRAY_SIZE(s_leitung); i++) {
            const int pegel = CONFIG_RAUM_LEITUNGSTEST == 1 ? muster1[i] : CONFIG_RAUM_LEITUNGSTEST == 2 ? !muster1[i] : 1;
            printk(" %s %s (liest %d)", s_name[i], pegel ? "3,3 V" : "0 V", gpio_pin_get_dt(&s_leitung[i]));
        }
        printk(", BUSY liest %d\n", gpio_pin_get_dt(&s_busy_pin));
    }
}
#endif
