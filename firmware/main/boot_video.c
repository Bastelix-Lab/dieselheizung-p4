#include "boot_video.h"

#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_attr.h"
#include "esp_err.h"
#include "avi_player.h"
#include "driver/jpeg_decode.h"

#include "display.h"

static const char *TAG = "bootvideo";

// Der groesste Einzelframe muss in den Lesepuffer des Players passen.
#define AVI_PUFFER          (128 * 1024)
#define VIDEO_MAX_DAUER_MS  15000

static jpeg_decoder_handle_t s_dec;
static uint8_t  *s_rgb;
static size_t    s_rgb_groesse;
static SemaphoreHandle_t s_fertig;
static StaticSemaphore_t s_frame_done_storage;
static SemaphoreHandle_t s_frame_done;

// Auch das Bootvideo benutzt DMA2D. Kein LVGL-/PSRAM-Zugriff aus dem IRQ.
static bool IRAM_ATTR boot_frame_done_cb(esp_lcd_panel_handle_t panel,
        esp_lcd_dpi_panel_event_data_t *event, void *user_ctx) {
    (void)panel; (void)event; (void)user_ctx;
    if (xPortInIsrContext()) {
        BaseType_t wake = pdFALSE;
        xSemaphoreGiveFromISR(s_frame_done, &wake);
        return wake == pdTRUE;
    }
    xSemaphoreGive(s_frame_done);
    return false;
}

// Laeuft im Task des avi_players: JPEG-Frame per Hardware dekodieren und
// direkt ins Panel schieben. LVGL laeuft zu diesem Zeitpunkt noch nicht,
// der Bildschirm gehoert allein dem Video.
static void frame_cb(frame_data_t *f, void *arg) {
    (void)arg;
    if (f->type != FRAME_TYPE_VIDEO || !s_dec) return;

    // BGR, nicht RGB: mit RGB waren Rot und Blau auf dem Panel vertauscht
    // (am Geraet gesehen 27.07.) — das DPI-Framebuffer-Format erwartet die
    // Elemente andersherum, LVGL macht das intern genauso.
    const jpeg_decode_cfg_t cfg = {
        .output_format = JPEG_DECODE_OUT_FORMAT_RGB565,
        .rgb_order     = JPEG_DEC_RGB_ELEMENT_ORDER_BGR,
        .conv_std      = JPEG_YUV_RGB_CONV_STD_BT601,
    };
    uint32_t out = 0;
    if (jpeg_decoder_process(s_dec, &cfg, f->data, f->data_bytes,
                             s_rgb, s_rgb_groesse, &out) == ESP_OK &&
        f->video_info.width  == DISPLAY_H_RES &&
        f->video_info.height == DISPLAY_V_RES) {
        xSemaphoreTake(s_frame_done, 0);
        ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(display_panel(), 0, 0,
                                  DISPLAY_H_RES, DISPLAY_V_RES, s_rgb));
        // Erst danach darf JPEG wieder in s_rgb schreiben oder Cleanup es freigeben.
        ESP_ERROR_CHECK(xSemaphoreTake(s_frame_done, pdMS_TO_TICKS(2000)) == pdTRUE
                        ? ESP_OK : ESP_ERR_TIMEOUT);
    }
}

static void ende_cb(void *arg) {
    (void)arg;
    if (s_fertig) xSemaphoreGive(s_fertig);
}

void boot_video_abspielen(void) {
    const esp_partition_t *p = esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA, 0x40, "video");
    if (!p) {
        ESP_LOGI(TAG, "keine video-Partition — Animation entfaellt");
        return;
    }

    const void *daten = NULL;
    esp_partition_mmap_handle_t mmap;
    if (esp_partition_mmap(p, 0, p->size, ESP_PARTITION_MMAP_DATA,
                           &daten, &mmap) != ESP_OK)
        return;

    // Roh abgelegtes AVI: RIFF-Kopf pruefen und die echte Laenge aus dem
    // Kopf nehmen — der Rest der Partition ist 0xFF.
    const uint8_t *b = daten;
    if (memcmp(b, "RIFF", 4) != 0 || memcmp(b + 8, "AVI ", 4) != 0) {
        ESP_LOGI(TAG, "kein Video in der Partition — Animation entfaellt");
        esp_partition_munmap(mmap);
        return;
    }
    size_t laenge = 8u + (b[4] | b[5] << 8 | b[6] << 16 | (size_t)b[7] << 24);
    if (laenge > p->size) laenge = p->size;

    const jpeg_decode_engine_cfg_t ecfg = { .timeout_ms = 100 };
    if (jpeg_new_decoder_engine(&ecfg, &s_dec) != ESP_OK) {
        ESP_LOGE(TAG, "JPEG-Decoder nicht verfuegbar");
        esp_partition_munmap(mmap);
        return;
    }
    const jpeg_decode_memory_alloc_cfg_t mcfg = {
        .buffer_direction = JPEG_DEC_ALLOC_OUTPUT_BUFFER,
    };
    s_rgb = jpeg_alloc_decoder_mem(DISPLAY_H_RES * DISPLAY_V_RES * 2,
                                   &mcfg, &s_rgb_groesse);
    s_fertig = xSemaphoreCreateBinary();
    s_frame_done = xSemaphoreCreateBinaryStatic(&s_frame_done_storage);

    avi_player_handle_t player = NULL;
    const avi_player_config_t cfg = {
        .buffer_size     = AVI_PUFFER,
        .video_cb        = frame_cb,
        .avi_play_end_cb = ende_cb,
        .priority        = 5,
        .coreID          = tskNO_AFFINITY,
        .stack_size      = 8192,
    };

    if (s_rgb && s_fertig && s_frame_done && avi_player_init(cfg, &player) == ESP_OK) {
        const esp_lcd_dpi_panel_event_callbacks_t callbacks = { .on_color_trans_done = boot_frame_done_cb };
        ESP_ERROR_CHECK(esp_lcd_dpi_panel_register_event_callbacks(display_panel(), &callbacks, NULL));
        ESP_LOGI(TAG, "Animation laeuft (%u KiB)", (unsigned)(laenge / 1024));
        if (avi_player_play_from_memory(player, (uint8_t *)daten, laenge) == ESP_OK)
            xSemaphoreTake(s_fertig, pdMS_TO_TICKS(VIDEO_MAX_DAUER_MS));
        // Ein Deinit-Timeout bedeutet: Der Player koennte s_rgb noch verwenden.
        // Dann abbrechen statt Speicher unter einem laufenden DMA/Task freizugeben.
        ESP_ERROR_CHECK(avi_player_deinit(player));
        const esp_lcd_dpi_panel_event_callbacks_t keine_callbacks = {0};
        ESP_ERROR_CHECK(esp_lcd_dpi_panel_register_event_callbacks(display_panel(), &keine_callbacks, NULL));
    }

    jpeg_del_decoder_engine(s_dec);
    s_dec = NULL;
    free(s_rgb);
    s_rgb = NULL;
    if (s_fertig) vSemaphoreDelete(s_fertig);
    s_fertig = NULL;
    esp_partition_munmap(mmap);
}
