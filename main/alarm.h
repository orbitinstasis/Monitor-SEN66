// Pure alarm logic (no ESP-IDF, no LVGL), so it can be tested on a PC.
//
// Two kinds of alarm:
//  - Threshold with hysteresis: triggers when the value reaches `on` and only
//    re-arms once it falls to `off`. Without the gap, a value hovering near
//    the limit would beep every few seconds.
//  - Rise detector: triggers when the value climbs by `rise` above the lowest
//    point seen in the last `window_s` seconds. The VOC index is relative to
//    the room's learned baseline, so a sudden jump catches a leak (printer
//    fumes, solvents) earlier than an absolute threshold does.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "air.h"

typedef enum {
    ALARM_EV_NONE = 0,
    ALARM_EV_TRIGGER,
    ALARM_EV_CLEAR,
} alarm_event_t;

typedef struct {
    bool active;
} alarm_hyst_t;

// NAN leaves the state untouched (no reading is not the same as clean air).
// Disabled clears the state silently.
alarm_event_t alarm_hyst_update(alarm_hyst_t *a, bool enabled, float value,
                                float on, float off);

#define ALARM_RISE_STEP_S 10   // one stored point every 10 s
#define ALARM_RISE_SLOTS  64   // 64 x 10 s = 640 s, enough for a 10 min window
#define ALARM_RISE_MAX_WINDOW_S ((ALARM_RISE_SLOTS - 1) * ALARM_RISE_STEP_S)

typedef struct {
    float v[ALARM_RISE_SLOTS];
    uint32_t t[ALARM_RISE_SLOTS];
    uint16_t head;    // next slot to write
    uint16_t count;   // valid slots
    uint32_t last_t;  // time of the last stored point
    bool active;
} alarm_rise_t;

void alarm_rise_reset(alarm_rise_t *r);

// `now_s` is any monotonic seconds counter. A NAN or non-positive value resets
// the detector: the Sensirion VOC index reads 0 while its algorithm warms up
// (after power-on or a fan clean), and that drop must not count as a baseline.
// Clears (re-arms) once the rise over the window falls below half of `rise`.
alarm_event_t alarm_rise_update(alarm_rise_t *r, bool enabled, float value,
                                uint32_t now_s, float rise, uint32_t window_s);

// ------------------------------------------------------------ alarm rules
// One threshold rule per metric, configurable from the web panel. `on` is the
// level that triggers the alert and `off` the level that re-arms it; `off` is
// always below `on` (alarm_rule_sanitize enforces it). Alerts are on rising
// values only: there is no "too cold" or "too dry" alert.
typedef struct {
    bool enabled;
    float on;
    float off;
} alarm_rule_t;

// Accepted range and suggested defaults for each metric's rule. The web panel
// shows these defaults in its help text, so they live in one place.
typedef struct {
    float min, max;      // accepted range for on and off
    float on, off;       // suggested defaults
    bool enabled;        // enabled by default
} alarm_limits_t;

// NULL for an invalid metric.
const alarm_limits_t *alarm_rule_limits(air_metric_t m);
void alarm_rule_default(air_metric_t m, alarm_rule_t *r);
// Clamps on/off to the metric's range, rounds them to the metric's display
// precision, replaces NAN with the defaults and makes sure off < on. Returns
// true if anything had to change.
bool alarm_rule_sanitize(air_metric_t m, alarm_rule_t *r);
