#include "air.h"

#include <math.h>
#include <stddef.h>

// Classification bands -------------------------------------------------
//
// Pollutants: four boundaries -> five levels (GOOD..VERY POOR).
//   CO2      classic ventilation traffic light (DIN EN 13779 / indoor
//            ventilation recommendations).
//   PM       inspired by the European Air Quality Index (EAQI).
//   VOC/NOx  Sensirion's own indices; 100 (VOC) and 1 (NOx) are the
//            "typical air" reference the sensor learns.
//
// Comfort (temperature and humidity): ideal range + symmetric margins,
// classified by distance from the range, not by "higher is worse".

typedef struct {
    bool comfort;
    float b[4];      // rising boundaries (pollutants)
    float ideal_lo;  // ideal range (comfort)
    float ideal_hi;
    float step;      // width of each band outside the ideal (comfort)
} band_t;

static const band_t k_bands[AIR_METRIC_COUNT] = {
    [AIR_PM1]  = {.b = {10, 20, 25, 50}},
    [AIR_PM25] = {.b = {10, 20, 25, 50}},
    [AIR_PM4]  = {.b = {20, 40, 50, 100}},
    [AIR_PM10] = {.b = {20, 40, 50, 100}},
    [AIR_VOC]  = {.b = {150, 250, 400, 450}},
    [AIR_NOX]  = {.b = {20, 150, 300, 400}},
    [AIR_CO2]  = {.b = {800, 1000, 1400, 2000}},
    // Noise in dB: library, conversation, street, annoying.
    [AIR_NOISE] = {.b = {45, 55, 65, 75}},
    [AIR_HUM]  = {.comfort = true, .ideal_lo = 40, .ideal_hi = 60, .step = 10},
    [AIR_TEMP] = {.comfort = true, .ideal_lo = 19, .ideal_hi = 25, .step = 3},
};

// Metrics that feed the overall traffic light, from most to least priority
// when levels are equal (so we can say which one is driving it).
static const air_metric_t k_overall[] = {AIR_CO2, AIR_PM25, AIR_PM10, AIR_VOC, AIR_NOX};

void air_sample_clear(air_sample_t *s)
{
    for (int i = 0; i < AIR_METRIC_COUNT; i++) s->v[i] = NAN;
    s->valid = false;
    s->age_s = 0;
}

const char *air_metric_key(air_metric_t m)
{
    switch (m) {
    case AIR_PM1:  return "pm1";
    case AIR_PM25: return "pm25";
    case AIR_PM4:  return "pm4";
    case AIR_PM10: return "pm10";
    case AIR_HUM:  return "humidity";
    case AIR_TEMP: return "temperature";
    case AIR_VOC:  return "voc";
    case AIR_NOX:  return "nox";
    case AIR_CO2:  return "co2";
    case AIR_NOISE: return "noise";
    default:       return "?";
    }
}

const char *air_metric_label(air_metric_t m)
{
    switch (m) {
    case AIR_PM1:  return "PM1.0";
    case AIR_PM25: return "PM2.5";
    case AIR_PM4:  return "PM4.0";
    case AIR_PM10: return "PM10";
    case AIR_HUM:  return "Humidity";
    case AIR_TEMP: return "Temperature";
    case AIR_VOC:  return "VOC";
    case AIR_NOX:  return "NOx";
    case AIR_CO2:  return "CO2";
    case AIR_NOISE: return "Noise";
    default:       return "?";
    }
}

const char *air_metric_unit_ui(air_metric_t m)
{
    switch (m) {
    case AIR_PM1: case AIR_PM25: case AIR_PM4: case AIR_PM10: return "ug/m3";
    case AIR_HUM:  return "%";
    case AIR_TEMP: return "C";
    case AIR_VOC: case AIR_NOX: return "idx";
    case AIR_CO2:  return "ppm";
    case AIR_NOISE: return "dB";
    default:       return "";
    }
}

const char *air_metric_unit_ha(air_metric_t m)
{
    switch (m) {
    case AIR_PM1: case AIR_PM25: case AIR_PM4: case AIR_PM10: return "µg/m³";
    case AIR_HUM:  return "%";
    case AIR_TEMP: return "°C";
    case AIR_VOC: case AIR_NOX: return "";
    case AIR_CO2:  return "ppm";
    case AIR_NOISE: return "dB";
    default:       return "";
    }
}

int air_metric_decimals(air_metric_t m)
{
    switch (m) {
    case AIR_CO2: case AIR_VOC: case AIR_NOX: case AIR_NOISE: return 0;
    default: return 1;
    }
}

air_level_t air_level(air_metric_t m, float value)
{
    if (m < 0 || m >= AIR_METRIC_COUNT || isnan(value)) return AIR_LVL_UNKNOWN;
    const band_t *b = &k_bands[m];

    if (b->comfort) {
        float d = 0;
        if (value < b->ideal_lo) d = b->ideal_lo - value;
        else if (value > b->ideal_hi) d = value - b->ideal_hi;
        if (d <= 0) return AIR_LVL_GOOD;
        int n = (int)(d / b->step) + 1; // 1 step outside -> FAIR
        if (n >= AIR_LVL_BAD) return AIR_LVL_BAD;
        return (air_level_t)n;
    }

    for (int i = 0; i < 4; i++) {
        if (value < b->b[i]) return (air_level_t)i;
    }
    return AIR_LVL_BAD;
}

const char *air_level_text(air_level_t lvl)
{
    switch (lvl) {
    case AIR_LVL_GOOD:     return "GOOD";
    case AIR_LVL_FAIR:     return "FAIR";
    case AIR_LVL_MODERATE: return "MODERATE";
    case AIR_LVL_POOR:     return "POOR";
    case AIR_LVL_BAD:      return "VERY POOR";
    default:               return "---";
    }
}

uint32_t air_level_color(air_level_t lvl)
{
    switch (lvl) {
    case AIR_LVL_GOOD:     return 0x22c55e; // green
    case AIR_LVL_FAIR:     return 0xa3e635; // lime
    case AIR_LVL_MODERATE: return 0xfacc15; // yellow
    case AIR_LVL_POOR:     return 0xf97316; // orange
    case AIR_LVL_BAD:      return 0xef4444; // red
    default:               return 0x475569; // grey
    }
}

air_level_t air_overall(const air_sample_t *s)
{
    air_level_t worst = AIR_LVL_UNKNOWN;
    for (size_t i = 0; i < sizeof(k_overall) / sizeof(k_overall[0]); i++) {
        air_level_t l = air_level(k_overall[i], s->v[k_overall[i]]);
        if (l == AIR_LVL_UNKNOWN) continue;
        if (worst == AIR_LVL_UNKNOWN || l > worst) worst = l;
    }
    return worst;
}

air_metric_t air_overall_driver(const air_sample_t *s)
{
    air_level_t worst = AIR_LVL_UNKNOWN;
    air_metric_t driver = AIR_CO2;
    for (size_t i = 0; i < sizeof(k_overall) / sizeof(k_overall[0]); i++) {
        air_metric_t m = k_overall[i];
        air_level_t l = air_level(m, s->v[m]);
        if (l == AIR_LVL_UNKNOWN) continue;
        // ">" and not ">=": on a tie the first one in k_overall wins
        if (worst == AIR_LVL_UNKNOWN || l > worst) { worst = l; driver = m; }
    }
    return driver;
}

float air_gauge_min(air_metric_t m)
{
    switch (m) {
    case AIR_CO2:  return 400;   // outdoor air is already there
    case AIR_NOISE: return 30;  // it never gets below this: the fan sets the floor
    case AIR_TEMP: return 0;
    default:       return 0;
    }
}

float air_gauge_max(air_metric_t m)
{
    switch (m) {
    case AIR_PM1: case AIR_PM25:  return 60;
    case AIR_PM4: case AIR_PM10:  return 120;
    case AIR_HUM:  return 100;
    case AIR_TEMP: return 40;
    case AIR_VOC: case AIR_NOX: return 500;
    case AIR_CO2:  return 2400;
    case AIR_NOISE: return 90;
    default:       return 100;
    }
}
