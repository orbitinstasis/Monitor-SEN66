// Headless stand-in for the SDL bits sim/main.c uses (no SDL here): a fake
// clock and a display that renders into memory. Captures still go through
// lv_snapshot, exactly as in the real simulator.
#pragma once
#include <stdint.h>
#include "lvgl.h"
static uint32_t g_ms;
static inline uint32_t SDL_GetTicks(void) { return g_ms; }
static inline void SDL_Delay(uint32_t ms) { g_ms += ms ? ms : 1; }
static void hl_flush(lv_display_t *d, const lv_area_t *a, uint8_t *p) { (void)a; (void)p; lv_display_flush_ready(d); }
static inline lv_display_t *lv_sdl_window_create(int32_t w, int32_t h)
{
    static uint8_t buf[466 * 466 * 4];
    lv_display_t *d = lv_display_create(w, h);
    lv_display_set_buffers(d, buf, NULL, sizeof(buf), LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(d, hl_flush);
    return d;
}
static inline void lv_sdl_window_set_title(lv_display_t *d, const char *t) { (void)d; (void)t; }
static inline lv_indev_t *lv_sdl_mouse_create(void) { return NULL; }
