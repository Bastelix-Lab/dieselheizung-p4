// Board-Anbindung, siehe hardware.h. Anschluesse stehen in boards/*.overlay.
#include "hardware.h"

#include <errno.h>
#include <string.h>
#include <zephyr/device.h>
#include <zephyr/drivers/adc.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/drivers/spi.h>
#include <zephyr/drivers/watchdog.h>
#include <zephyr/kernel.h>
#include <zephyr/pm/device.h>
#include <zephyr/sys/crc.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

#define NUTZER DT_PATH(zephyr_user)

static const struct gpio_dt_spec s_vcc  = GPIO_DT_SPEC_GET(NUTZER, vcc_gpios);
static const struct gpio_dt_spec s_cs   = GPIO_DT_SPEC_GET(NUTZER, epd_cs_gpios);
static const struct gpio_dt_spec s_dc   = GPIO_DT_SPEC_GET(NUTZER, epd_dc_gpios);
static const struct gpio_dt_spec s_rst  = GPIO_DT_SPEC_GET(NUTZER, epd_rst_gpios);
static const struct gpio_dt_spec s_busy = GPIO_DT_SPEC_GET(NUTZER, epd_busy_gpios);
static const struct device *const s_i2c = DEVICE_DT_GET(DT_NODELABEL(i2c0));
static const struct device *const s_spi = DEVICE_DT_GET(DT_NODELABEL(spi2));
static const struct device *const s_wdt = DEVICE_DT_GET(DT_ALIAS(watchdog0));
static const struct adc_dt_spec s_adc = ADC_DT_SPEC_GET(NUTZER);
static int s_wdt_kanal = -1;

// --- Strom -------------------------------------------------------------------
// P0.13 schaltet beim nice!nano v2 und den SuperMini-Boards den 3,3-V-Regler
// der VCC-Leiste. Zwischen zwei Messungen haengen HAT und SHT40 dann an nichts;
// ihr Ruhestrom faellt ganz weg. Das E-Paper behaelt sein Bild ohne Strom.
static bool s_vcc_an;

static void vcc_an(void) {
    if (s_vcc_an) return;
    gpio_pin_set_dt(&s_vcc, 1);
    s_vcc_an = true;
    k_msleep(20);                       // Regler, Kondensatoren des HAT, SHT40 (1 ms)
}

static void vcc_aus(void) {
    if (!IS_ENABLED(CONFIG_RAUM_VCC_ABSCHALTEN)) return;
    gpio_pin_set_dt(&s_vcc, 0);
    s_vcc_an = false;
}

static int bus_wecken(const struct device *d) {
    const int err = pm_device_action_run(d, PM_DEVICE_ACTION_RESUME);
    return err == -EALREADY ? 0 : err;
}

static void bus_schlafen(const struct device *d) {
    (void)pm_device_action_run(d, PM_DEVICE_ACTION_SUSPEND);
}

// Ruhelage der Panel-Leitungen. Ohne VCC hochohmig, sonst speiste der nRF das
// HAT ueber dessen Eingaenge. Mit VCC auf festem Pegel, wie beim C3.
static void panel_ruhe(void) {
    if (IS_ENABLED(CONFIG_RAUM_VCC_ABSCHALTEN)) {
        gpio_pin_configure_dt(&s_cs, GPIO_DISCONNECTED);
        gpio_pin_configure_dt(&s_dc, GPIO_DISCONNECTED);
        gpio_pin_configure_dt(&s_rst, GPIO_DISCONNECTED);
        gpio_pin_configure_dt(&s_busy, GPIO_DISCONNECTED);
    } else {
        gpio_pin_configure_dt(&s_cs, GPIO_OUTPUT_HIGH);
        gpio_pin_configure_dt(&s_dc, GPIO_OUTPUT_LOW);
        gpio_pin_configure_dt(&s_rst, GPIO_OUTPUT_HIGH);
        gpio_pin_configure_dt(&s_busy, GPIO_DISCONNECTED);   // wird vor Gebrauch gesetzt
    }
}

// --- SHT40 -------------------------------------------------------------------
#define SHT_ADRESSE  0x44
#define SHT_MESSEN   0xFD               // hohe Genauigkeit, hoechstens 8,3 ms

static int sht_lesen(int16_t *temp_cC, uint16_t *feuchte_cP) {
    const uint8_t k = SHT_MESSEN;
    uint8_t d[6];
    int err = i2c_write(s_i2c, &k, 1, SHT_ADRESSE);
    if (err) return err;
    k_msleep(10);
    err = i2c_read(s_i2c, d, sizeof(d), SHT_ADRESSE);
    if (err) return err;
    if (crc8(d, 2, 0x31, 0xFF, false) != d[2] || crc8(d + 3, 2, 0x31, 0xFF, false) != d[5]) return -EIO;

    const int32_t rt = (d[0] << 8) | d[1], rh = (d[3] << 8) | d[4];
    *temp_cC = (int16_t)(-4500 + (17500 * rt + 32767) / 65535);
    *feuchte_cP = (uint16_t)CLAMP(-600 + (12500 * rh + 32767) / 65535, 0, 10000);
    return 0;
}

int hw_messen(int16_t *temp_cC, uint16_t *feuchte_cP) {
    vcc_an();
    int err = bus_wecken(s_i2c);
    for (int i = 0; i < 3 && !err; i++) {
        err = sht_lesen(temp_cC, feuchte_cP);
        if (!err) break;
        k_msleep(5);
        if (i < 2) err = 0;             // noch ein Versuch
    }
    bus_schlafen(s_i2c);
    vcc_aus();
    return err;
}

// --- Akku --------------------------------------------------------------------
#define USB_AB_MV  4400                 // eine LiPo-Zelle kommt nicht darueber

bool hw_akku(uint16_t *mV) {
    int16_t roh = 0;
    struct adc_sequence folge = { .buffer = &roh, .buffer_size = sizeof(roh) };
    if (adc_sequence_init_dt(&s_adc, &folge) || adc_read_dt(&s_adc, &folge)) return false;
    int32_t wert = MAX(roh, 0);
    if (adc_raw_to_millivolts_dt(&s_adc, &wert)) return false;
    wert *= 5;                          // VDDHDIV5
    if (wert < 1500 || wert > USB_AB_MV) return false;
    *mV = (uint16_t)wert;
    return true;
}

// --- E-Paper -----------------------------------------------------------------
// Waveshare 2,13" HAT V4 (SSD1680). Ablauf und Werte stammen aus dem Treiber
// des C3-Fuehlers (raumfuehler/firmware/components/epaper), der auf diesem Panel
// laeuft. Der SSD1680-Treiber von Zephyr wartet endlos auf BUSY und kennt den
// Tiefschlaf des Panels nicht, deshalb nicht der.
#define BUSY_FRIST_MS    15000
#define VOLLBILD_ALLE    30             // so viele stille Teilaufbauten am Stueck
#define PANEL_PAUSE_MS   (10 * 60 * 1000)

static const struct spi_config s_spi_cfg __maybe_unused = {
    .frequency = 4000000,
    .operation = SPI_OP_MODE_MASTER | SPI_WORD_SET(8) | SPI_TRANSFER_MSB,
};
static zeichenflaeche_t s_gezeigt;      // steht gerade auf dem Papier
static bool     s_gezeigt_gueltig;
static uint16_t s_seit_vollbild;
static int64_t  s_panel_pause_bis;
static int      s_spi_fehler;
static int64_t  s_busy_ms;              // nur Diagnose: so lange lag BUSY hoch

#ifdef CONFIG_RAUM_SPI_SOFT
// Nur Diagnose: SPI Modus 0 von Hand, um den SPI-Baustein auszuschliessen.
static const struct gpio_dt_spec s_clk = GPIO_DT_SPEC_GET(NUTZER, epd_clk_gpios);
static const struct gpio_dt_spec s_din = GPIO_DT_SPEC_GET(NUTZER, epd_din_gpios);

static void soft_senden(const uint8_t *d, size_t n) {
    for (size_t i = 0; i < n; i++) {
        for (int bit = 7; bit >= 0; bit--) {
            gpio_pin_set_dt(&s_din, (d[i] >> bit) & 1);
            k_busy_wait(1);
            gpio_pin_set_dt(&s_clk, 1);
            k_busy_wait(1);
            gpio_pin_set_dt(&s_clk, 0);
        }
    }
}
#endif

static void schreiben(const uint8_t *daten, size_t laenge, bool kommando) {
    gpio_pin_set_dt(&s_dc, kommando ? 0 : 1);
    gpio_pin_set_dt(&s_cs, 0);
#ifdef CONFIG_RAUM_SPI_SOFT
    soft_senden(daten, laenge);
    const int err = 0;
#else
    const struct spi_buf b = { .buf = (void *)daten, .len = laenge };
    const struct spi_buf_set satz = { .buffers = &b, .count = 1 };
    const int err = spi_write(s_spi, &s_spi_cfg, &satz);
#endif
    gpio_pin_set_dt(&s_cs, 1);
    if (err) s_spi_fehler = err;
}

static void kommando(uint8_t k) { schreiben(&k, 1, true); }
static void daten1(uint8_t d) { schreiben(&d, 1, false); }

static int warten(void) {               // BUSY ist hoch, solange das Panel arbeitet
    const int64_t start = k_uptime_get(), bis = start + BUSY_FRIST_MS;
    while (gpio_pin_get_dt(&s_busy) > 0) {
        if (k_uptime_get() > bis) return -ETIMEDOUT;
        k_msleep(10);
    }
    if (IS_ENABLED(CONFIG_RAUM_DIAGNOSE)) s_busy_ms += k_uptime_get() - start;
    k_msleep(10);
    return s_spi_fehler;
}

// Nur Diagnose: Liegt BUSY auf festem Pegel, oder haengt die Leitung offen?
static void busy_pruefen(const char *wann) {
    gpio_pin_configure_dt(&s_busy, GPIO_INPUT | GPIO_PULL_UP);
    k_busy_wait(1000);
    const int mit_hoch = gpio_pin_get_dt(&s_busy);
    gpio_pin_configure_dt(&s_busy, GPIO_INPUT | GPIO_PULL_DOWN);
    k_busy_wait(1000);
    const int mit_tief = gpio_pin_get_dt(&s_busy);
    gpio_pin_configure_dt(&s_busy, GPIO_INPUT);
    printk("Display: BUSY %s, mit Pull-up %d, mit Pull-down %d: %s\n", wann, mit_hoch, mit_tief,
           mit_hoch && !mit_tief ? "offen" : mit_hoch ? "getrieben high" : "getrieben low");
}

static void fenster_setzen(void) {
    kommando(0x44); daten1(0x00); daten1((ZF_HOEHE - 1) >> 3);
    kommando(0x45); daten1(0x00); daten1(0x00); daten1((ZF_BREITE - 1) & 0xFF); daten1((ZF_BREITE - 1) >> 8);
    kommando(0x4E); daten1(0x00);
    kommando(0x4F); daten1(0x00); daten1(0x00);
}

static void geometrie_setzen(void) {
    kommando(0x01); daten1((ZF_BREITE - 1) & 0xFF); daten1((ZF_BREITE - 1) >> 8); daten1(0x00);
    kommando(0x11); daten1(0x03);
    fenster_setzen();
}

static int panel_starten(void) {
    s_spi_fehler = 0;
    gpio_pin_set_dt(&s_rst, 1); k_msleep(20);
    gpio_pin_set_dt(&s_rst, 0); k_msleep(5);
    gpio_pin_set_dt(&s_rst, 1); k_msleep(20);
    if (IS_ENABLED(CONFIG_RAUM_DIAGNOSE)) busy_pruefen("nach Reset");
    int err = warten();
    if (err) return err;
    kommando(0x12);
    err = warten();
    if (err) return err;
    geometrie_setzen();
    kommando(0x3C); daten1(0x05);
    kommando(0x21); daten1(0x00); daten1(0x80);
    kommando(0x18); daten1(0x80);
    return warten();
}

static int aufbauen(uint8_t art) {
    kommando(0x22); daten1(art);
    kommando(0x20);
    if (!IS_ENABLED(CONFIG_RAUM_DIAGNOSE)) return warten();
    busy_pruefen("im Aufbau");
    const int64_t vorher = s_busy_ms;
    const int err = warten();
    if (!err && s_busy_ms == vorher) k_msleep(4000);   // BUSY nie gesehen: Zeit lassen
    return err;
}

static int voll_zeigen(const uint8_t *punkte) {
    fenster_setzen();
    kommando(0x24); schreiben(punkte, ZF_BYTES, false);
    fenster_setzen();
    kommando(0x26); schreiben(punkte, ZF_BYTES, false);
    return aufbauen(0xF7);
}

// Kurzer Reset und neue Einstellungen gehoeren laut Waveshare-Vorlage zum
// Teilaufbau; ohne ihn zieht jeder Aufbau einen dunklen Rand mit.
static int teilweise_zeigen(const uint8_t *alt, const uint8_t *neu) {
    kommando(0x26); schreiben(alt, ZF_BYTES, false);
    gpio_pin_set_dt(&s_rst, 0); k_msleep(2);
    gpio_pin_set_dt(&s_rst, 1);
    kommando(0x3C); daten1(0x80);
    geometrie_setzen();
    kommando(0x24); schreiben(neu, ZF_BYTES, false);
    return aufbauen(0xFF);
}

// Nach dem Einschalten einmal schwarz und einmal weiss, gegen Reste alter Bilder.
static int reinigen(void) {
    static uint8_t flaeche[ZF_BYTES];
    memset(flaeche, 0x00, sizeof(flaeche));
    const int err = voll_zeigen(flaeche);
    if (err) return err;
    memset(flaeche, 0xFF, sizeof(flaeche));
    return voll_zeigen(flaeche);
}

int hw_zeigen(const zeichenflaeche_t *bild) {
    if (s_gezeigt_gueltig && memcmp(&s_gezeigt, bild, sizeof(*bild)) == 0) return 0;
    if (k_uptime_get() < s_panel_pause_bis) return -EAGAIN;

    vcc_an();
    gpio_pin_configure_dt(&s_cs, GPIO_OUTPUT_HIGH);
    gpio_pin_configure_dt(&s_dc, GPIO_OUTPUT_LOW);
    gpio_pin_configure_dt(&s_rst, GPIO_OUTPUT_HIGH);
    // Ohne Pull, wie beim C3 und bei Waveshare: Der Pegelwandler des HAT
    // (TXS0108E) haelt High nur ueber schwache Pull-ups, ein Pull-down drueckt
    // es knapp an die Schaltschwelle des nRF.
    gpio_pin_configure_dt(&s_busy, GPIO_INPUT);
    s_busy_ms = 0;
    const int64_t beginn = IS_ENABLED(CONFIG_RAUM_DIAGNOSE) ? k_uptime_get() : 0;

#ifdef CONFIG_RAUM_SPI_SOFT
    gpio_pin_configure_dt(&s_clk, GPIO_OUTPUT_LOW);
    gpio_pin_configure_dt(&s_din, GPIO_OUTPUT_LOW);
    int err = 0;
#else
    int err = bus_wecken(s_spi);
#endif
    if (!err) err = panel_starten();
    if (!err) {
        if (s_gezeigt_gueltig && s_seit_vollbild < VOLLBILD_ALLE) {
            err = teilweise_zeigen(s_gezeigt.punkte, bild->punkte);
            s_seit_vollbild++;
        } else {
            if (!s_gezeigt_gueltig) err = reinigen();
            if (!err) err = voll_zeigen(bild->punkte);
            s_seit_vollbild = 0;
        }
    }
    s_gezeigt_gueltig = !err;
    if (!err) {
        s_gezeigt = *bild;
        kommando(0x10); daten1(0x01);   // Tiefschlaf des Panels, rund 1 uA
        k_msleep(100);
    } else {
        s_panel_pause_bis = k_uptime_get() + PANEL_PAUSE_MS;
    }
    bus_schlafen(s_spi);
    panel_ruhe();
    vcc_aus();
    // Ein Vollbild haelt BUSY rund 2 bis 3 s hoch. 0 ms: Das Panel hat nicht reagiert.
    if (IS_ENABLED(CONFIG_RAUM_DIAGNOSE)) {
        printk("Display: %s, BUSY hoch %lld ms von %lld ms, SPI %d, Fehler %d\n",
               s_seit_vollbild ? "Teilbild" : "Vollbild", s_busy_ms, k_uptime_get() - beginn,
               s_spi_fehler, err);
    }
    return err;
}

// --- Watchdog und Start ------------------------------------------------------
void hw_lebt(void) {
    if (s_wdt_kanal >= 0) wdt_feed(s_wdt, s_wdt_kanal);
}

int hw_start(void) {
    if (device_is_ready(s_wdt)) {
        const struct wdt_timeout_cfg cfg = {
            .window = { .min = 0, .max = 180000 }, .flags = WDT_FLAG_RESET_SOC,
        };
        s_wdt_kanal = wdt_install_timeout(s_wdt, &cfg);
        if (s_wdt_kanal >= 0 && wdt_setup(s_wdt, WDT_OPT_PAUSE_HALTED_BY_DBG)) s_wdt_kanal = -1;
    }
    if (!gpio_is_ready_dt(&s_vcc) || !gpio_is_ready_dt(&s_cs) || !gpio_is_ready_dt(&s_rst)) return -ENODEV;
    gpio_pin_configure_dt(&s_vcc, GPIO_OUTPUT_ACTIVE);
    s_vcc_an = true;
    bus_schlafen(s_i2c);
    bus_schlafen(s_spi);
    panel_ruhe();
    vcc_aus();
    return adc_is_ready_dt(&s_adc) ? adc_channel_setup_dt(&s_adc) : -ENODEV;
}
