#!/usr/bin/env python3
"""Create a build-only, checked adaptation of esp_lvgl_port 2.8.0~1.

Upstream remains unchanged in managed_components. The generated source retains
its Apache-2.0 notices. Reject unknown upstream sources rather than patching
an unreviewed version. No extra task or full-screen framebuffer is allocated.
"""
import hashlib
from pathlib import Path
import sys

UPSTREAM_SHA256 = '742ed8dc3af44b062c2fbf2eaa20c4a892f2c6372d2a047e54e4756185a78a83'
PPA_UPSTREAM_SHA256 = 'bd2abab5e3b176c2da02f9ab190e54cc160961d268363d19499a3be7dafd8040'


def adapt(data):
    if hashlib.sha256(data).hexdigest() != UPSTREAM_SHA256:
        raise ValueError('Unbekannter esp_lvgl_port-Stand: CACHE_SAFE-Anpassung neu prüfen.')
    text = data.decode()

    def replace(old, new, count=1):
        nonlocal text
        if text.count(old) != count:
            raise ValueError('LVGL-Patchanker nicht eindeutig: ' + old[:65])
        text = text.replace(old, new)

    replace('#include <string.h>',
            '// Adapted by Bastelix-Lab, 2026-11-02: DSI cache-safe completion.\n#include "esp_attr.h"\n#include <string.h>')
    replace('#include "../common/ppa/lcd_ppa.h"', '#include "lcd_ppa.h"')
    replace('cbs.on_refresh_done = lvgl_port_flush_dpi_vsync_ready_callback;',
            'cbs.on_frame_buf_complete = lvgl_port_flush_dpi_vsync_ready_callback;')
    replace('SemaphoreHandle_t         trans_sem;      /* Idle transfer mutex */',
            'SemaphoreHandle_t         trans_sem;      /* Idle transfer mutex */\n'
            '    StaticSemaphore_t         dsi_done_storage; /* Internal RAM, no extra task */')
    replace('    assert(dsi_cfg != NULL);', '''    ESP_RETURN_ON_FALSE(disp_cfg && dsi_cfg, NULL, TAG, "Missing DSI display configuration");
    /* This adaptation supports our single-buffer, partial-rendering setup.
     * Do not silently enable another DMA/buffer ownership model. */
    ESP_RETURN_ON_FALSE(!dsi_cfg->flags.avoid_tearing &&
                        !disp_cfg->flags.direct_mode && !disp_cfg->flags.full_refresh &&
                        !disp_cfg->monochrome,
                        NULL, TAG, "CACHE_SAFE requires partial DSI rendering");''')
    replace('        esp_lcd_dpi_panel_register_event_callbacks(disp_ctx->panel_handle, &cbs, disp);', '''        /* The ISR only touches this internal context and its static semaphore.
         * LVGL objects and functions are used exclusively from the render task. */
        esp_err_t cb_err = esp_lcd_dpi_panel_register_event_callbacks(disp_ctx->panel_handle, &cbs, disp_ctx);
        if (cb_err != ESP_OK) {
            ESP_LOGE(TAG, "DSI callback registration failed: %s", esp_err_to_name(cb_err));
            lvgl_port_remove_disp(disp);
            lvgl_port_unlock();
            return NULL;
        }''')
    replace('#if CONFIG_LCD_RGB_ISR_IRAM_SAFE\n    /* When ISR IRAM safety is enabled,',
            '#if CONFIG_LCD_RGB_ISR_IRAM_SAFE || CONFIG_LCD_DSI_ISR_CACHE_SAFE\n    /* When ISR IRAM safety is enabled,')
    replace('    /* Use RGB internal buffers for avoid tearing effect */', '''    if (priv_cfg && priv_cfg->disp_type == LVGL_PORT_DISP_TYPE_DSI && !priv_cfg->avoid_tearing) {
        trans_sem = xSemaphoreCreateBinaryStatic(&disp_ctx->dsi_done_storage);
        ESP_GOTO_ON_FALSE(trans_sem, ESP_ERR_NO_MEM, err, TAG, "DSI completion semaphore allocation failed");
        disp_ctx->trans_sem = trans_sem;
    }

    /* Use RGB internal buffers for avoid tearing effect */''')
    old='''static bool lvgl_port_flush_dpi_panel_ready_callback(esp_lcd_panel_handle_t panel_io,
        esp_lcd_dpi_panel_event_data_t *edata, void *user_ctx)
{
    lv_display_t *disp_drv = (lv_display_t *)user_ctx;
    assert(disp_drv != NULL);
    lv_disp_flush_ready(disp_drv);
    return false;
}'''
    new='''static IRAM_ATTR bool lvgl_port_flush_dpi_panel_ready_callback(esp_lcd_panel_handle_t panel_io,
        esp_lcd_dpi_panel_event_data_t *edata, void *user_ctx)
{
    (void)panel_io;
    (void)edata;
    lvgl_port_display_ctx_t *ctx = user_ctx;
    /* IDF also invokes this callback synchronously for CPU/framebuffer copies.
     * Use the matching FreeRTOS API; neither path enters LVGL. */
    if (!xPortInIsrContext()) {
        xSemaphoreGive(ctx->trans_sem);
        return false;
    }
    BaseType_t wake = pdFALSE;
    xSemaphoreGiveFromISR(ctx->trans_sem, &wake);
    return wake == pdTRUE;
}'''
    replace(old,new)
    replace('''    } else {
        esp_lcd_panel_draw_bitmap(disp_ctx->panel_handle, offsetx1, offsety1, offsetx2 + 1, offsety2 + 1, color_map);
    }

    if (disp_ctx->disp_type''', '''    } else if (disp_ctx->disp_type == LVGL_PORT_DISP_TYPE_DSI) {
        /* Drain only BEFORE submitting. An immediate completion must not be lost. */
        xSemaphoreTake(disp_ctx->trans_sem, 0);
        ESP_ERROR_CHECK(esp_lcd_panel_draw_bitmap(disp_ctx->panel_handle,
                         offsetx1, offsety1, offsetx2 + 1, offsety2 + 1, color_map));
        /* Never release/reuse the draw buffer before DMA has completed.
         * A missing IRQ is an explicit fault, not an infinite render deadlock. */
        ESP_ERROR_CHECK(xSemaphoreTake(disp_ctx->trans_sem, pdMS_TO_TICKS(2000)) == pdTRUE
                        ? ESP_OK : ESP_ERR_TIMEOUT);
        lv_disp_flush_ready(drv);
    } else {
        esp_lcd_panel_draw_bitmap(disp_ctx->panel_handle, offsetx1, offsety1, offsetx2 + 1, offsety2 + 1, color_map);
    }

    if (disp_ctx->disp_type''')
    # ESP-IDF's IRAM_ATTR creates unique section names. Apply it only on the
    # definition; repeating it on the prototype causes conflicting sections.
    replace('''    lvgl_port_lock(0);
    lv_disp_remove(disp);''', '''    lvgl_port_lock(0);
#if (SOC_MIPI_DSI_SUPPORTED && ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 3, 0))
    if (disp_ctx->disp_type == LVGL_PORT_DISP_TYPE_DSI) {
        /* Our synchronous partial flush has finished under this same LVGL
         * lock. Detach the ISR context before any of its storage is freed.
         * No other producer may submit raw panel draws concurrently. */
        const esp_lcd_dpi_panel_event_callbacks_t no_callbacks = {0};
        esp_err_t cb_err = esp_lcd_dpi_panel_register_event_callbacks(disp_ctx->panel_handle,
                                                                     &no_callbacks, NULL);
        if (cb_err != ESP_OK) {
            lvgl_port_unlock();
            return cb_err; // Keep storage alive if detaching unexpectedly fails.
        }
    }
#endif
    lv_disp_remove(disp);''')
    replace('    disp = lv_display_create(disp_cfg->hres, disp_cfg->vres);', '''    disp = lv_display_create(disp_cfg->hres, disp_cfg->vres);
    ESP_GOTO_ON_FALSE(disp, ESP_ERR_NO_MEM, err, TAG, "LVGL display allocation failed");''')
    replace('        assert(disp_ctx->ppa_handle != NULL);', '''        ESP_GOTO_ON_FALSE(disp_ctx->ppa_handle, ESP_ERR_NO_MEM, err, TAG,
                          "PPA context allocation failed");''')
    replace('''        ESP_RETURN_ON_FALSE(display_color_format == LV_COLOR_FORMAT_RGB565
                            || display_color_format == LV_COLOR_FORMAT_I1, NULL, TAG,
                            "Monochrome can be used only in display color format RGB565 or I1!");''', '''        ESP_GOTO_ON_FALSE(display_color_format == LV_COLOR_FORMAT_RGB565
                          || display_color_format == LV_COLOR_FORMAT_I1, ESP_ERR_INVALID_ARG, err, TAG,
                          "Monochrome can be used only in display color format RGB565 or I1!");''')
    replace('''err:
    if (ret != ESP_OK) {
        if (disp_ctx->draw_buffs[0]) {
            free(disp_ctx->draw_buffs[0]);
        }
        if (disp_ctx->draw_buffs[1]) {
            free(disp_ctx->draw_buffs[1]);
        }
        if (disp_ctx->draw_buffs[2]) {
            free(disp_ctx->draw_buffs[2]);
        }
        if (disp_ctx->oled_buffer) {
            free(disp_ctx->oled_buffer);
        }
        if (disp_ctx) {
            free(disp_ctx);
        }
        if (trans_sem) {
            vSemaphoreDelete(trans_sem);
        }
    }

    return disp;''', '''err:
    if (ret != ESP_OK) {
        /* Delete LVGL first while driver_data and its buffers still exist.
         * Never return a display whose context has already been freed. */
        if (disp) {
            lv_disp_remove(disp);
            disp = NULL;
        }
        /* A DSI static semaphore is embedded in disp_ctx: delete it BEFORE
         * freeing that allocation, including partial-allocation failures. */
        if (trans_sem) {
            vSemaphoreDelete(trans_sem);
        }
        if (disp_ctx) {
#if LVGL_PORT_PPA
            if (disp_ctx->ppa_handle) lvgl_port_ppa_delete(disp_ctx->ppa_handle);
#endif
            if (disp_ctx->draw_buffs[2]) free(disp_ctx->draw_buffs[2]);
            if (disp_ctx->oled_buffer) free(disp_ctx->oled_buffer);
            free(disp_ctx);
        }
        /* buf1 may exist before draw_buffs[] has been assigned (buf2 OOM).
         * Buffers borrowed from an RGB/DSI panel remain owned by the driver. */
        if (!priv_cfg || !priv_cfg->avoid_tearing) {
            free(buf1);
            free(buf2);
        }
    }

    return disp;''')
    return text.encode()


def adapt_ppa(data):
    if hashlib.sha256(data).hexdigest() != PPA_UPSTREAM_SHA256:
        raise ValueError('Unbekannter esp_lvgl_port-PPA-Stand: Speicherpfade neu prüfen.')
    text = data.decode()

    def replace(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError('PPA-Patchanker nicht eindeutig: ' + old[:65])
        text = text.replace(old, new)

    replace('#include <string.h>',
            '// Adapted by Bastelix-Lab, 2026-11-02: allocation failure cleanup.\n#include <string.h>')
    replace('    assert(ppa_ctx->buffer != NULL);', '''    ESP_GOTO_ON_FALSE(ppa_ctx->buffer, ESP_ERR_NO_MEM, err, TAG,
                      "PPA rotation buffer allocation failed");''')
    replace('''    if (ret != ESP_OK) {
        if (ppa_ctx->buffer) {
            free(ppa_ctx->buffer);
        }
        if (ppa_ctx) {
            free(ppa_ctx);
        }
    }

    return ppa_ctx;''', '''    if (ret != ESP_OK) {
        if (ppa_ctx) {
            if (ppa_ctx->srm_handle) ppa_unregister_client(ppa_ctx->srm_handle);
            free(ppa_ctx->buffer);
            free(ppa_ctx);
        }
        return NULL;
    }

    return ppa_ctx;''')
    return text.encode()


def write_if_changed(src, dst, adapter):
    result = adapter(src.read_bytes())
    dst.parent.mkdir(parents=True, exist_ok=True)
    if not dst.exists() or dst.read_bytes() != result:
        dst.write_bytes(result)


if __name__ == '__main__':
    try:
        if len(sys.argv) not in (3, 5):
            raise ValueError('Aufruf: source.c output.c [ppa_source.c ppa_output.c]')
        src, dst = map(Path, sys.argv[1:3])
        write_if_changed(src, dst, adapt)
        if len(sys.argv) == 5:
            src, dst = map(Path, sys.argv[3:])
            write_if_changed(src, dst, adapt_ppa)
    except (OSError, ValueError) as exc:
        sys.exit(str(exc))
