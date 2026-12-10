// LVGL interface for the 466x466 round AMOLED.
//
// This module does NOT include anything from ESP-IDF: only LVGL and the pure
// logic in air.h / history.h. That way the desktop simulator compiles the same
// UI. Brightness control comes in as a callback because on the board it is a
// panel command and on a PC it does not exist.
#pragma once

#include <stdbool.h>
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
