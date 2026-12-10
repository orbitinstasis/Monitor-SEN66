// LVGL interface for the 466x466 round AMOLED.
//
// This module does NOT include anything from ESP-IDF: only LVGL and the pure
// logic in air.h / history.h. That way the desktop simulator compiles the same
// UI. Brightness control comes in as a callback because on the board it is a
// panel command and on a PC it does not exist.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "air.h"
#include "history.h"

#define UI_PAGE_COUNT 6

typedef struct {
    uint16_t page_dwell_s;     // UNUSED: automatic rotation was removed,
                               // pages are swiped by finger. The field stays in
                               // settings_t because removing it from the middle would
                               // break compatibility of the NVS blob.
    uint8_t pages_mask;        // bit i = page i visible
    uint16_t chart_span_min;   // chart time window
    uint8_t brightness;        // 1..255
    uint8_t night_brightness;
    uint16_t screen_timeout_s; // 0 = never dim
    bool show_idle_noise;      // show the noise value on the idle view (fork)
    bool show_units;           // units next to the readings (fork.6)
    uint8_t brightness_min;    // floor for the panel's brightness slider (fork.8)
    uint8_t clock_brightness;  // clock mode level; it never dims (fork.9)
    bool large_text;           // bigger secondary values (fork.9, needs a restart)
} ui_config_t;

// `hist` must stay alive as long as the UI exists (it reads it when
// redrawing).
void ui_init(air_history_t *hist, const ui_config_t *cfg,
             void (*set_brightness)(uint8_t));

// Refreshes the values. Call with the LVGL mutex held.
void ui_update(const air_sample_t *s);

// Status line: time "HH:MM", network indicators and an optional message (e.g.
// "warming up", "no sensor" or the portal SSID). `bat_pct` is -1 when no
// battery is connected. `usb` = external USB power present. Shown as: on
// battery, level icon + percentage; plugged in, level icon + bolt (charging)
// or plug (full) instead of the percentage; no battery, a plug only.
// fork.7: the network line shows only problems, in red: "no wifi", or "no
// mqtt" when a broker is configured (`mqtt_configured`) but not connected.
void ui_set_status(const char *time_str, bool wifi, bool mqtt, bool mqtt_configured,
                   const char *msg, int bat_pct, bool charging, bool usb);

// IP address to show in the idle view. Without it, the only way to find the
// web panel is to check the router. Empty string = none.
void ui_set_ip(const char *ip);

// Call once per second: page rotation and dimming on inactivity.
void ui_tick_1s(void);

// Forces normal brightness and resets the timers (the touch panel itself calls
// it, but it is also useful when waking by another route). On battery the
// screen turns off completely (on AMOLED off means off) and much sooner than
// configured. Plugged in, the user's setting applies.
void ui_set_on_battery(bool on_battery);

// Diagnostics: accumulated seconds of inactivity and whether it is dimmed.
void ui_idle_debug(uint32_t *idle_s, bool *dimmed, bool *idle_shown);

// Jumps to a page. The simulator uses it to capture them all without dragging:
// since automatic rotation was removed they no longer change by themselves.
void ui_goto_page(int page);

void ui_wake(void);

// Shows or hides the alarm banner on top of every page (added in this fork).
// `reason` (fork.6) names what set it off, e.g. "CO2 high: 1250 ppm"; it is
// shown above "tap to silence". NULL or "" shows the plain "ALARM - tap to
// silence" (test alarm). Cheap to call every tick: it only redraws on change.
void ui_set_alarm(bool ringing, const char *reason);

// ---------------------------------------------------------------- fork.8
// Swipe-down panel: opened by dragging down from the top part of any page,
// closed by swiping up on it (or automatically when the screen dims). It
// carries brightness, the units toggle, alarm snooze, a status summary,
// About and Restart. The platform side stays out of ui.c: what the panel
// shows comes in through ui_set_panel_info() and what it does goes out
// through these callbacks. Persisting changes is the caller's job, and must
// not happen in the LVGL context (NVS writes freeze both cores ~1 s).
typedef struct {
    void (*brightness_changed)(uint8_t level); // slider released
    void (*units_changed)(bool show);
    void (*snooze)(uint32_t minutes);          // 0 = cancel the snooze
    void (*restart)(void);
    void (*clock_brightness_changed)(uint8_t level); // fork.9, slider released
    void (*large_text_changed)(bool large);          // fork.9: save, then restart
} ui_panel_cb_t;

typedef struct {
    bool wifi;
    const char *ssid;          // configured network; "" = none
    const char *ip;            // "" = none
    int rssi;                  // dBm, 0 = unknown
    bool mqtt_configured, mqtt;
    const char *sensor_msg;    // "" when the sensor is fine, else the problem
    int bat_pct;               // -1 = no battery
    bool charging, usb;
    uint32_t snooze_left_s;    // 0 = not snoozed
} ui_panel_info_t;

void ui_set_panel_callbacks(const ui_panel_cb_t *cb);
// Call once per second (cheap while the panel is closed: it only copies).
void ui_set_panel_info(const ui_panel_info_t *info);
bool ui_panel_is_open(void);
// Opens (1 = main view, 2 = About) or closes (0) the panel from code, without
// animation. The simulator uses it for captures (PANEL=1 / PANEL=about).
void ui_panel_set_open(int view);

// ---------------------------------------------------------------- fork.9
// Clock mode: a full-screen clock (big time, full date, temperature and
// humidity large, CO2 / PM2.5 / VOC smaller). Opened by tapping the clock or
// at boot (default page); a tap anywhere returns to the page underneath. It
// never dims: it stays at clock_brightness until closed.
void ui_clock_show(bool on);
// fork.9.1: re-applies the brightness of the current state (normal, clock
// mode, or dimmed), e.g. after a preview from the web panel.
void ui_refresh_brightness(void);
bool ui_clock_is_on(void);
// Date for clock mode, from struct tm: wday 0 = Sunday, mon 0 = January.
// Call with mday 0 while the clock is not set (shows no date).
void ui_set_date(int wday, int mday, int mon, int year);

// Memory for the swipe-down panel's frozen, blurred background: at least
// ui_backdrop_bytes() bytes, ideally in PSRAM, owned by the caller for the
// life of the UI. Without it (or without LV_USE_SNAPSHOT in the LVGL config)
// the panel blurs live, which is choppier. Returns false if not used.
// For the scripted touch test: which PM curve is focused (0 PM1.0, 1 PM2.5,
// 2 PM4.0, 3 PM10).
int ui_debug_pm_focus(void);

size_t ui_backdrop_bytes(void);
bool ui_set_backdrop_buffer(void *buf, size_t len);
