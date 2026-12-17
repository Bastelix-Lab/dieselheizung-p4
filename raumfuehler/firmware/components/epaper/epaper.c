#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "epaper.h"
#include "pins.h"

static const char *TAG = "epaper";

// 10 MHz. Der SSD1680 vertraegt laut Datenblatt 20, aber die acht Adern
// vom Steckverbinder sind ungeschirmt und liegen nebeneinander — die
// Haelfte kostet nichts (das ganze Bild sind 4 kB) und erspart die
// Fehlersuche nach einzelnen gekippten Bits.
#define SPI_TAKT_HZ    (10 * 1000 * 1000)

// Wie lange auf BUSY gewartet wird. Die Vorlage von Waveshare wartet
// endlos; auf einem Geraet am Akku ist genau das der schlimmste Fall —
// ein abgezogenes oder haengendes Display haelt den Rechner dann fuer
// immer wach und leert die Zelle, ohne dass irgendwo etwas steht. Ein
// voller Aufbau dauert rund 2 s, 15 s sind also reichlich Luft.
#define BUSY_FRIST_MS   15000

static spi_device_handle_t s_spi;
static bool     s_bereit;
static bool     s_grundbild;      // liegt im Panel ein Bild fuer Teilaufbauten?

// Der Zaehler muss den Tiefschlaf ueberleben. Stuende er nach jedem
// Aufwachen wieder auf 0, kaeme es im Akkubetrieb nie zu einem vollen
// Aufbau — denn 30 Aufbauten in einer einzigen Wachphase gibt es dort
// nicht. Die Schatten der Teilaufbauten wuerden sich dann ohne Ende
// sammeln, bis das Bild grau ist.
static RTC_DATA_ATTR uint16_t s_seit_vollbild;

// ---------------------------------------------------------------------
// Draht-Ebene
// ---------------------------------------------------------------------
static void schreiben(const uint8_t *daten, size_t laenge, bool ist_kommando) {
    gpio_set_level(PIN_EPD_DC, ist_kommando ? 0 : 1);

    spi_transaction_t t = {
        .length    = laenge * 8,
        .tx_buffer = daten,
    };
    ESP_ERROR_CHECK(spi_device_polling_transmit(s_spi, &t));
}

static void kommando(uint8_t k) { schreiben(&k, 1, true); }

static void daten1(uint8_t d) { schreiben(&d, 1, false); }

// BUSY liegt HOCH, solange das Panel arbeitet.
static esp_err_t warten(void) {
    const int64_t bis = esp_timer_get_time() + (int64_t)BUSY_FRIST_MS * 1000;

    while (gpio_get_level(PIN_EPD_BUSY)) {
        if (esp_timer_get_time() > bis) {
            ESP_LOGE(TAG, "BUSY (GPIO%d) bleibt nach %d ms hoch — Kabel lose, "
                          "oder das Panel haengt nicht an 3V3?",
                     PIN_EPD_BUSY, BUSY_FRIST_MS);
            return ESP_ERR_TIMEOUT;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    vTaskDelay(pdMS_TO_TICKS(10));   // Nachlauf, wie in der Vorlage
    return ESP_OK;
}

static void hart_zuruecksetzen(void) {
    gpio_set_level(PIN_EPD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(PIN_EPD_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(5));
    gpio_set_level(PIN_EPD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(20));
}

// ---------------------------------------------------------------------
// Panel
// ---------------------------------------------------------------------
// Das Panel steht hochkant: 122 Pixel breit (X, in Bytes adressiert),
// 250 Zeilen hoch (Y). Die Drehung ins Querformat passiert in zeichnen.c
// — hier gilt durchgehend die Sicht des Panels.
static void fenster_setzen(void) {
    kommando(0x44);                       // RAM-Bereich X (in Bytes)
    daten1(0x00);
    daten1((ZF_HOEHE - 1) >> 3);

    kommando(0x45);                       // RAM-Bereich Y
    daten1(0x00);
    daten1(0x00);
    daten1((ZF_BREITE - 1) & 0xFF);
    daten1(((ZF_BREITE - 1) >> 8) & 0xFF);

    kommando(0x4E);                       // Schreibmarke X
    daten1(0x00);
    kommando(0x4F);                       // Schreibmarke Y
    daten1(0x00);
    daten1(0x00);
}

static esp_err_t panel_starten(void) {
    hart_zuruecksetzen();

    if (warten() != ESP_OK) return ESP_ERR_TIMEOUT;
    kommando(0x12);                       // Reset per Software
    if (warten() != ESP_OK) return ESP_ERR_TIMEOUT;

    kommando(0x01);                       // Zahl der Gate-Leitungen: 250
    daten1((ZF_BREITE - 1) & 0xFF);
    daten1(((ZF_BREITE - 1) >> 8) & 0xFF);
    daten1(0x00);

    kommando(0x11);                       // Schreibrichtung: X und Y aufwaerts
    daten1(0x03);

    fenster_setzen();

    kommando(0x3C);                       // Rand
    daten1(0x05);

    kommando(0x21);                       // Anzeigesteuerung
    daten1(0x00);
    daten1(0x80);

    kommando(0x18);                       // eingebauten Temperaturfuehler nutzen
    daten1(0x80);                         // — er waehlt die Wellenform mit aus

    return warten();
}

// Beide Bildspeicher beschreiben: 0x24 ist das neue Bild, 0x26 das alte.
// Ein Teilaufbau rechnet aus dem Unterschied beider, deshalb muessen sie
// nach einem vollen Aufbau denselben Inhalt haben. Sonst arbeitet der
// erste Teilaufbau gegen ein Bild, das nie auf dem Panel stand, und
// hinterlaesst Schatten von etwas, das niemand gesehen hat.
static void bild_senden(const zeichenflaeche_t *zf, bool auch_altes) {
    kommando(0x24);
    schreiben(zf->punkte, sizeof(zf->punkte), false);

    if (auch_altes) {
        kommando(0x26);
        schreiben(zf->punkte, sizeof(zf->punkte), false);
    }
}

static esp_err_t aufbauen(uint8_t art) {
    kommando(0x22);
    daten1(art);
    kommando(0x20);
    return warten();
}

// ---------------------------------------------------------------------
// Nach aussen
// ---------------------------------------------------------------------
esp_err_t epaper_start(const zeichenflaeche_t *grundbild) {
    // Zuerst das Festhalten aus dem letzten Schlaf loesen — sonst bleiben
    // CS und RST eingefroren, und der SPI-Treiber redet gegen ein Bein,
    // das sich nicht mehr ruehrt. Das ist beim Aufwachen der erste
    // Handgriff und darf nicht vergessen werden.
    gpio_hold_dis(PIN_EPD_CS);
    gpio_hold_dis(PIN_EPD_RST);

    const gpio_config_t ausgaenge = {
        .pin_bit_mask = (1ULL << PIN_EPD_RST) | (1ULL << PIN_EPD_DC),
        .mode         = GPIO_MODE_OUTPUT,
    };
    ESP_ERROR_CHECK(gpio_config(&ausgaenge));

    const gpio_config_t eingang = {
        .pin_bit_mask = 1ULL << PIN_EPD_BUSY,
        .mode         = GPIO_MODE_INPUT,
    };
    ESP_ERROR_CHECK(gpio_config(&eingang));

    const spi_bus_config_t bus = {
        .mosi_io_num     = PIN_EPD_MOSI,
        .miso_io_num     = -1,            // das Panel sagt nichts zurueck
        .sclk_io_num     = PIN_EPD_CLK,
        .quadwp_io_num   = -1,
        .quadhd_io_num   = -1,
        // Das ganze Bild geht in einem Stueck raus; ohne diese Groesse
        // zerlegt der Treiber es in Haeppchen und wird langsamer.
        .max_transfer_sz = ZF_BYTES + 8,
    };
    esp_err_t err = spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "SPI-Bus liess sich nicht anlegen (%s)", esp_err_to_name(err));
        return err;
    }

    const spi_device_interface_config_t geraet = {
        .clock_speed_hz = SPI_TAKT_HZ,
        .mode           = 0,
        .spics_io_num   = PIN_EPD_CS,
        .queue_size     = 1,
    };
    err = spi_bus_add_device(SPI2_HOST, &geraet, &s_spi);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Panel liess sich nicht anmelden (%s)", esp_err_to_name(err));
        return err;
    }

    err = panel_starten();
    if (err != ESP_OK) return err;

    s_bereit = true;

    // Das mitgebrachte Bild kommt in den ALTEN Bildspeicher (0x26) und
    // wird NICHT aufgebaut — es steht ja schon auf dem Papier. Damit hat
    // der naechste Teilaufbau seine Vergleichsgrundlage zurueck.
    s_grundbild = (grundbild != NULL);
    if (s_grundbild) {
        kommando(0x26);
        schreiben(grundbild->punkte, sizeof(grundbild->punkte), false);
    } else {
        // Ohne Grundbild faengt die Zaehlung von vorn an: Der erste
        // Aufbau wird ohnehin ein voller.
        s_seit_vollbild = 0;
    }

    ESP_LOGI(TAG, "E-Paper bereit (CLK=GPIO%d, DIN=GPIO%d, CS=GPIO%d, "
                  "DC=GPIO%d, RST=GPIO%d, BUSY=GPIO%d)",
             PIN_EPD_CLK, PIN_EPD_MOSI, PIN_EPD_CS,
             PIN_EPD_DC, PIN_EPD_RST, PIN_EPD_BUSY);
    return ESP_OK;
}

esp_err_t epaper_zeigen_voll(const zeichenflaeche_t *zf) {
    if (!s_bereit) return ESP_ERR_INVALID_STATE;

    bild_senden(zf, true);
    const esp_err_t err = aufbauen(0xF7);

    if (err == ESP_OK) {
        s_grundbild     = true;
        s_seit_vollbild = 0;
    }
    return err;
}

// Reinigungslauf: einmal ganz schwarz, einmal ganz weiss, jeweils voll
// aufgebaut. Hat ein Bild sehr lange gestanden — etwa weil der Fuehler
// tagelang ohne Strom war —, bleiben nach einem einzelnen vollen Aufbau
// oft Reste der alten Schrift stehen, als waeren sie eingebrannt. Das
// sind keine Schaeden, sondern Farbpartikel, die nicht ganz an ihren
// Platz zurueckgefunden haben; ein voller Hub in beide Richtungen holt
// sie zurueck. Kostet rund 4 s und blinkt — deshalb nur beim Kaltstart.
esp_err_t epaper_reinigen(void) {
    if (!s_bereit) return ESP_ERR_INVALID_STATE;

    uint8_t *flaeche = malloc(ZF_BYTES);
    if (!flaeche) return ESP_ERR_NO_MEM;

    esp_err_t err = ESP_OK;
    static const uint8_t fuellung[] = { 0x00, 0xFF };   // schwarz, dann weiss
    for (size_t i = 0; i < sizeof(fuellung) && err == ESP_OK; i++) {
        memset(flaeche, fuellung[i], ZF_BYTES);
        fenster_setzen();
        kommando(0x24);
        schreiben(flaeche, ZF_BYTES, false);
        fenster_setzen();
        kommando(0x26);
        schreiben(flaeche, ZF_BYTES, false);
        err = aufbauen(0xF7);
    }
    free(flaeche);

    // Im Panel steht jetzt Weiss, nicht das Bild des Aufrufers: Der naechste
    // Aufbau muss deshalb ein voller sein.
    s_grundbild     = false;
    s_seit_vollbild = 0;
    return err;
}

// Der Teilaufbau faengt mit einem kurzen Reset an und stellt danach die
// Einstellungen wieder her, die er dabei verliert. Das steht so in der
// Vorlage von Waveshare und sieht nach Aberglauben aus, ist aber noetig:
// Ohne den Reset uebernimmt der SSD1680 den geaenderten Randwert (0x80
// statt 0x05) nicht, und dann zieht jeder Teilaufbau einen dunklen
// Streifen am Rand mit.
static esp_err_t teilweise_zeigen(const zeichenflaeche_t *zf) {
    gpio_set_level(PIN_EPD_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(2));
    gpio_set_level(PIN_EPD_RST, 1);

    kommando(0x3C);                       // Rand: beim Teilaufbau anders
    daten1(0x80);

    kommando(0x01);
    daten1((ZF_BREITE - 1) & 0xFF);
    daten1(((ZF_BREITE - 1) >> 8) & 0xFF);
    daten1(0x00);

    kommando(0x11);
    daten1(0x03);

    fenster_setzen();

    // Nur der neue Bildspeicher. Der alte bleibt stehen — er ist genau
    // die Vergleichsgrundlage, aus der das Panel den Unterschied
    // errechnet.
    bild_senden(zf, false);
    return aufbauen(0xFF);
}

esp_err_t epaper_zeigen(const zeichenflaeche_t *zf) {
    if (!s_bereit) return ESP_ERR_INVALID_STATE;

    // Ohne Grundbild im Panel gibt es nichts zu vergleichen: Der erste
    // Aufbau nach dem Start muss voll sein.
    if (!s_grundbild || s_seit_vollbild >= EPAPER_VOLLBILD_ALLE) {
        ESP_LOGD(TAG, "voller Bildaufbau (%u seit dem letzten)", s_seit_vollbild);
        return epaper_zeigen_voll(zf);
    }

    const esp_err_t err = teilweise_zeigen(zf);
    if (err == ESP_OK) s_seit_vollbild++;
    return err;
}

void epaper_schlafen(void) {
    if (!s_bereit) {
        // In dieser Wachphase nicht angefasst: Das Panel schlaeft noch vom
        // letzten Mal, CS und RST haengen noch im Festhalten von damals.
        // Das Festhalten trotzdem erneut einschalten — es kostet nichts
        // und haengt dann nicht davon ab, ob es den Neustart ueberlebt.
        gpio_hold_en(PIN_EPD_CS);
        gpio_hold_en(PIN_EPD_RST);
        gpio_deep_sleep_hold_en();
        return;
    }
    kommando(0x10);
    daten1(0x01);
    vTaskDelay(pdMS_TO_TICKS(100));

    // CS und RST auf ihrem Ruhepegel festhalten, auch ueber den
    // Tiefschlaf des Rechners hinweg. Im Schlaf werden die Beine sonst
    // hochohmig, und ein schwebender Eingang am Panel zieht Querstrom —
    // bei einem Geraet, dessen Ruhestrom in Mikroampere gerechnet wird,
    // ist das kein Rundungsfehler. Nur GPIO0..5 koennen das beim C3;
    // CS und RST liegen dort, das reicht.
    gpio_set_level(PIN_EPD_RST, 1);
    gpio_hold_en(PIN_EPD_CS);
    gpio_hold_en(PIN_EPD_RST);
    gpio_deep_sleep_hold_en();

    // Aus dem Tiefschlaf kommt das Panel nur ueber einen harten Reset
    // zurueck, und dabei verliert es auch seinen Bildspeicher. Der
    // naechste Aufbau muss deshalb wieder voll sein.
    s_bereit    = false;
    s_grundbild = false;
}

void epaper_bild_ins_log(const zeichenflaeche_t *zf) {
    // Zeilenweise aus der Sicht des Querformats zusammengesetzt, damit
    // im Terminal steht, was auf dem Display stehen soll. Zwei Pixel je
    // Zeichen, weil 250 Spalten sonst jede Terminalbreite sprengen.
    char zeile[ZF_BREITE / 2 + 1];

    for (int y = 0; y < ZF_HOEHE; y += 2) {
        for (int x = 0; x < ZF_BREITE; x += 2) {
            const int schwarz = zf_pixel_lesen(zf, x,     y)     +
                                zf_pixel_lesen(zf, x + 1, y)     +
                                zf_pixel_lesen(zf, x,     y + 1) +
                                zf_pixel_lesen(zf, x + 1, y + 1);
            zeile[x / 2] = schwarz >= 2 ? '#' : (schwarz ? '+' : '.');
        }
        zeile[ZF_BREITE / 2] = '\0';
        ESP_LOGI(TAG, "|%s|", zeile);
    }
}
