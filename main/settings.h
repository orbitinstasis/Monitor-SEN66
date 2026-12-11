// Persistent settings in NVS.
//
// CAREFUL (lesson from TamaPoke): writing to NVS freezes BOTH cores for ~1 s.
// That is why settings_save() is only called from the web server or at the end
// of provisioning, never from the UI loop or per sample.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#include "alarm.h"

// summary, CO2, particulates, gases, climate. fork.10: page 5 (noise) was
// removed; its pages_mask bit stays reserved.
#define SETTINGS_PAGES 5

typedef struct {
    char wifi_ssid[33];
    char wifi_pass[65];

    char mqtt_uri[96];   // p.ej. "mqtt://192.168.1.10:1883"
    char mqtt_user[33];
    char mqtt_pass[65];
    char mqtt_prefix[32]; // HA discovery prefix, normally "homeassistant"

    char device_name[32]; // as it appears in Home Assistant
    char tz[48];          // POSIX TZ string, e.g. "GMT0BST,M3.5.0/1,M10.5.0"
    char ntp[64];

    uint8_t brightness;      // 1..255 (panel command 0x51)
    uint8_t night_brightness;// brightness when dimmed
    uint16_t screen_timeout_s; // 0 = never dim
    uint16_t page_dwell_s;     // 0 = no automatic rotation
    uint8_t pages_mask;        // bit i = page i visible
    uint16_t chart_span_min;   // chart time window, in minutes

    // Tenths of a degree C. It is ADDED to the sensor reading, which is how
    // Sensirion defines it: to correct a device that reads high, it goes
    // negative. The comment used to say the opposite and was wrong.
    int16_t temp_offset_dc;
    uint16_t altitude_m;
    bool co2_asc;            // CO2 automatic self-calibration

    // --- New fields ALWAYS at the end ---
    // settings_load() accepts blobs shorter than this struct, so adding here does
    // not force anyone to reconfigure. Inserting in the middle does.
    bool alarm_enabled;      // sound alert when CO2 crosses the threshold
    uint16_t alarm_co2_ppm;  // trigger threshold
    uint16_t alarm_clear_ppm;// re-arm threshold (hysteresis)
    uint8_t alarm_volume;    // 0..100
    uint32_t last_fan_clean;  // epoch of the last fan clean
    char lang[4];             // "es", "en" or "de"

    // Sound meter calibration: dB ADDED to the microphone level (which comes
    // out in dBFS, negative) to give dB SPL. It depends on the mic sensitivity
    // and the codec gain, so it is set against a reference; it cannot be
    // derived.
    int16_t noise_offset_db;  // fork.10: unused (sound meter removed); kept for the layout

    // ---- Added in this fork (never released with the fields below in any
    // other order, so this block is the fork's own layout). ----
    // One alarm rule per metric, indexed by air_metric_t. The CO2 rule
    // replaces alarm_enabled/alarm_co2_ppm/alarm_clear_ppm above, which are
    // still written on every save so a downgrade to upstream keeps the CO2
    // settings. NOTE: the array is sized by AIR_METRIC_COUNT; adding a metric
    // to air.h changes the layout of everything after it.
    alarm_rule_t alarm_rule[AIR_METRIC_COUNT];
    bool alarm_voc_rise_enabled;  // alert on a sudden VOC jump
    uint16_t alarm_voc_rise;      // ...of this many index points
    uint8_t alarm_voc_rise_min;   // ...within this many minutes (1..10)
    // Sound pattern of the repeating alarm (see alarm_config.h for limits).
    uint16_t alarm_beep_on_ms;
    uint16_t alarm_beep_off_ms;
    uint16_t alarm_beep_hz;
    uint16_t alarm_ring_s;        // auto-silence after this many seconds
    uint16_t alarm_snooze_min;    // default of the snooze box in the panel

    // TP-Link Tapo smart plug for the printer's inline fan (fork.3). Switched
    // from the web panel only. Stored in plain text like the WiFi password.
    char tapo_host[40];  // IP address (or hostname); empty = not configured
    char tapo_user[64];  // TP-Link account email, case-sensitive
    char tapo_pass[64];

    // fork.6
    uint8_t brightness_min;   // the normal-brightness slider never goes below
                              // this (a brightness of 1 looks like a dead
                              // screen); the dimmed brightness is not limited
    uint16_t alarm_quiet_min; // quiet period after a silence (alarm_config.h)
    bool show_units;          // units next to the readings on the screen

    // fork.9
    uint8_t clock_brightness; // clock mode never dims; it stays at this level
    uint8_t default_page;     // page shown at boot: 0..4 = page index,
                              // SETTINGS_PAGE_CLOCK = clock mode
    bool large_text;          // bigger secondary values on the screen

    // fork.10: Bambu Lab printer monitoring (phase 1a). The Bambu password is
    // never stored; the access token lives under its own NVS key
    // (settings_save_bambu_token), not in this blob.
    bool printer_monitoring;  // master switch, default off: no Bambu connection at all
    uint8_t bambu_region;     // 0 = global (bambulab.com), 1 = China (bambulab.cn)
    char bambu_email[64];     // account signed in with ("" = signed out)
    char bambu_user[24];      // MQTT user name "u_<uid>", from the sign-in
    char bambu_serial[24];    // chosen printer ("" = none chosen yet)

    // fork.10.2: fan plug follows the printer (on at print start, off this
    // many minutes after it ends or after contact with it is lost)
    bool fan_follows_printer; // default off
    uint16_t fan_off_delay_min; // 0..SETTINGS_FAN_DELAY_MAX, default 15
} settings_t;

#define SETTINGS_FAN_DELAY_DEFAULT 15
#define SETTINGS_FAN_DELAY_MAX     240

#define SETTINGS_PAGE_CLOCK 6            // default_page value for clock mode
#define SETTINGS_CLOCK_BRIGHTNESS_DEFAULT 40

// Lowest value accepted for brightness_min, and its default.
#define SETTINGS_BRIGHTNESS_MIN_DEFAULT 10
#define SETTINGS_BRIGHTNESS_MIN_MAX     128

// Loads from NVS; if nothing is saved, the defaults are kept.
esp_err_t settings_load(void);
// Also copies the CO2 rule into the legacy alarm_co2_* fields.
esp_err_t settings_save(void);
settings_t *settings_get(void);

// The sensor's VOC algorithm state, under its own key: that way saving the
// settings does not overwrite it, nor the other way round. Returns
// ESP_ERR_NVS_NOT_FOUND if nothing has been saved yet.
esp_err_t settings_save_voc_state(const void *state, size_t len);
esp_err_t settings_load_voc_state(void *state, size_t len);
// fork.10: the Bambu access token (up to SETTINGS_BAMBU_TOKEN_MAX - 1
// characters), under its own key. Saving "" erases it.
#define SETTINGS_BAMBU_TOKEN_MAX 2048
esp_err_t settings_save_bambu_token(const char *token);
esp_err_t settings_load_bambu_token(char *out, size_t len);
void settings_defaults(settings_t *s);
// Clamps every alarm field to its valid range (rules via alarm_rule_sanitize,
// timings via alarm_config.h). Called after loading and before saving.
void settings_sanitize_alarms(settings_t *s);
// fork.6: everything else that needs clamping (brightness floor). Called
// wherever settings_sanitize_alarms() is.
void settings_sanitize_display(settings_t *s);

static inline bool settings_page_visible(const settings_t *s, int page)
{
    return (s->pages_mask >> page) & 1;
}
