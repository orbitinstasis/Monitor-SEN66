// Desktop simulator: a 466x466 SDL window with the firmware's real UI and
// plausible synthetic data. Used to iterate on the screen without having the
// sensor in front of you.
//
//   ./sen66_sim                        interactive (drag to change page)
//   ./sen66_sim --warp 60              time runs 60x (1 min per second)
//   ./sen66_sim --scenario bad         bad air instead of normal
//   ./sen66_sim --offset 700           moves the virtual clock forward (cycle phase)
//   ./sen66_sim --shots dir 5          dumps 5 BMP captures into dir and exits
//   PANEL=1 (or PANEL=about) ./sen66_sim ...      opens the swipe-down panel (fork.8)
//   PLUG=on|off|noanswer|checking|none            fan plug state in the panel (fork.10)
//   SLEEP=1 ./sen66_sim ...                       shows the sleep view (fork.10)
//   BANNER="CO2 high: 1250 ppm" ./sen66_sim ...   shows the alarm banner (fork.6);
//                                      with --shots it also saves top_N.bmp, the
//                                      top layer (banner) with alpha, to overlay
//
// With --shots keep warp at 1: page rotation follows the virtual clock, so at
// high warp the pages change faster than the shutter.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "lvgl.h"
#include <SDL2/SDL.h>

#include "air.h"
#include "history.h"
#include "i18n.h"
#include "ui.h"

#define HOR_RES 466
#define VER_RES 466

enum { SC_GOOD = 0, SC_NORMAL, SC_BAD };

static air_history_t s_hist;

// ------------------------------------------------------------- fake data
// A room with people in it: CO2 rises, someone opens the window every 15 min,
// and now and then there is cooking (particle and VOC spike).
static void synth(air_sample_t *s, long t, int scenario)
{
    const float bias = (scenario == SC_GOOD) ? 0.45f : (scenario == SC_BAD ? 2.2f : 1.0f);

    const long cycle = t % 900;                // ventilation cycle
    const float occupancy = 1.0f - expf(-cycle / 420.0f);
    float co2 = 430.0f + 900.0f * occupancy * bias;
    co2 += 12.0f * sinf(t / 37.0f);            // breathing / noise

    const long cook = t % 3600;                // cooking spike every hour
    const float spike = expf(-powf((cook - 2400) / 180.0f, 2.0f));
    float pm25 = (3.0f + 22.0f * spike) * bias + 0.8f * sinf(t / 23.0f);
    if (pm25 < 0) pm25 = 0;

    float voc = 90.0f + 120.0f * spike * bias + 18.0f * sinf(t / 900.0f) * bias;
    float nox = 1.0f + 40.0f * spike * bias;

    s->v[AIR_PM1] = pm25 * 0.72f;
    s->v[AIR_PM25] = pm25;
    s->v[AIR_PM4] = pm25 * 1.12f;
    s->v[AIR_PM10] = pm25 * 1.30f;
    s->v[AIR_HUM] = 46.0f + 9.0f * sinf(t / 2400.0f) + 6.0f * spike;
    s->v[AIR_TEMP] = 22.2f + 1.6f * sinf(t / 3600.0f) + 0.8f * spike;
    s->v[AIR_VOC] = voc;
    s->v[AIR_NOX] = nox;
    s->v[AIR_CO2] = co2;
    s->valid = true;
    s->age_s = 0;
}

// --------------------------------------------------------------- captures
static void save_bmp(const char *path, const lv_draw_buf_t *buf)
{
    // 32bpp top-down BMP; LVGL's XRGB8888 is already B,G,R,X in memory
    const uint32_t w = buf->header.w, h = buf->header.h;
    const uint32_t img_size = w * h * 4;
    const uint32_t off = 14 + 40;

    uint8_t hdr[54] = {0};
    hdr[0] = 'B'; hdr[1] = 'M';
    uint32_t file_size = off + img_size;
    memcpy(hdr + 2, &file_size, 4);
    memcpy(hdr + 10, &off, 4);
    uint32_t ih_size = 40;
    memcpy(hdr + 14, &ih_size, 4);
    memcpy(hdr + 18, &w, 4);
    int32_t neg_h = -(int32_t)h;
    memcpy(hdr + 22, &neg_h, 4);
    uint16_t planes = 1, bpp = 32;
    memcpy(hdr + 26, &planes, 2);
    memcpy(hdr + 28, &bpp, 2);
    memcpy(hdr + 34, &img_size, 4);

    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); return; }
    fwrite(hdr, 1, sizeof(hdr), f);
    for (uint32_t y = 0; y < h; y++) {
        fwrite(buf->data + y * buf->header.stride, 1, w * 4, f);
    }
    fclose(f);
    printf("capture: %s\n", path);
}

static void take_shot(const char *dir, int idx)
{
    lv_draw_buf_t *snap = lv_snapshot_take(lv_screen_active(), LV_COLOR_FORMAT_XRGB8888);
    if (!snap) { fprintf(stderr, "snapshot failed\n"); return; }
    char path[512];
    snprintf(path, sizeof(path), "%s/sen66_%d.bmp", dir, idx);
    save_bmp(path, snap);
    lv_draw_buf_destroy(snap);
    // lv_snapshot of the screen does not include the top layer, where the
    // alarm banner lives: save it separately (ARGB) when the banner is on.
    if (getenv("BANNER") || getenv("PANEL")) {
        lv_draw_buf_t *top = lv_snapshot_take(lv_layer_top(), LV_COLOR_FORMAT_ARGB8888);
        if (top) {
            snprintf(path, sizeof(path), "%s/top_%d.bmp", dir, idx);
            save_bmp(path, top);
            lv_draw_buf_destroy(top);
        }
    }
    // fork.8.1: the panel's backdrop blur only exists in the real display
    // render, so with PANEL also save what the display buffer holds
    // (frame_N.bmp; the display renders in FULL mode, one whole frame).
    if (getenv("PANEL") || getenv("CLOCK") || getenv("SLEEP")) {
        lv_refr_now(NULL);
        lv_draw_buf_t *fb = lv_display_get_buf_active(NULL);
        if (fb) {
            snprintf(path, sizeof(path), "%s/frame_%d.bmp", dir, idx);
            save_bmp(path, fb);
        }
    }
}

int main(int argc, char **argv)
{
    const char *shots_dir = NULL;
    int shots_count = 0;
    int warp = 1;
    int page = -1;
    int scenario = SC_NORMAL;
    long offset = 0;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--shots") == 0 && i + 2 < argc) {
            shots_dir = argv[++i];
            shots_count = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--page") == 0 && i + 1 < argc) {
            page = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--lang") == 0 && i + 1 < argc) {
            i18n_set_lang(i18n_lang_from_code(argv[++i]));
        } else if (strcmp(argv[i], "--warp") == 0 && i + 1 < argc) {
            warp = atoi(argv[++i]);
            if (warp < 1) warp = 1;
        } else if (strcmp(argv[i], "--offset") == 0 && i + 1 < argc) {
            offset = atol(argv[++i]);
        } else if (strcmp(argv[i], "--scenario") == 0 && i + 1 < argc) {
            const char *v = argv[++i];
            scenario = (strcmp(v, "good") == 0) ? SC_GOOD
                     : (strcmp(v, "bad") == 0)  ? SC_BAD : SC_NORMAL;
        } else {
            fprintf(stderr, "usage: %s [--lang es|en|de] [--page 0-5] [--warp N] [--scenario good|normal|bad]"
                            " [--offset SEC] [--shots dir N]\n", argv[0]);
            return 1;
        }
    }

    lv_init();
    lv_tick_set_cb(SDL_GetTicks);

    lv_display_t *disp = lv_sdl_window_create(HOR_RES, VER_RES);
    lv_sdl_window_set_title(disp, "Monitor SEN66 - sim");
    lv_sdl_mouse_create();

    air_history_init(&s_hist, 60);

    // Preloads 3 h of history so the charts are not empty.
    const long t0 = 3 * 3600 + offset;
    air_sample_t s;
    air_sample_clear(&s);
    for (long t = -t0; t < 0; t += 20) {
        synth(&s, t + t0, scenario);
        air_history_push(&s_hist, &s, (time_t)(t0 + t));
    }

    const ui_config_t cfg = {
        
        .pages_mask = (1 << UI_PAGE_COUNT) - 1,
        .chart_span_min = 60,
        .brightness = 200,
        .night_brightness = 20,
        .screen_timeout_s = (shots_dir && page < 0) ? 6 : 20, // idle only if no page is requested
        .show_units = getenv("NOUNITS") == NULL, // fork.6 setting (default on)
        .clock_brightness = 40,                  // fork.9
        .large_text = getenv("LARGE") != NULL,   // fork.9: LARGE=1
    };
    ui_init(&s_hist, &cfg, NULL);
    // fork.9: the frozen panel backdrop, as app_main does on the device
    // (LIVEBLUR=1 skips it to see the fallback).
    if (!getenv("LIVEBLUR")) {
        static uint8_t *bd;
        bd = malloc(ui_backdrop_bytes());
        ui_set_backdrop_buffer(bd, ui_backdrop_bytes());
    }
    if (page >= 0) ui_goto_page(page);
    if (getenv("BANNER")) ui_set_alarm(true, getenv("BANNER"));
    // fork.8: PANEL=1 opens the swipe-down panel, PANEL=about its About view;
    // with --shots the panel is in top_N.bmp (it lives on the top layer).
    ui_panel_info_t pi = {
        .wifi = true, .ssid = "FRITZ!Box 7530", .ip = "192.168.178.40", .rssi = -61,
        .mqtt_configured = true, .mqtt = true, .sensor_msg = "",
        .bat_pct = 82, .charging = true, .usb = true, .snooze_left_s = 0,
        // fork.10
        .bat_mv = 4012, .uptime_s = 2 * 86400 + 3 * 3600 + 17 * 60,
        .fan_clean = "07/12/2026", .fan_cleaning = getenv("CLEANING") != NULL,
        .plug = UI_PLUG_ON,
    };
    {
        const char *pl = getenv("PLUG");
        if (pl) pi.plug = !strcmp(pl, "off") ? UI_PLUG_OFF : !strcmp(pl, "noanswer") ? UI_PLUG_NO_ANSWER
                        : !strcmp(pl, "checking") ? UI_PLUG_CHECKING : !strcmp(pl, "none") ? UI_PLUG_NONE
                        : UI_PLUG_ON;
    }
    if (getenv("PANEL")) ui_set_panel_info(&pi);
    // Opened 1 s in, after the first readings: the pages pause while the
    // panel is open (fork.8.1), so opening at once would blur empty pages.
    bool panel_pending = getenv("PANEL") != NULL;
    bool clock_pending = getenv("CLOCK") != NULL; // fork.9: CLOCK=1 opens clock mode
    bool sleep_pending = getenv("SLEEP") != NULL; // fork.10

    // In capture mode the page changes every 3 s: we shoot 1.5 s after each
    // change, with the tileview animation already finished.
    uint32_t next_shot_ms = 1500;
    int shot_idx = 0;
    long last_vtick = -1;

    for (;;) {
        uint32_t sleep_ms = lv_timer_handler();
        if (sleep_ms == LV_NO_TIMER_READY) sleep_ms = 5;
        SDL_Delay(sleep_ms > 20 ? 20 : sleep_ms);

        const uint32_t now = SDL_GetTicks();
        const long vnow_s = t0 + (long)((uint64_t)now * warp / 1000);
        if (vnow_s != last_vtick) {
            last_vtick = vnow_s;
            synth(&s, vnow_s, scenario);
            air_history_push(&s_hist, &s, (time_t)vnow_s);

            char hhmm[8];
            snprintf(hhmm, sizeof(hhmm), "%02ld:%02ld",
                     (vnow_s / 3600) % 24, (vnow_s / 60) % 60);
            ui_update(&s);
            {   // fork.9: the date for clock mode, from the virtual clock
                time_t vt = (time_t)vnow_s + 1796860800; // 10 Dec 2026, for captures
                struct tm lt;
                localtime_r(&vt, &lt);
                ui_set_date(lt.tm_wday, lt.tm_mday, lt.tm_mon, lt.tm_year + 1900);
            }
            if (clock_pending && now >= 900) {
                clock_pending = false;
                ui_clock_show(true);
            }
            if (panel_pending && now >= 1000) {
                panel_pending = false;
                ui_panel_set_open(strcmp(getenv("PANEL"), "about") == 0 ? 2 : 1);
                ui_set_panel_info(&pi); // as app_main does every second (plug state)
            }
            if (sleep_pending && now >= 900) {
                sleep_pending = false;
                ui_sleep_show(true);
            }
            // Simulated battery. In interactive mode it runs down so you can
            // see the colour bands; in captures it is fixed, or the
            // documentation images come out with the battery in red and it
            // looks like a fault.
            int bat = shots_dir ? 82 : 100 - (int)((vnow_s / 40) % 105);
            // fork.9.1: BATTERY=1 runs "on battery", BATTERY=low also at 15 %
            if (getenv("BATTERY")) { ui_set_on_battery(true); if (!strcmp(getenv("BATTERY"), "low")) bat = 15; }
            ui_set_ip("192.168.1.42");
            ui_set_status(hhmm, true, true, true, "", bat < 0 ? 0 : bat, false, false);
            ui_tick_1s();
        }

        if (shots_dir && now >= next_shot_ms) {
            take_shot(shots_dir, shot_idx++);
            next_shot_ms += 3000;
            if (shot_idx >= shots_count) break;
        }
    }
    return 0;
}
