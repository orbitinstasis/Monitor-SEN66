#include "alarm.h"

#include <math.h>
#include <string.h>

alarm_event_t alarm_hyst_update(alarm_hyst_t *a, bool enabled, float value,
                                float on, float off)
{
    if (!enabled) {
        a->active = false;
        return ALARM_EV_NONE;
    }
    if (isnan(value)) return ALARM_EV_NONE;

    if (!a->active && value >= on) {
        a->active = true;
        return ALARM_EV_TRIGGER;
    }
    if (a->active && value <= off) {
        a->active = false;
        return ALARM_EV_CLEAR;
    }
    return ALARM_EV_NONE;
}

void alarm_rise_reset(alarm_rise_t *r)
{
    memset(r, 0, sizeof(*r));
}

alarm_event_t alarm_rise_update(alarm_rise_t *r, bool enabled, float value,
                                uint32_t now_s, float rise, uint32_t window_s)
{
    if (!enabled || rise <= 0 || isnan(value) || value <= 0) {
        alarm_rise_reset(r);
        return ALARM_EV_NONE;
    }
    if (window_s < ALARM_RISE_STEP_S) window_s = ALARM_RISE_STEP_S;
    if (window_s > ALARM_RISE_MAX_WINDOW_S) window_s = ALARM_RISE_MAX_WINDOW_S;

    if (r->count == 0 || now_s - r->last_t >= ALARM_RISE_STEP_S) {
        r->v[r->head] = value;
        r->t[r->head] = now_s;
        r->head = (uint16_t)((r->head + 1) % ALARM_RISE_SLOTS);
        if (r->count < ALARM_RISE_SLOTS) r->count++;
        r->last_t = now_s;
    }

    // Lowest stored point inside the window. The current value counts too,
    // so a falling value can never look like a rise.
    float lowest = value;
    for (uint16_t i = 0; i < r->count; i++) {
        if (now_s - r->t[i] <= window_s && r->v[i] < lowest) lowest = r->v[i];
    }
    const float climbed = value - lowest;

    if (!r->active && climbed >= rise) {
        r->active = true;
        return ALARM_EV_TRIGGER;
    }
    if (r->active && climbed < rise / 2) {
        r->active = false;
        return ALARM_EV_CLEAR;
    }
    return ALARM_EV_NONE;
}

// ------------------------------------------------------------ alarm rules
// Defaults, with the reasoning shown in the web panel's help:
//  - CO2 1200/1000 ppm: inside the 1000-1500 ppm band where ventilation
//    guidance says to air the room; also the upstream default.
//  - PM2.5 35/25 ug/m3: 35 is the US EPA 24-hour standard; the WHO 2021
//    24-hour guideline is stricter (15). PM1 is similar in size and level.
//  - PM4 and PM10 50/40: 50 is the UK daily PM10 objective (WHO 2021: 45).
//  - VOC 250/150: Sensirion index, 100 = the room's normal; 250 is where this
//    firmware's "moderate" band ends.
//  - NOx 150/100: Sensirion index, 1 = normal; above 150 is "poor" here.
//  - Temperature, humidity and noise are comfort, not pollution, so they are
//    off by default.
static const alarm_limits_t k_limits[AIR_METRIC_COUNT] = {
    [AIR_PM1]   = {1, 1000, 35, 25, false},
    [AIR_PM25]  = {1, 1000, 35, 25, true},
    [AIR_PM4]   = {1, 1000, 50, 40, false},
    [AIR_PM10]  = {1, 1000, 50, 40, false},
    [AIR_HUM]   = {1, 100, 70, 65, false},
    [AIR_TEMP]  = {-10, 60, 28, 27, false},
    [AIR_VOC]   = {1, 500, 250, 150, true},
    [AIR_NOX]   = {1, 500, 150, 100, false},
    [AIR_CO2]   = {400, 5000, 1200, 1000, true},
    [AIR_NOISE] = {30, 130, 75, 70, false},
};

const alarm_limits_t *alarm_rule_limits(air_metric_t m)
{
    if ((int)m < 0 || m >= AIR_METRIC_COUNT) return NULL;
    return &k_limits[m];
}

void alarm_rule_default(air_metric_t m, alarm_rule_t *r)
{
    const alarm_limits_t *l = alarm_rule_limits(m);
    if (!l) { r->enabled = false; r->on = r->off = 0; return; }
    r->enabled = l->enabled;
    r->on = l->on;
    r->off = l->off;
}

static float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

bool alarm_rule_sanitize(air_metric_t m, alarm_rule_t *r)
{
    const alarm_limits_t *l = alarm_rule_limits(m);
    if (!l) return false;
    const alarm_rule_t before = *r;
    const float k = air_metric_decimals(m) ? 10.0f : 1.0f;
    const float step = 1.0f / k;
    const float gap = l->on - l->off; // default hysteresis gap

    if (isnan(r->on) || isinf(r->on)) r->on = l->on;
    if (isnan(r->off) || isinf(r->off)) r->off = l->off;
    r->on = roundf(clampf(r->on, l->min + step, l->max) * k) / k;
    r->off = roundf(clampf(r->off, l->min, l->max) * k) / k;
    if (r->off >= r->on) {
        // Equal or reversed would trigger and clear in the same sample.
        r->off = roundf(clampf(r->on - gap, l->min, l->max) * k) / k;
        if (r->off >= r->on) r->off = r->on - step;
    }
    return r->enabled != before.enabled || r->on != before.on || r->off != before.off;
}
