// Pure air quality logic: SEN66 metrics, thresholds, levels and colours. No
// ESP-IDF or LVGL dependencies: shared by the firmware and the desktop
// simulator, and easy to test on a PC.
#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    AIR_PM1 = 0,   // ug/m3
    AIR_PM25,      // ug/m3
    AIR_PM4,       // ug/m3
    AIR_PM10,      // ug/m3
    AIR_HUM,       // %RH
    AIR_TEMP,      // degrees C
    AIR_VOC,       // Sensirion index 1..500 (100 = typical air)
    AIR_NOX,       // Sensirion index 1..500 (1 = typical air)
    AIR_CO2,       // ppm
    // fork.10: the sound meter was removed, but AIR_NOISE STAYS in the enum:
    // settings_t.alarm_rule[] and the history are sized by AIR_METRIC_COUNT,
    // and removing it would shift every saved setting after the rule table.
    // Nothing measures it any more; use air_metric_in_use() to skip it.
    AIR_NOISE,
    AIR_METRIC_COUNT,
} air_metric_t;

// fork.10: false for metrics kept only for the settings layout (AIR_NOISE).
static inline bool air_metric_in_use(air_metric_t m) { return m != AIR_NOISE; }

// Five levels ordered best to worst + unknown.
typedef enum {
    AIR_LVL_GOOD = 0,
    AIR_LVL_FAIR,
    AIR_LVL_MODERATE,
    AIR_LVL_POOR,
    AIR_LVL_BAD,
    AIR_LVL_COUNT,
    AIR_LVL_UNKNOWN = AIR_LVL_COUNT,
} air_level_t;

typedef struct {
    float v[AIR_METRIC_COUNT]; // NAN = value not available
    bool valid;                // false until the first reading has arrived
    uint32_t age_s;            // seconds since the last good reading
} air_sample_t;

// Sets the sample to NAN / not valid.
void air_sample_clear(air_sample_t *s);

// Names. `key` is the stable identifier used in MQTT and in the web server's
// JSON; `label` and `unit_ui` are pure ASCII because LVGL's Montserrat fonts
// have no accents or micro sign.
const char *air_metric_key(air_metric_t m);
const char *air_metric_label(air_metric_t m);
const char *air_metric_unit_ui(air_metric_t m);
const char *air_metric_unit_ha(air_metric_t m); // UTF-8, for Home Assistant
int air_metric_decimals(air_metric_t m);

// Classification. For pollutants these are rising bands; for temperature and
// humidity it is the distance from the comfort range.
air_level_t air_level(air_metric_t m, float value);
const char *air_level_text(air_level_t lvl);
uint32_t air_level_color(air_level_t lvl); // 0xRRGGBB

// Worst level among CO2, PM2.5, PM10, VOC and NOx: the summary's "traffic
// light". Ignores temperature and humidity, which are comfort, not pollution.
air_level_t air_overall(const air_sample_t *s);
// Metric responsible for that worst level (so we can say "because of CO2").
air_metric_t air_overall_driver(const air_sample_t *s);

// Top of the scale for each metric's circular gauge.
float air_gauge_max(air_metric_t m);
float air_gauge_min(air_metric_t m);
