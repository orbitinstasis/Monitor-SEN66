#include "ui.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "lvgl.h"
#include "fonts/fonts.h"
#include "i18n.h"
#include "version.h"   // plain #defines, no ESP-IDF

#define SCR_W 466
#define SCR_H 466
#define CHART_POINTS 60

// Margin so nothing falls on the curved edge of the round panel.
#define EDGE 34

// Diameter of the large rings. It used to be 322 to leave room at the top for
// the time and network status; now those go INSIDE the ring, so the arc can go
// almost to the edge. fork.7: 380 -> 448 (owner, 10-12-2026: the case does not
// cover the glass, and at 380 the 430 px charts poked out past the ends of
// the arc). fork.7.1: 448 -> 460, once the 6 px panel offset was fixed (the
// pages sat off-centre, so 448 looked both small and lopsided). 460 leaves
// 3 px to the 466 px glass; keep it even (2 px rule).
#define RING_D 460

// fork.7: charts on the ring pages are 340 px wide (were 430). The chart band
// is y = +55..+145; at y = +145 the arc's outer edge (radius 224) is
// sqrt(224^2 - 145^2) = ~170 px from the centre, so a 340 px chart never
// shows outside the ring. Pages without a ring (gases, climate) keep 430.
#define RING_CHART_W 340

// Usable space inside the ring: outer radius minus the arc thickness. All page
// coordinates derive from this.
#define RING_INNER_R ((RING_D) / 2 - 22)

// fork.10: the noise page (page 5) was removed; bit 5 of pages_mask stays
// reserved so the bits of saved masks do not move.
enum { PAGE_SUMMARY = 0, PAGE_CO2, PAGE_PM, PAGE_GAS, PAGE_CLIMATE };

// Reusable circular gauge: 270-degree arc + value + unit.
typedef struct {
    lv_obj_t *arc;
    lv_obj_t *value;
    lv_obj_t *unit;
    lv_obj_t *caption;
} gauge_t;

static air_history_t *s_hist;
static ui_config_t s_cfg;
// fork.9: shared by the pages, the panel and clock mode
#define TAP_MAX_MOVE  20       // more than this is not a tap
static lv_point_t s_press_pt;
static bool s_press_ignored;   // the press woke the screen / idle view / alarm
static bool s_alarm_on;        // banner visible (set by ui_set_alarm)
static bool s_clock_on;        // clock mode showing
static bool s_sleep_on;        // fork.10: sleep view showing (clock view, no readings)
static void (*s_set_brightness)(uint8_t);

static lv_obj_t *s_tv;
static lv_obj_t *s_status_time;
static lv_obj_t *s_status_msg;
static lv_obj_t *s_status_net;
static lv_obj_t *s_status_bat;

// Idle view: when nothing is touched, the screen dims and shows ALL the
// quantities at a glance. It is a separate panel on top of the tileview, not
// another page: that way it is not part of the swiping, and on wake you return
// exactly to where you were.
static lv_obj_t *s_idle_panel;
static lv_obj_t *s_idle_val[AIR_METRIC_COUNT];
static lv_obj_t *s_idle_level;
static lv_obj_t *s_idle_ip;
static bool s_idle_shown;
static lv_obj_t *s_dots[UI_PAGE_COUNT];

// page -> tileview column (-1 if that page is hidden)
static int s_page_col[UI_PAGE_COUNT];
static int s_col_page[UI_PAGE_COUNT];
static int s_cols;
static int s_cur_col;

static gauge_t s_g_summary, s_g_co2, s_g_pm, s_g_voc, s_g_nox;
static lv_obj_t *s_sum_center, *s_sum_sub;
static lv_obj_t *s_sum_name[4], *s_sum_val[4];
static lv_obj_t *s_pm_level, *s_pm_name[3], *s_pm_val[3];
static lv_obj_t *s_co2_level, *s_co2_chart;
static lv_chart_series_t *s_co2_ser;
static lv_obj_t *s_pm_chart;
// fork.9: four PM series. Slot 0 is drawn on top (lv_chart draws its series
// from last to first), so slot 0 always carries the FOCUSED metric in full
// colour and the other three go in slots 1..3, dimmed. Refocusing only
// changes which metric goes in which slot.
static lv_chart_series_t *s_pm_slot[4];
static lv_obj_t *s_pm_dot[4];   // hue dot beside each name, by PM_M index
static int s_pm_focus = 1;      // index into PM_M; PM2.5 at boot
static lv_obj_t *s_cl_temp, *s_cl_hum, *s_cl_chart;
static lv_chart_series_t *s_cl_ser, *s_cl_ser_hum;
static lv_obj_t *s_gas_chart;
static lv_chart_series_t *s_gas_ser_voc, *s_gas_ser_nox;

static uint32_t s_idle_s;
static bool s_dimmed;
static bool s_on_battery;
#define UI_BATTERY_TIMEOUT_S 30
static air_sample_t s_last;

// fork.9 large text (owner's "small" is today's sizes): secondary values
// 22 -> 28 px, small names and captions 14 -> 16 px. Applied when the pages
// are built, so changing it needs a restart.
static const lv_font_t *val_font(void) { return s_cfg.large_text ? &ui_font_28 : &ui_font_22; }
static const lv_font_t *name_font(void) { return s_cfg.large_text ? &ui_font_16 : &ui_font_14; }

#define UI_CLOCK_BATTERY_OFF_S 180 // fork.9.1: clock mode on battery

// fork.9: clock mode has its own level and never dims.
static uint8_t current_brightness(void)
{
    return s_clock_on ? s_cfg.clock_brightness : s_cfg.brightness;
}

// ------------------------------------------------------------------ helpers
static lv_color_t col(uint32_t rgb) { return lv_color_hex(rgb); }

// ---- no-op filters for the 1 Hz refresh
// LVGL invalidates (marks for redraw) an object every time its text or a
// style is set, even to the value it already has. ui_update() sets every
// label on every page once a second, so without these the panel redrew far
// more than what changed. They only skip a call when the result would be
// identical, so behaviour does not change.
static bool same_color(lv_color_t a, lv_color_t b)
{
    return a.red == b.red && a.green == b.green && a.blue == b.blue;
}

static void label_text(lv_obj_t *l, const char *txt)
{
    if (!txt) { lv_label_set_text(l, NULL); return; } // NULL = LVGL's "refresh"
    const char *cur = lv_label_get_text(l);
    if (cur && strcmp(cur, txt) == 0) return;
    lv_label_set_text(l, txt);
}

// Only for the MAIN part (selector 0), which is all the update code uses.
static void text_color(lv_obj_t *o, lv_color_t c)
{
    if (same_color(lv_obj_get_style_text_color(o, LV_PART_MAIN), c)) return;
    lv_obj_set_style_text_color(o, c, 0);
}

static void arc_color(lv_obj_t *arc, lv_color_t c)
{
    if (same_color(lv_obj_get_style_arc_color(arc, LV_PART_INDICATOR), c)) return;
    lv_obj_set_style_arc_color(arc, c, LV_PART_INDICATOR);
}

// Charts are rebuilt from the history (60 points each, five charts), which
// only gains a point once a minute. Refresh them when a new slot starts, and
// at least every CHART_REFRESH_TICKS calls in case the current slot's
// running average is part of the series.
#define CHART_REFRESH_TICKS 10

static void fmt_value(char *buf, size_t len, air_metric_t m, float v)
{
    if (isnan(v)) { snprintf(buf, len, "--"); return; }
    int dec = air_metric_decimals(m);
    // From 100 up the decimal is noise (PM accuracy is +-5 ug/m3 +5 %) and it
    // costs the width the unit now needs next to the number.
    if (fabsf(v) >= 100.0f) dec = 0;
    snprintf(buf, len, "%.*f", dec, v);
}

static lv_obj_t *plain(lv_obj_t *parent)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    // fork.7.1: not clickable, so presses fall through to the page. A press on
    // a clickable child never reached on_tile_pressed, the swipe distance was
    // measured from a stale point and short swipes snapped back ("sometimes").
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, col(color), 0);
    lv_label_set_text(l, "");
    return l;
}

// fork.8: every unit label the units toggle hides, so the swipe-down panel
// can flip them live. Climate's "C"/"%" and the summary gauge's unit (always
// hidden) are not in it.
#define MAX_UNITS 32
static lv_obj_t *s_units[MAX_UNITS];
static int s_n_units;

static void unit_register(lv_obj_t *u)
{
    if (s_n_units < MAX_UNITS) s_units[s_n_units++] = u;
    if (!s_cfg.show_units) lv_obj_add_flag(u, LV_OBJ_FLAG_HIDDEN);
}

static void unit_unregister(lv_obj_t *u)
{
    for (int i = 0; i < s_n_units; i++)
        if (s_units[i] == u) { s_units[i] = s_units[--s_n_units]; return; }
}

// Number with its unit beside it: the number in `font`, the unit smaller and
// grey, bottoms aligned. A flex row sized to its content and centred at
// (dx, dy), so the pair stays centred when the number changes width with no
// realign by hand. Returns the number label; *row_out gets the row (to hide
// or style the pair as one).
static lv_obj_t *value_unit_create(lv_obj_t *parent, const lv_font_t *font,
                                   const char *unit, int dx, int dy,
                                   lv_obj_t **row_out)
{
    lv_obj_t *row = plain(parent);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END,
                          LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_column(row, 3, 0);
    lv_obj_align(row, LV_ALIGN_CENTER, dx, dy);
    lv_obj_t *num = make_label(row, font, 0xffffff);
    // A lone capital "C" at 14 px next to 22 px digits reads as a lowercase
    // "c" (owner, 10-12-2026): temperature's unit gets 16 px. The fonts have
    // no degree sign.
    const bool is_temp = unit && strcmp(unit, "C") == 0;
    lv_obj_t *u = make_label(row, is_temp ? &ui_font_16 : &ui_font_14, 0x94a3b8);
    lv_label_set_text(u, unit);
    // Units toggle (web setting, fork.6). Hidden children take no space in a
    // flex row, so the number stays centred on its own.
    unit_register(u);
    // the 14 px line sits a hair low against the bigger font's descender
    lv_obj_set_style_pad_bottom(u, 1, 0);
    if (row_out) *row_out = row;
    return num;
}

// Secondary value: small label with the name on top and the number with its
// unit
// below (owner asked for units on every reading, 09-12-2026; before, the unit
// sat in the name label or was missing).
static void mini_create(lv_obj_t *parent, lv_obj_t **name, lv_obj_t **value,
                        int dx, int dy, const lv_font_t *font_value,
                        const char *unit, lv_obj_t **row_out)
{
    *name = make_label(parent, &ui_font_14, 0x64748b);
    lv_obj_set_style_text_align(*name, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(*name, LV_ALIGN_CENTER, dx, dy);
    *value = value_unit_create(parent, font_value, unit, dx, dy + 22, row_out);
}

static void gauge_create(gauge_t *g, lv_obj_t *parent, int size, int thickness,
                         const lv_font_t *font_value, const lv_font_t *font_small)
{
    g->arc = lv_arc_create(parent);
    lv_obj_set_size(g->arc, size, size);
    lv_obj_center(g->arc);
    lv_arc_set_rotation(g->arc, 0);
    lv_arc_set_bg_angles(g->arc, 135, 45); // 270 degrees, gap at the bottom
    lv_arc_set_range(g->arc, 0, 1000);
    lv_arc_set_value(g->arc, 0);
    lv_obj_remove_style(g->arc, NULL, LV_PART_KNOB);
    lv_obj_remove_flag(g->arc, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_arc_width(g->arc, thickness, LV_PART_MAIN);
    // The indicator, thinner than the track: that way a small value reads as
    // the start of a fill inside a groove and not as a loose blob, which is
    // what happened with both at the same thickness.
    lv_obj_set_style_arc_width(g->arc, thickness > 16 ? thickness - 8 : thickness - 4,
                               LV_PART_INDICATOR);
    lv_obj_set_style_arc_color(g->arc, col(0x1e293b), LV_PART_MAIN);
    lv_obj_set_style_arc_color(g->arc, col(0x22c55e), LV_PART_INDICATOR);
    lv_obj_set_style_arc_rounded(g->arc, true, LV_PART_INDICATOR);

    g->value = make_label(parent, font_value, 0xffffff);
    lv_obj_align(g->value, LV_ALIGN_CENTER, 0, -10);
    g->unit = make_label(parent, font_small, 0x94a3b8);
    lv_obj_align_to(g->unit, g->value, LV_ALIGN_OUT_BOTTOM_MID, 0, 2);
    unit_register(g->unit); // fork.6 toggle, live since fork.8
    g->caption = make_label(parent, font_small, 0x64748b);
    lv_obj_align(g->caption, LV_ALIGN_CENTER, 0, -size / 2 + thickness + 22);
}

// Returns true when the value text changed, so callers only re-position the
// labels when their width may have changed.
static bool gauge_update(gauge_t *g, air_metric_t m, float v)
{
    const air_level_t lvl = air_level(m, v);
    arc_color(g->arc, col(air_level_color(lvl)));

    const float lo = air_gauge_min(m), hi = air_gauge_max(m);
    int32_t pos = 0;
    if (!isnan(v) && hi > lo) {
        float f = (v - lo) / (hi - lo);
        if (f < 0) f = 0;
        if (f > 1) f = 1;
        pos = (int32_t)(f * 1000.0f);
    }
    lv_arc_set_value(g->arc, pos);

    char buf[16];
    fmt_value(buf, sizeof(buf), m, v);
    const char *cur = lv_label_get_text(g->value);
    const bool changed = !cur || strcmp(cur, buf) != 0;
    label_text(g->value, buf);
    label_text(g->unit, air_metric_unit_ui(m));
    label_text(g->caption, i18n_metric(m));
    // the value changes width: realign the unit below
    if (changed) lv_obj_align_to(g->unit, g->value, LV_ALIGN_OUT_BOTTOM_MID, 0, 2);
    return changed;
}

static void chart_create(lv_obj_t **out_chart, lv_chart_series_t **out_ser,
                         lv_obj_t *parent, int w, int h, uint32_t color)
{
    lv_obj_t *c = lv_chart_create(parent);
    lv_obj_remove_flag(c, LV_OBJ_FLAG_CLICKABLE); // fork.7.1: see plain()
    lv_obj_set_size(c, w, h);
    lv_chart_set_type(c, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(c, CHART_POINTS);
    lv_chart_set_div_line_count(c, 0, 0); // no grid: just the line
    lv_chart_set_update_mode(c, LV_CHART_UPDATE_MODE_SHIFT);
    lv_obj_set_style_bg_opa(c, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(c, 0, 0);
    lv_obj_set_style_pad_all(c, 0, 0);
    lv_obj_set_style_line_color(c, col(0x1e293b), LV_PART_MAIN);
    lv_obj_set_style_line_width(c, 2, LV_PART_ITEMS);
    lv_obj_set_style_width(c, 0, LV_PART_INDICATOR);  // no points
    lv_obj_set_style_height(c, 0, LV_PART_INDICATOR);
    *out_ser = lv_chart_add_series(c, col(color), LV_CHART_AXIS_PRIMARY_Y);
    *out_chart = c;
}

// Second curve on the same chart, with its own vertical scale: used to overlay
// quantities with different ranges (temperature and humidity).
static lv_chart_series_t *chart_add_secondary(lv_obj_t *c, uint32_t color)
{
    return lv_chart_add_series(c, col(color), LV_CHART_AXIS_SECONDARY_Y);
}

// Copies the history window into the series, with gaps where there is no data.
static void chart_refresh_axis(lv_obj_t *chart, lv_chart_series_t *ser,
                               air_metric_t m, lv_chart_axis_t axis)
{
    if (!s_hist) return;
    const uint32_t span = (uint32_t)s_cfg.chart_span_min * 60;

    float pts[CHART_POINTS];
    air_history_series(s_hist, m, span, pts, CHART_POINTS);

    float lo, hi;
    if (!air_history_range(s_hist, m, span, &lo, &hi)) {
        lo = air_gauge_min(m);
        hi = air_gauge_max(m);
    }
    // lv_chart works with integers: for metrics with decimals (temperature
    // moves in tenths) we scale x10, or the curve comes out stepped.
    const float k = air_metric_decimals(m) ? 10.0f : 1.0f;

    // 10% margin and a minimum so a flat line does not end up stuck to the
    // edge
    float pad = (hi - lo) * 0.1f;
    if (pad < 0.5f) pad = 0.5f;
    lv_chart_set_range(chart, axis,
                       (int32_t)floorf((lo - pad) * k),
                       (int32_t)ceilf((hi + pad) * k));

    for (int i = 0; i < CHART_POINTS; i++) {
        lv_chart_set_value_by_id(chart, ser, i,
                                 isnan(pts[i]) ? LV_CHART_POINT_NONE
                                               : (int32_t)lrintf(pts[i] * k));
    }
}

static void chart_refresh(lv_obj_t *chart, lv_chart_series_t *ser, air_metric_t m)
{
    chart_refresh_axis(chart, ser, m, LV_CHART_AXIS_PRIMARY_Y);
}

// -------------------------------------------------------------------- pages
static void build_summary(lv_obj_t *tile)
{
    gauge_create(&s_g_summary, tile, RING_D, 22,
                 &ui_font_28, &ui_font_16);
    // on the summary the centre holds text, not a number
    lv_obj_add_flag(s_g_summary.value, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_g_summary.unit, LV_OBJ_FLAG_HIDDEN);
    unit_unregister(s_g_summary.unit); // fork.8: stays hidden whatever the toggle
    lv_obj_add_flag(s_g_summary.caption, LV_OBJ_FLAG_HIDDEN);
    // This ring does not measure: it is the traffic light and is painted full.
    // We give the indicator back the track's thickness, or when full the
    // background shows around the outside and looks like a drawing glitch.
    lv_obj_set_style_arc_width(s_g_summary.arc, 22, LV_PART_INDICATOR);

    s_sum_center = make_label(tile, &ui_font_28, 0xffffff);
    lv_obj_align(s_sum_center, LV_ALIGN_CENTER, 0, -66);
    s_sum_sub = make_label(tile, &ui_font_16, 0x94a3b8);
    lv_obj_align(s_sum_sub, LV_ALIGN_CENTER, 0, -32);

    // 2x2 grid of secondary values. With the ring at 380 the free space has
    // radius 168, and at y=+101 there are 134 px each side, plenty of room to
    // spread them further apart than before.
    static const int dx[4] = {-84, 84, -84, 84}; // fork.7: +-74 -> +-84 (ring 448)
    static const int dy[4] = {8, 8, 68, 68};
    static const air_metric_t m[4] = {AIR_CO2, AIR_PM25, AIR_TEMP, AIR_HUM};
    for (int i = 0; i < 4; i++) {
        mini_create(tile, &s_sum_name[i], &s_sum_val[i], dx[i], dy[i],
                    val_font(), air_metric_unit_ui(m[i]), NULL);
    }
}

static void build_co2(lv_obj_t *tile)
{
    // The chart goes FIRST so it sits below everything else: it crosses the
    // screen edge to edge and the ring and number are painted on top. The ring
    // covers it where it crosses, so the line seems to pass underneath and
    // come out at both edges.
    chart_create(&s_co2_chart, &s_co2_ser, tile, RING_CHART_W, 90, 0x38bdf8);
    lv_obj_align(s_co2_chart, LV_ALIGN_CENTER, 0, 100);

    gauge_create(&s_g_co2, tile, RING_D, 22,
                 &ui_font_48, &ui_font_16);
    lv_obj_align(s_g_co2.value, LV_ALIGN_CENTER, 0, -44);
    lv_obj_align(s_g_co2.caption, LV_ALIGN_CENTER, 0, -96);

    s_co2_level = make_label(tile, &ui_font_22, 0xffffff);
    lv_obj_align(s_co2_level, LV_ALIGN_CENTER, 0, 26);
}

// Teal: the other series colours are already taken (CO2 blue, VOC violet, NOx
// light blue, noise amber).
#define PM_COL 0x2dd4bf

// fork.9 (owner, 10-12-2026): all four PM curves on one chart, tap a value to
// focus its curve. One hue per size (PM2.5 keeps the old teal), the others
// dimmed toward the black background, since lv_chart series colours have no
// alpha. One shared vertical scale, so heights compare honestly. The numbers
// keep their traffic-light colours (owner); the hue is shown by a small dot
// beside each name, and the focused name takes its hue.
static const air_metric_t PM_M[4] = {AIR_PM1, AIR_PM25, AIR_PM4, AIR_PM10};
static const uint32_t PM_HUE[4] = {0x60a5fa, PM_COL, 0xc084fc, 0xf472b6};
#define PM_NAME_COL 0x64748b

static uint32_t pm_dim(uint32_t c) // ~35 % of the hue, rest black
{
    const uint32_t r = ((c >> 16) & 0xFF) * 35 / 100, g = ((c >> 8) & 0xFF) * 35 / 100,
                   b = (c & 0xFF) * 35 / 100;
    return (r << 16) | (g << 8) | b;
}

// PM_M index -> the label naming it (the ring caption for PM2.5)
static lv_obj_t *pm_name_obj(int k)
{
    switch (k) {
    case 0: return s_pm_name[0];
    case 1: return s_g_pm.caption;
    case 2: return s_pm_name[1];
    default: return s_pm_name[2];
    }
}

static void pm_chart_refresh(void)
{
    if (!s_hist || !s_pm_chart) return;
    const uint32_t span = (uint32_t)s_cfg.chart_span_min * 60;
    float lo = INFINITY, hi = -INFINITY;
    for (int k = 0; k < 4; k++) {
        float l, h;
        if (air_history_range(s_hist, PM_M[k], span, &l, &h)) {
            if (l < lo) lo = l;
            if (h > hi) hi = h;
        }
    }
    if (!(hi >= lo)) { lo = air_gauge_min(AIR_PM25); hi = air_gauge_max(AIR_PM25); }
    float pad = (hi - lo) * 0.1f;
    if (pad < 0.5f) pad = 0.5f;
    const float k10 = 10.0f; // PM has a decimal: x10, see chart_refresh_axis
    lv_chart_set_range(s_pm_chart, LV_CHART_AXIS_PRIMARY_Y,
                       (int32_t)floorf((lo - pad) * k10), (int32_t)ceilf((hi + pad) * k10));
    float pts[CHART_POINTS];
    int slot = 0;
    for (int pass = 0; pass < 2; pass++) {       // focused first, then the rest
        for (int k = 0; k < 4; k++) {
            if ((pass == 0) != (k == s_pm_focus)) continue;
            lv_chart_series_t *ser = s_pm_slot[slot++];
            lv_chart_set_series_color(s_pm_chart, ser,
                                      col(pass == 0 ? PM_HUE[k] : pm_dim(PM_HUE[k])));
            air_history_series(s_hist, PM_M[k], span, pts, CHART_POINTS);
            for (int i = 0; i < CHART_POINTS; i++)
                lv_chart_set_value_by_id(s_pm_chart, ser, i,
                    isnan(pts[i]) ? LV_CHART_POINT_NONE : (int32_t)lrintf(pts[i] * k10));
        }
    }
    lv_chart_refresh(s_pm_chart);
}

static void pm_focus_apply(void)
{
    for (int k = 0; k < 4; k++) {
        lv_obj_t *n = pm_name_obj(k);
        if (n) lv_obj_set_style_text_color(n, col(k == s_pm_focus ? PM_HUE[k] : PM_NAME_COL), 0);
    }
    pm_chart_refresh();
}

static bool pm_tap(const lv_point_t *p)
{
    if (s_page_col[PAGE_PM] < 0 || s_cur_col != s_page_col[PAGE_PM]) return false;
    const int x = p->x - SCR_W / 2, y = p->y - SCR_H / 2; // from the centre
    int k = -1;
    // the big PM2.5 number and its caption
    if (x > -95 && x < 95 && y > -116 && y < -6) k = 1;
    // the three minis (name at +64, value row at +86)
    static const int dx[3] = {-112, 0, 112};
    static const int km[3] = {0, 2, 3};
    for (int i = 0; i < 3 && k < 0; i++)
        if (x > dx[i] - 55 && x < dx[i] + 55 && y > 50 && y < 110) k = km[i];
    if (k < 0) return false;
    if (k != s_pm_focus) { // tapping the focused one does nothing (owner)
        s_pm_focus = k;
        pm_focus_apply();
    }
    return true;
}

int ui_debug_pm_focus(void) { return s_pm_focus; }

static lv_obj_t *pm_dot(lv_obj_t *tile, lv_obj_t *beside, uint32_t hue)
{
    lv_obj_t *d = plain(tile);
    lv_obj_set_size(d, 8, 8);
    lv_obj_set_style_radius(d, 4, 0);
    lv_obj_set_style_bg_color(d, col(hue), 0);
    lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
    lv_obj_align_to(d, beside, LV_ALIGN_OUT_LEFT_MID, -3, 0);
    return d;
}

static void build_pm(lv_obj_t *tile)
{
    // The chart FIRST and full-bleed, so it sits below the ring.
    lv_chart_series_t *first;
    chart_create(&s_pm_chart, &first, tile, RING_CHART_W, 90, PM_COL);
    s_pm_slot[0] = first;
    for (int i = 1; i < 4; i++)
        s_pm_slot[i] = lv_chart_add_series(s_pm_chart, col(PM_COL), LV_CHART_AXIS_PRIMARY_Y);
    lv_obj_align(s_pm_chart, LV_ALIGN_CENTER, 0, 100);

    // Same visual grammar as CO2: ring and big number. They used to be four
    // identical bars in 16 px text, with no hierarchy and leaving the bottom
    // third empty. PM2.5 is the one that matters for health, so it takes the
    // centre and the other three accompany it.
    gauge_create(&s_g_pm, tile, RING_D, 22,
                 &ui_font_48, &ui_font_16);
    lv_obj_align(s_g_pm.value, LV_ALIGN_CENTER, 0, -48);
    label_text(s_g_pm.caption, i18n_metric(AIR_PM25)); // now, so the dot can align
    lv_obj_align(s_g_pm.caption, LV_ALIGN_CENTER, 0, -100);

    s_pm_level = make_label(tile, &ui_font_22, 0xffffff);
    lv_obj_align(s_pm_level, LV_ALIGN_CENTER, 0, 22);

    // fork.7: +-95 -> +-112, the wider ring leaves room (inner radius 202:
    // at y = +86 the free half-width is ~176 px).
    static const int dx[3] = {-112, 0, 112};
    static const air_metric_t pm_other[3] = {AIR_PM1, AIR_PM4, AIR_PM10};
    for (int i = 0; i < 3; i++) {
        lv_obj_t *row;
        mini_create(tile, &s_pm_name[i], &s_pm_val[i], dx[i], 64,
                    val_font(), air_metric_unit_ui(pm_other[i]), &row);
        label_text(s_pm_name[i], i18n_metric(pm_other[i]));
        lv_obj_align(s_pm_name[i], LV_ALIGN_CENTER, dx[i], 64);
        // The three numbers fall INSIDE the chart band (+55..+145), so without
        // this the curve would strike through them. Opaque background in the
        // screen colour, and the line passes behind and peeks through the
        // gaps, as the gases page notice does.
        // (the row carries number and unit, so it gets the background)
        for (lv_obj_t *o = s_pm_name[i]; o; o = (o == s_pm_name[i]) ? row : NULL) {
            lv_obj_set_style_bg_color(o, col(0x000000), 0);
            lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
            lv_obj_set_style_pad_hor(o, 5, 0);
        }
    }
    for (int k = 0; k < 4; k++) s_pm_dot[k] = pm_dot(tile, pm_name_obj(k), PM_HUE[k]);
    pm_focus_apply();
}

// A single place for each colour: the chart line and its dial's label are the
// same quantity, and with two loose literals they drift apart as soon as
// someone tweaks one.
#define GAS_COL_VOC 0xa78bfa
#define GAS_COL_NOX 0x38bdf8

static void build_gas(lv_obj_t *tile)
{
    // Same grammar as CO2 and climate: the chart goes FIRST, full-bleed and
    // below the two dials, in the lower band (y~+100) so it does not cross the
    // numbers. VOC on the primary axis, NOx on the secondary: they share the
    // drawing but not the scale, like temperature/humidity on the climate
    // page.
    chart_create(&s_gas_chart, &s_gas_ser_voc, tile, 430, 90, GAS_COL_VOC);
    s_gas_ser_nox = chart_add_secondary(s_gas_chart, GAS_COL_NOX);
    lv_obj_align(s_gas_chart, LV_ALIGN_CENTER, 0, 100);

    lv_obj_t *title = make_label(tile, &ui_font_16, 0x94a3b8);
    lv_label_set_text(title, T(STR_PAGE_GASES));
    lv_obj_align(title, LV_ALIGN_CENTER, 0, -96);

    // Two 168 dials centred at x=+-88: the outer corner sits 194 px from the
    // screen centre, within the ~199 usable. At 176 they went outside.
    lv_obj_t *left = plain(tile);
    lv_obj_set_size(left, 176, 176);
    lv_obj_align(left, LV_ALIGN_CENTER, -88, 14);
    gauge_create(&s_g_voc, left, 168, 16, &ui_font_48, name_font());
    // Label and number in the colour of their curve: this page has two dials
    // and two lines, and you need to know which goes with which. The ARC keeps
    // the level colour (green/amber/red): it is the traffic light every page
    // speaks, and changing it to a fixed colour here would lose that.
    lv_obj_set_style_text_color(s_g_voc.caption, col(GAS_COL_VOC), 0);
    lv_obj_set_style_text_color(s_g_voc.value, col(GAS_COL_VOC), 0);

    lv_obj_t *right = plain(tile);
    lv_obj_set_size(right, 176, 176);
    lv_obj_align(right, LV_ALIGN_CENTER, 88, 14);
    gauge_create(&s_g_nox, right, 168, 16, &ui_font_48, name_font());
    lv_obj_set_style_text_color(s_g_nox.caption, col(GAS_COL_NOX), 0);
    lv_obj_set_style_text_color(s_g_nox.value, col(GAS_COL_NOX), 0);

    lv_obj_t *hint = make_label(tile, name_font(), 0x64748b);
    lv_label_set_text(hint, T(STR_GAS_HINT));
    // At +134 the notice overlapped the battery indicator, which lives at
    // +148. Moving it up 16 px separates them.
    lv_obj_align(hint, LV_ALIGN_CENTER, 0, 118);
    // But at +118 the notice falls INSIDE the chart band (+55..+145) and the
    // line struck through it edge to edge: it is the only page with a chart
    // that has text there. Opaque background in the screen colour so the curve
    // passes behind, the same fix the ring already applies on CO2.
    lv_obj_set_style_bg_color(hint, col(0x000000), 0);
    lv_obj_set_style_bg_opa(hint, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(hint, 6, 0);
}

static void build_climate(lv_obj_t *tile)
{
    lv_obj_t *title = make_label(tile, &ui_font_16, 0x94a3b8);
    lv_label_set_text(title, T(STR_PAGE_CLIMATE));
    lv_obj_align(title, LV_ALIGN_CENTER, 0, -96);

    // Both numbers the same size: humidity is data too, not a caption. Each in
    // the colour of its curve, so the chart explains itself and needs no
    // legend. Side by side instead of stacked: leaves room below for the curve
    // to use the full width, which was the effect wanted.
    s_cl_temp = make_label(tile, &ui_font_48, 0xf59e0b);
    lv_obj_align(s_cl_temp, LV_ALIGN_CENTER, -88, -40);
    s_cl_hum = make_label(tile, &ui_font_48, 0x38bdf8);
    lv_obj_align(s_cl_hum, LV_ALIGN_CENTER, 88, -40);

    // Without a ring this page can afford a wide chart. The two curves share
    // the drawing but not the scale: humidity goes on the secondary axis
    // because it moves around 50 % and temperature around 25 degrees.
    chart_create(&s_cl_chart, &s_cl_ser, tile, 430, 110, 0xf59e0b);
    s_cl_ser_hum = chart_add_secondary(s_cl_chart, 0x38bdf8);
    lv_obj_align(s_cl_chart, LV_ALIGN_CENTER, 0, 70);
}

// ------------------------------------------------------------------ status
// The nine quantities in a 3x3 grid, with the verdict on top. At y=+123, which
// is the lowest the text goes, the glass leaves 156 px each side: hence the
// columns at +-112.
static void build_idle(lv_obj_t *scr)
{
    s_idle_panel = plain(scr);
    lv_obj_set_size(s_idle_panel, SCR_W, SCR_H);
    lv_obj_center(s_idle_panel);
    lv_obj_add_flag(s_idle_panel, LV_OBJ_FLAG_HIDDEN);
    // Do not capture touches: the gesture still has to arrive to wake it.
    lv_obj_remove_flag(s_idle_panel, LV_OBJ_FLAG_CLICKABLE);

    s_idle_level = make_label(s_idle_panel, &ui_font_28, 0xffffff);
    lv_obj_align(s_idle_level, LV_ALIGN_CENTER, 0, -92);

    // The IP, at the very bottom: this is the view you look at when you want
    // data, and without it you have to go to the router to find the web panel.
    // fork.6: at +126 it overlapped the bottom row's values (centred at +112,
    // ~25 px tall), so it sat on the VOC reading (owner's photo). +140 clears
    // them; the battery indicator moved down to +162 to make room.
    s_idle_ip = make_label(s_idle_panel, name_font(), 0x475569);
    lv_obj_set_style_text_align(s_idle_ip, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(s_idle_ip, LV_ALIGN_CENTER, 0, 140);

    static const air_metric_t orden[9] = {
        AIR_CO2,  AIR_TEMP, AIR_HUM,
        AIR_PM1,  AIR_PM25, AIR_PM4,
        AIR_PM10, AIR_VOC,  AIR_NOX,
    };
    for (int i = 0; i < 9; i++) {
        const int dx = (i % 3 - 1) * 112;
        // Rows every 64 px, not 72: with 72 the last one collided with the
        // battery indicator, which lives at y=+148.
        const int dy = -40 + (i / 3) * 64;
        lv_obj_t *name = make_label(s_idle_panel, name_font(), 0x64748b);
        lv_obj_set_style_text_align(name, LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_text(name, i18n_metric(orden[i]));
        lv_obj_align(name, LV_ALIGN_CENTER, dx, dy);

        // number with its unit; widest case "999 ug/m3" is ~86 px against
        // 112 px between columns
        s_idle_val[orden[i]] = value_unit_create(s_idle_panel, val_font(),
                                                 air_metric_unit_ui(orden[i]),
                                                 dx, dy + 24, NULL);
    }
}

static void build_chrome(lv_obj_t *scr)
{
    // Time and network status INSIDE the ring, not above it: this is what lets
    // the arc grow to the edge without the text landing on the colour.
    // fork.7: the clock at 16 px was "so small it's basically useless"
    // (owner): 28 px, a little higher. The ring at 448 leaves ~120 px of
    // half-width at its top edge (-166), plenty for "00:00".
    // fork.7.1: 28 -> 36 px ("can be a bit bigger"). Line height 40, so it
    // spans about -172..-132; the ring's inner edge is still ~118 px from the
    // centre line at -172, and "00:00" is ~100 px wide.
    s_status_time = make_label(scr, &font_clock_36, 0xe2e8f0);
    lv_obj_align(s_status_time, LV_ALIGN_CENTER, 0, -152);

    // fork.7: the network line is empty while everything is fine and shows a
    // red "no wifi" / "no mqtt" only when something is down (owner: the full
    // status moves to the swipe-down panel). Just under the bigger clock.
    s_status_net = make_label(scr, &ui_font_14, 0xef4444);
    lv_obj_align(s_status_net, LV_ALIGN_CENTER, 0, -122); // clear of the clock (to -132) and the page captions (from -110)

    // The battery goes at the bottom, in the gap the ring leaves free: there
    // it does not get in the way of any page and can be seen at a glance.
    // fork.6: +148 -> +162. At +148 it sat on the charts' band (+55..+145)
    // and under the idle view's IP; the owner asked for it a little lower.
    s_status_bat = make_label(scr, &ui_font_16, 0x94a3b8);
    lv_obj_align(s_status_bat, LV_ALIGN_CENTER, 0, 162);

    // ...and the status message moved down with it (-52 -> -40 from the
    // bottom, i.e. about +177..+193), still above the page dots (+201).
    s_status_msg = make_label(scr, &ui_font_14, 0xfacc15);
    lv_obj_align(s_status_msg, LV_ALIGN_BOTTOM_MID, 0, -40);

    for (int i = 0; i < UI_PAGE_COUNT; i++) {
        s_dots[i] = lv_obj_create(scr);
        lv_obj_remove_style_all(s_dots[i]);
        lv_obj_set_size(s_dots[i], 7, 7);
        lv_obj_set_style_radius(s_dots[i], 4, 0);
        lv_obj_set_style_bg_opa(s_dots[i], LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(s_dots[i], col(0x334155), 0);
        lv_obj_add_flag(s_dots[i], LV_OBJ_FLAG_HIDDEN);
    }
}

static void layout_dots(void)
{
    const int gap = 16;
    const int x0 = -(s_cols - 1) * gap / 2;
    for (int c = 0; c < s_cols; c++) {
        lv_obj_t *d = s_dots[c];
        lv_obj_remove_flag(d, LV_OBJ_FLAG_HIDDEN);
        lv_obj_align(d, LV_ALIGN_BOTTOM_MID, x0 + c * gap, -28);
    }
}

static void update_dots(void)
{
    for (int c = 0; c < s_cols; c++) {
        lv_obj_set_style_bg_color(s_dots[c], col(c == s_cur_col ? 0xe2e8f0 : 0x334155), 0);
    }
}

static void on_tile_change(lv_event_t *e)
{
    (void)e;
    lv_obj_t *act = lv_tileview_get_tile_active(s_tv);
    for (int c = 0; c < s_cols; c++) {
        if (lv_obj_get_child(s_tv, c) == act) { s_cur_col = c; break; }
    }
    update_dots();
}

static void on_activity(lv_event_t *e)
{
    (void)e;
    ui_wake();
}

// ------------------------------------------------------- swipe-down panel
// fork.8 (owner, 09/10-12-2026). Opened by dragging down from the top of a
// page (press above PANEL_OPEN_Y, more down than sideways), closed by
// dragging up on it or when the screen dims. Lives on lv_layer_top() above
// the clock view and under the alarm banner (created later, so it draws
// above). Nothing here touches NVS: changes go out through s_pcb and app_main
// persists them from its own task.
// fork.9: the panel follows the finger (released past PANEL_COMMIT_PX it
// opens, otherwise it springs back), and the page behind is a FROZEN blurred
// picture taken once when the panel starts to appear (see backdrop_capture),
// so sliding and the sliders stay smooth. Without the picture (no
// LV_USE_SNAPSHOT in the LVGL config, or no buffer) it falls back to fork.8.1's
// live backdrop blur.
// fork.10 (owner): the drag may start anywhere in the top two thirds of the
// screen (above y = +80 from the centre), not just above y = -60.
#define PANEL_OPEN_Y     (SCR_H / 2 + 80)  // press must start above y = +80
#define PANEL_DRAG_START 12                // px down before the panel appears
// fork.9.1: 60 -> 30. At this frame rate the last touch points before the
// finger lifts are often missed, so a short drag measured short and the
// panel sprang back unless the finger was held at the end (owner).
#define PANEL_COMMIT_PX  30                // released past this: open / close
#define PANEL_ANIM_MS    180
#define RESTART_ARM_MS   3000
#ifndef PANEL_BLUR
#define PANEL_BLUR       1   // live-blur fallback: 0 = plain opaque black panel
#endif

static lv_obj_t *s_panel, *s_pnl_main, *s_pnl_about, *s_bd_img;
static lv_obj_t *s_pnl_slider, *s_pnl_slider_ck;
static lv_obj_t *s_pnl_units_lbl, *s_pnl_text_lbl, *s_pnl_snooze_lbl;
static lv_obj_t *s_pnl_status, *s_pnl_restart_lbl;
static lv_obj_t *s_pnl_plug_lbl, *s_pnl_plug_btn, *s_pnl_plug_btn_lbl; // fork.10
static lv_obj_t *s_pnl_clean_lbl;                                     // fork.10
static bool s_panel_open;     // committed open (not just being dragged)
static bool s_panel_shown;    // visible at all (dragging, open or closing)
static ui_panel_cb_t s_pcb;
static ui_panel_info_t s_pinfo;
static char s_pssid[33], s_pip[16], s_pmsg[48], s_pfan[24];
static uint32_t s_restart_armed_ms;  // lv_tick when "tap again" was shown; 0 = not armed
static uint32_t s_text_armed_ms;     // same for the large-text toggle (it restarts)
static lv_point_t s_pnl_press;
static bool s_pnl_closing_drag;      // the finger is dragging the open panel up

// Finger tracking from a page or the clock view.
static bool s_drag_allowed, s_drag_on, s_drag_consumed;
static lv_point_t s_drag_start;

static void panel_refresh(void);
static void on_pnl_about(lv_event_t *e);

// ---- frozen blurred backdrop (fork.9)
// One RGB565 picture of the screen (466 x 466 x 2 = ~424 KB) plus a quarter-
// resolution working grid, all in the caller's buffer (PSRAM on the device).
// Blur: average 4x4 blocks into the grid, box-blur the grid twice each way,
// then stretch it back with bilinear interpolation, darkened. ~1/16 of the
// pixels are filtered, so it costs one screen render plus a few ms, once.
#define BD_S      4
#define BD_GW     ((SCR_W + BD_S - 1) / BD_S)
#define BD_GH     ((SCR_H + BD_S - 1) / BD_S)
#define BD_R      3     // box radius in grid cells (2 passes ~ a 25 px blur)
#define BD_DARK   140   // /256: darkening so the panel text stays readable
#define BD_STRIDE (SCR_W * 2)
#define BD_IMG_BYTES  ((size_t)BD_STRIDE * SCR_H)
#define BD_GRID_BYTES ((size_t)BD_GW * BD_GH * 3)
#define BD_TMP_BYTES  ((size_t)BD_GW * 3)

static bool s_bd_frozen;       // this opening uses the picture
#if LV_USE_SNAPSHOT
static uint8_t *s_bd_mem;      // aligned start of the caller's buffer
static lv_draw_buf_t s_bd_buf;
#endif

size_t ui_backdrop_bytes(void)
{
    return BD_IMG_BYTES + BD_GRID_BYTES + BD_TMP_BYTES + 64; // + alignment slack
}

bool ui_set_backdrop_buffer(void *buf, size_t len)
{
#if LV_USE_SNAPSHOT
    if (!buf || len < ui_backdrop_bytes()) return false;
    s_bd_mem = (uint8_t *)(((uintptr_t)buf + 63) & ~(uintptr_t)63);
    return true;
#else
    (void)buf; (void)len;
    return false;
#endif
}

#if LV_USE_SNAPSHOT // the blur is only needed with the snapshot API
static void bd_box_line(uint8_t *line, int n, int step, uint8_t *tmp)
{
    // One box-blur pass over n RGB cells spaced `step` cells apart, in place.
    for (int c = 0; c < 3; c++) {
        int sum = 0;
        for (int i = -BD_R; i <= BD_R; i++) {
            const int k = i < 0 ? 0 : (i >= n ? n - 1 : i);
            sum += line[k * step * 3 + c];
        }
        for (int i = 0; i < n; i++) {
            tmp[i * 3 + c] = (uint8_t)(sum / (2 * BD_R + 1));
            const int out = i - BD_R, in = i + BD_R + 1;
            sum -= line[(out < 0 ? 0 : out) * step * 3 + c];
            sum += line[(in >= n ? n - 1 : in) * step * 3 + c];
        }
    }
    for (int i = 0; i < n; i++)
        for (int c = 0; c < 3; c++) line[i * step * 3 + c] = tmp[i * 3 + c];
}

static void bd_blur(uint16_t *px, int stride_px)
{
    uint8_t *grid = s_bd_mem + BD_IMG_BYTES;
    uint8_t *tmp = grid + BD_GRID_BYTES;

    for (int gy = 0; gy < BD_GH; gy++) {
        for (int gx = 0; gx < BD_GW; gx++) {
            uint32_t r = 0, g = 0, b = 0, n = 0;
            for (int y = gy * BD_S; y < gy * BD_S + BD_S && y < SCR_H; y++) {
                for (int x = gx * BD_S; x < gx * BD_S + BD_S && x < SCR_W; x++) {
                    const uint16_t p = px[y * stride_px + x];
                    r += (p >> 11) & 0x1F; g += (p >> 5) & 0x3F; b += p & 0x1F; n++;
                }
            }
            uint8_t *o = &grid[(gy * BD_GW + gx) * 3];
            o[0] = (uint8_t)((r * 255) / (31 * n));
            o[1] = (uint8_t)((g * 255) / (63 * n));
            o[2] = (uint8_t)((b * 255) / (31 * n));
        }
    }
    for (int pass = 0; pass < 2; pass++) {
        for (int gy = 0; gy < BD_GH; gy++) bd_box_line(&grid[gy * BD_GW * 3], BD_GW, 1, tmp);
        for (int gx = 0; gx < BD_GW; gx++) bd_box_line(&grid[gx * 3], BD_GH, BD_GW, tmp);
    }
    for (int y = 0; y < SCR_H; y++) {
        int fy = ((2 * y + 1) * 256) / (2 * BD_S) - 128; // grid coords, 1/256
        if (fy < 0) fy = 0;
        int y0 = fy >> 8, wy = fy & 255;
        if (y0 >= BD_GH - 1) { y0 = BD_GH - 1; wy = 0; }
        const int y1 = y0 + (wy ? 1 : 0);
        for (int x = 0; x < SCR_W; x++) {
            int fx = ((2 * x + 1) * 256) / (2 * BD_S) - 128;
            if (fx < 0) fx = 0;
            int x0 = fx >> 8, wx = fx & 255;
            if (x0 >= BD_GW - 1) { x0 = BD_GW - 1; wx = 0; }
            const int x1 = x0 + (wx ? 1 : 0);
            const uint8_t *a = &grid[(y0 * BD_GW + x0) * 3], *bb = &grid[(y0 * BD_GW + x1) * 3];
            const uint8_t *c = &grid[(y1 * BD_GW + x0) * 3], *d = &grid[(y1 * BD_GW + x1) * 3];
            uint32_t v[3];
            for (int k = 0; k < 3; k++) {
                const uint32_t top = a[k] * (256 - wx) + bb[k] * wx;
                const uint32_t bot = c[k] * (256 - wx) + d[k] * wx;
                v[k] = (((top * (256 - wy) + bot * wy) >> 16) * BD_DARK) >> 8;
            }
            px[y * stride_px + x] = (uint16_t)(((v[0] >> 3) << 11) | ((v[1] >> 2) << 5) | (v[2] >> 3));
        }
    }
}

#endif // LV_USE_SNAPSHOT

static lv_obj_t *s_clock_view; // defined with clock mode below

static bool backdrop_capture(void)
{
#if LV_USE_SNAPSHOT
    if (!s_bd_mem) return false;
    if (lv_draw_buf_init(&s_bd_buf, SCR_W, SCR_H, LV_COLOR_FORMAT_RGB565, BD_STRIDE,
                         s_bd_mem, BD_IMG_BYTES) != LV_RESULT_OK) return false;
    // The page (or the clock view, which lives on the top layer and is not
    // part of the screen) as it is now, without the panel.
    lv_obj_t *src = (s_clock_on && s_clock_view) ? s_clock_view : lv_screen_active();
    if (lv_snapshot_take_to_draw_buf(src, LV_COLOR_FORMAT_RGB565, &s_bd_buf) != LV_RESULT_OK)
        return false;
    bd_blur((uint16_t *)s_bd_buf.data, (int)(s_bd_buf.header.stride / 2));
    lv_image_set_src(s_bd_img, NULL);   // the same buffer again: force a reload
    lv_image_set_src(s_bd_img, &s_bd_buf);
    return true;
#else
    return false;
#endif
}

// Panel style for this opening: transparent over the frozen picture, or the
// live blur when there is no picture.
static void backdrop_setup(void)
{
    s_bd_frozen = backdrop_capture();
    if (s_bd_frozen) {
        lv_obj_set_style_bg_opa(s_panel, LV_OPA_TRANSP, 0);
        lv_obj_set_style_blur_radius(s_panel, 0, 0);
        lv_obj_remove_flag(s_bd_img, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_bd_img, LV_OBJ_FLAG_HIDDEN);
#if PANEL_BLUR
        lv_obj_set_style_bg_opa(s_panel, 115, 0); // ~45 % black over the blur
        lv_obj_set_style_blur_radius(s_panel, 40, 0);
        lv_obj_set_style_blur_backdrop(s_panel, true, 0);
#else
        lv_obj_set_style_bg_opa(s_panel, LV_OPA_COVER, 0);
#endif
    }
}

// Moves the panel; the frozen picture is its first child and moves the other
// way, so it stays still on the screen while the panel slides over it.
static void panel_set_y(int32_t y)
{
    lv_obj_set_y(s_panel, y);
    lv_obj_set_y(s_bd_img, -y);
}

static void panel_y_cb(void *obj, int32_t v) { (void)obj; panel_set_y(v); }

static void panel_hide_done(lv_anim_t *a)
{
    (void)a;
    if (s_panel_open) return; // reopened while it was closing
    lv_obj_add_flag(s_panel, LV_OBJ_FLAG_HIDDEN);
    s_panel_shown = false;
}

static void panel_animate(bool open)
{
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, s_panel);
    lv_anim_set_exec_cb(&a, panel_y_cb);
    lv_anim_set_duration(&a, PANEL_ANIM_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_set_values(&a, lv_obj_get_y(s_panel), open ? 0 : -SCR_H);
    if (!open) lv_anim_set_completed_cb(&a, panel_hide_done);
    lv_anim_start(&a);
}

// Makes the panel visible at height y (not yet "open").
static void panel_begin(int32_t y)
{
    if (s_panel_shown) return;
    s_panel_shown = true;
    s_restart_armed_ms = s_text_armed_ms = 0;
    lv_obj_remove_flag(s_pnl_main, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(s_pnl_about, LV_OBJ_FLAG_HIDDEN);
    lv_slider_set_value(s_pnl_slider, s_cfg.brightness, LV_ANIM_OFF);
    lv_slider_set_value(s_pnl_slider_ck, s_cfg.clock_brightness, LV_ANIM_OFF);
    backdrop_setup();
    panel_set_y(y);
    lv_obj_remove_flag(s_panel, LV_OBJ_FLAG_HIDDEN);
    panel_refresh();
}

static void panel_open(void)
{
    if (!s_panel || s_sleep_on) return;
    if (!s_panel_shown) panel_begin(-SCR_H);
    const bool was_open = s_panel_open;
    s_panel_open = true;
    panel_animate(true);
    if (!was_open) {
        // fork.10: the plug is checked afresh on every opening; show that at
        // once (the next ui_set_panel_info() confirms it). app_main also
        // silences a ringing alarm here.
        if (s_pinfo.plug != UI_PLUG_NONE) s_pinfo.plug = UI_PLUG_CHECKING;
        panel_refresh();
        if (s_pcb.opened) s_pcb.opened();
    }
}

static void panel_close(bool animate)
{
    if (!s_panel || !s_panel_shown) return;
    s_panel_open = false;
    s_pnl_closing_drag = false;
    const air_sample_t last = s_last;
    ui_update(&last); // catch up on what changed behind the panel
    if (animate) {
        panel_animate(false);
    } else {
        lv_anim_delete(s_panel, panel_y_cb);
        lv_obj_add_flag(s_panel, LV_OBJ_FLAG_HIDDEN);
        s_panel_shown = false;
    }
}

bool ui_panel_is_open(void) { return s_panel_open; }

void ui_panel_set_open(int view)
{
    if (!view) { panel_close(false); return; }
    panel_open();
    lv_anim_delete(s_panel, panel_y_cb);
    panel_set_y(0);
    if (view == 2) on_pnl_about(NULL);
}

// ---- finger tracking (from a page or the clock view)
static void panel_drag_press(const lv_point_t *p, bool allowed)
{
    s_drag_start = *p;
    s_drag_on = false;
    s_drag_consumed = false;
    s_drag_allowed = allowed && s_panel && !s_panel_shown && !s_sleep_on && p->y < PANEL_OPEN_Y;
}

static void panel_drag_move(const lv_point_t *p)
{
    if (!s_drag_allowed) return;
    const int dx = p->x - s_drag_start.x, dy = p->y - s_drag_start.y;
    if (!s_drag_on) {
        if (dy < PANEL_DRAG_START || dy <= (dx < 0 ? -dx : dx)) return;
        s_drag_on = true;
        panel_begin(-SCR_H + dy);
    }
    panel_set_y(LV_MIN(0, -SCR_H + dy));
}

// Returns true when the release ended a panel drag (the tap is used up).
static bool panel_drag_release(const lv_point_t *p)
{
    if (!s_drag_on) return false;
    s_drag_on = false;
    // fork.10: with the opening zone now reaching below the centre, a page
    // swipe that starts with a downward wobble can start a panel drag. If the
    // finger ended up more sideways than down, it was a page swipe: the
    // panel springs back and the release is left to the page handler.
    const int dx = p->x - s_drag_start.x, dy = p->y - s_drag_start.y;
    if ((dx < 0 ? -dx : dx) > dy) {
        panel_close(true);
        return false;
    }
    s_drag_consumed = true;
    if (p->y - s_drag_start.y >= PANEL_COMMIT_PX) panel_open();
    else panel_close(true); // spring back up
    return true;
}

// Dragging the open panel up: it follows, and closes past PANEL_COMMIT_PX.
static void on_panel_pressed(lv_event_t *e)
{
    (void)e;
    lv_indev_t *in = lv_indev_active();
    if (in) lv_indev_get_point(in, &s_pnl_press);
    s_pnl_closing_drag = false;
}

static void on_panel_pressing(lv_event_t *e)
{
    (void)e;
    if (!s_panel_open) return;
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    const int dx = p.x - s_pnl_press.x, dy = p.y - s_pnl_press.y;
    if (!s_pnl_closing_drag) {
        if (dy > -PANEL_DRAG_START || -dy <= (dx < 0 ? -dx : dx)) return;
        s_pnl_closing_drag = true;
        lv_anim_delete(s_panel, panel_y_cb);
    }
    panel_set_y(LV_MIN(0, dy));
}

static void on_panel_released(lv_event_t *e)
{
    (void)e;
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    const int dx = p.x - s_pnl_press.x, dy = p.y - s_pnl_press.y;
    if (s_pnl_closing_drag) {
        s_pnl_closing_drag = false;
        if (dy <= -PANEL_COMMIT_PX) panel_close(true);
        else panel_animate(true); // back down
        return;
    }
    // A quick flick up that never crossed the drag start still closes it.
    if (dy <= -PANEL_COMMIT_PX && -dy > (dx < 0 ? -dx : dx)) panel_close(true);
}

// ---- controls
static void on_pnl_slider(lv_event_t *e)
{
    // Both sliders preview live while the finger is down; on release the
    // value is kept and the screen goes back to the level of the current mode
    // (clock mode uses its own).
    lv_obj_t *sl = lv_event_get_target(e);
    const bool clock = (sl == s_pnl_slider_ck);
    int v = lv_slider_get_value(sl);
    if (!clock && v < s_cfg.brightness_min) v = s_cfg.brightness_min;
    if (v < 1) v = 1;
    if (clock) s_cfg.clock_brightness = (uint8_t)v;
    else s_cfg.brightness = (uint8_t)v;
    if (lv_event_get_code(e) == LV_EVENT_RELEASED) {
        if (s_set_brightness && !s_dimmed) s_set_brightness(current_brightness());
        if (clock && s_pcb.clock_brightness_changed) s_pcb.clock_brightness_changed((uint8_t)v);
        if (!clock && s_pcb.brightness_changed) s_pcb.brightness_changed((uint8_t)v);
    } else if (s_set_brightness && !s_dimmed) {
        // fork.9.1: at most one panel command every 40 ms while dragging; each
        // one is a QSPI transfer that holds up the redraw of the slider.
        static uint32_t last_ms;
        if (lv_tick_elaps(last_ms) >= 40) {
            last_ms = lv_tick_get();
            s_set_brightness((uint8_t)v);
        }
    }
}

static void units_apply(void)
{
    for (int i = 0; i < s_n_units; i++) {
        if (s_cfg.show_units) lv_obj_remove_flag(s_units[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_units[i], LV_OBJ_FLAG_HIDDEN);
    }
}

static void on_pnl_units(lv_event_t *e)
{
    (void)e;
    s_cfg.show_units = !s_cfg.show_units;
    units_apply();
    if (s_pcb.units_changed) s_pcb.units_changed(s_cfg.show_units);
    panel_refresh();
}

static void on_pnl_text(lv_event_t *e)
{
    (void)e;
    // Large text rebuilds every page, which is done by restarting: two taps,
    // like Restart, so a stray touch does not reboot the device.
    if (s_text_armed_ms && lv_tick_elaps(s_text_armed_ms) < RESTART_ARM_MS) {
        s_text_armed_ms = 0;
        if (s_pcb.large_text_changed) s_pcb.large_text_changed(!s_cfg.large_text);
        return;
    }
    s_text_armed_ms = lv_tick_get() | 1;
    panel_refresh();
}

static void on_pnl_snooze(lv_event_t *e)
{
    (void)e;
    const bool snoozed = s_pinfo.snooze_left_s > 0;
    if (s_pcb.snooze) s_pcb.snooze(snoozed ? 0 : 60);
    // Shown at once; the next ui_set_panel_info() confirms the real value.
    s_pinfo.snooze_left_s = snoozed ? 0 : 3600;
    panel_refresh();
}

static void on_pnl_about(lv_event_t *e)
{
    (void)e;
    lv_obj_add_flag(s_pnl_main, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_pnl_about, LV_OBJ_FLAG_HIDDEN);
}

static void on_pnl_back(lv_event_t *e)
{
    (void)e;
    lv_obj_add_flag(s_pnl_about, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_flag(s_pnl_main, LV_OBJ_FLAG_HIDDEN);
}

static void on_pnl_restart(lv_event_t *e)
{
    (void)e;
    // Two taps within RESTART_ARM_MS: a stray touch must not reboot it.
    if (s_restart_armed_ms && lv_tick_elaps(s_restart_armed_ms) < RESTART_ARM_MS) {
        s_restart_armed_ms = 0;
        if (s_pcb.restart) s_pcb.restart();
        return;
    }
    s_restart_armed_ms = lv_tick_get() | 1;
    panel_refresh();
}

// fork.10: fan plug button. Its meaning follows the state it shows.
static void on_pnl_plug(lv_event_t *e)
{
    (void)e;
    const ui_plug_t st = s_pinfo.plug;
    if (st == UI_PLUG_ON || st == UI_PLUG_OFF) {
        if (s_pcb.plug_set) s_pcb.plug_set(st == UI_PLUG_OFF);
    } else if (st == UI_PLUG_NO_ANSWER) {
        if (s_pcb.plug_check) s_pcb.plug_check();
    } else {
        return; // checking or not configured: the button is hidden anyway
    }
    s_pinfo.plug = UI_PLUG_CHECKING; // shown at once; the next info confirms
    panel_refresh();
}

static void on_pnl_clean(lv_event_t *e)
{
    (void)e;
    if (s_pinfo.fan_cleaning) return;
    if (s_pcb.fan_clean) s_pcb.fan_clean();
    s_pinfo.fan_cleaning = true; // shown at once; the next info confirms
    panel_refresh();
}

static void on_pnl_sleep(lv_event_t *e)
{
    (void)e;
    ui_sleep_show(true); // closes the panel
    if (s_pcb.sleep) s_pcb.sleep();
}

static lv_obj_t *pnl_button(lv_obj_t *parent, int w, int h, int dx, int dy,
                            const lv_font_t *font, lv_event_cb_t cb, lv_obj_t **lbl_out)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, w, h);
    lv_obj_align(b, LV_ALIGN_CENTER, dx, dy);
    lv_obj_set_style_bg_color(b, col(0x1e293b), 0);
    lv_obj_set_style_bg_color(b, col(0x334155), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(b, h / 2, 0);
    lv_obj_set_style_shadow_width(b, 0, 0);
    lv_obj_set_style_border_width(b, 0, 0);
    lv_obj_set_style_pad_all(b, 2, 0);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = make_label(b, font, 0xe2e8f0);
    lv_obj_center(l);
    if (lbl_out) *lbl_out = l;
    return b;
}

static lv_obj_t *pnl_slider(lv_obj_t *parent, int w, int dy)
{
    lv_obj_t *s = lv_slider_create(parent);
    lv_obj_set_size(s, w, 12);
    lv_obj_align(s, LV_ALIGN_CENTER, 0, dy);
    lv_slider_set_range(s, 1, 255);
    lv_obj_set_style_bg_color(s, col(0x334155), LV_PART_MAIN);
    lv_obj_set_style_bg_color(s, col(0xe2e8f0), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s, col(0xffffff), LV_PART_KNOB);
    lv_obj_set_style_pad_all(s, 6, LV_PART_KNOB);
    lv_obj_set_ext_click_area(s, 14); // wider touch target than the 12 px bar
    lv_obj_add_event_cb(s, on_pnl_slider, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(s, on_pnl_slider, LV_EVENT_RELEASED, NULL);
    return s;
}

static void panel_build(void)
{
    s_panel = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_panel);
    lv_obj_set_size(s_panel, SCR_W, SCR_H);
    lv_obj_set_style_bg_color(s_panel, col(0x000000), 0);
    lv_obj_remove_flag(s_panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_panel, on_panel_pressed, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_panel, on_panel_pressing, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_panel, on_panel_released, LV_EVENT_RELEASED, NULL);
    lv_obj_add_flag(s_panel, LV_OBJ_FLAG_HIDDEN);

    // The frozen picture FIRST, so everything else draws over it. Not
    // clickable, so presses on it reach s_panel.
    s_bd_img = lv_image_create(s_panel);
    lv_obj_remove_flag(s_bd_img, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(s_bd_img, 0, 0);
    lv_obj_add_flag(s_bd_img, LV_OBJ_FLAG_HIDDEN);

    // Both views are full-size and not clickable, so presses on their empty
    // parts reach s_panel (drag up to close works anywhere).
    s_pnl_main = plain(s_panel);
    lv_obj_set_size(s_pnl_main, SCR_W, SCR_H);
    s_pnl_about = plain(s_panel);
    lv_obj_set_size(s_pnl_about, SCR_W, SCR_H);
    lv_obj_add_flag(s_pnl_about, LV_OBJ_FLAG_HIDDEN);

    // Brightness and clock brightness. Chords of the 466 px circle: ~314 px
    // at y = -172, ~394 px at y = -124.
    lv_obj_t *l = make_label(s_pnl_main, &ui_font_14, 0x94a3b8);
    label_text(l, T(STR_P_BRIGHTNESS));
    lv_obj_align(l, LV_ALIGN_CENTER, 0, -190);
    s_pnl_slider = pnl_slider(s_pnl_main, 220, -166);
    l = make_label(s_pnl_main, &ui_font_14, 0x94a3b8);
    label_text(l, T(STR_P_CLOCK_BRIGHT));
    lv_obj_align(l, LV_ALIGN_CENTER, 0, -142);
    s_pnl_slider_ck = pnl_slider(s_pnl_main, 280, -118);

    pnl_button(s_pnl_main, 108, 44, -114, -72, &ui_font_14, on_pnl_units, &s_pnl_units_lbl);
    pnl_button(s_pnl_main, 108, 44, 0, -72, &ui_font_14, on_pnl_text, &s_pnl_text_lbl);
    pnl_button(s_pnl_main, 108, 44, 114, -72, &ui_font_14, on_pnl_snooze, &s_pnl_snooze_lbl);

    // fork.10: five status lines in 14 px (fork.8 had five in 16 px; this
    // adds uptime, the battery voltage and the last fan clean).
    s_pnl_status = make_label(s_pnl_main, &ui_font_14, 0xcbd5e1);
    lv_obj_set_width(s_pnl_status, 360);
    lv_label_set_long_mode(s_pnl_status, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(s_pnl_status, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(s_pnl_status, 2, 0);
    lv_obj_align(s_pnl_status, LV_ALIGN_CENTER, 0, 2);

    // fork.10: fan plug line. The circle is ~420 px wide at y = +94.
    s_pnl_plug_lbl = make_label(s_pnl_main, &ui_font_16, 0xe2e8f0);
    lv_obj_align(s_pnl_plug_lbl, LV_ALIGN_RIGHT_MID, -SCR_W / 2 + 10, 76);
    s_pnl_plug_btn = pnl_button(s_pnl_main, 136, 36, 88, 76, &ui_font_14, on_pnl_plug,
                                &s_pnl_plug_btn_lbl);

    // Clean fan, Sleep, About, Restart. ~376 px of circle at y = +138 (the
    // buttons' bottom edge); 4 x 84 + 3 x 6 = 354.
    lv_obj_t *lb;
    pnl_button(s_pnl_main, 84, 36, -135, 120, &ui_font_14, on_pnl_clean, &s_pnl_clean_lbl);
    pnl_button(s_pnl_main, 84, 36, -45, 120, &ui_font_14, on_pnl_sleep, &lb);
    label_text(lb, T(STR_P_SLEEP));
    pnl_button(s_pnl_main, 84, 36, 45, 120, &ui_font_14, on_pnl_about, &lb);
    label_text(lb, T(STR_P_ABOUT));
    pnl_button(s_pnl_main, 84, 36, 135, 120, &ui_font_14, on_pnl_restart, &s_pnl_restart_lbl);

    l = make_label(s_pnl_main, &ui_font_14, 0x64748b);
    label_text(l, "v" APP_VERSION);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, 160);
    l = make_label(s_pnl_main, &ui_font_14, 0x475569);
    label_text(l, T(STR_P_CLOSE_HINT));
    lv_obj_align(l, LV_ALIGN_CENTER, 0, 180);

    // About: project, where it lives, who it builds on, licence, year.
    l = make_label(s_pnl_about, &ui_font_22, 0xffffff);
    label_text(l, APP_NAME);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, -150);
    static char about[320];
    snprintf(about, sizeof(about),
             "Air quality monitor for 3D printer\nfume extraction (AirRing)\n\n"
             "github.com/orbitinstasis/\nMonitor-SEN66\n\n%s\n\n%s: PolyForm\nNoncommercial 1.0.0\n\n"
             "2026   v%s",
             T(STR_P_BASED_ON), T(STR_P_LICENCE), APP_VERSION);
    l = make_label(s_pnl_about, &ui_font_14, 0xcbd5e1);
    lv_obj_set_width(l, 330);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    label_text(l, about);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, 0);
    pnl_button(s_pnl_about, 130, 46, 0, 160, &ui_font_16, on_pnl_back, &lb);
    label_text(lb, T(STR_P_BACK));
}

static void panel_refresh(void)
{
    if (!s_panel || !s_panel_shown) return;
    char buf[64];

    label_text(s_pnl_units_lbl, T(s_cfg.show_units ? STR_P_UNITS_ON : STR_P_UNITS_OFF));
    if (s_text_armed_ms && lv_tick_elaps(s_text_armed_ms) >= RESTART_ARM_MS) s_text_armed_ms = 0;
    label_text(s_pnl_text_lbl, T(s_text_armed_ms ? STR_P_TEXT_RESTART
                                 : (s_cfg.large_text ? STR_P_TEXT_LARGE : STR_P_TEXT_NORMAL)));
    lv_obj_set_style_text_color(s_pnl_text_lbl, col(s_text_armed_ms ? 0xef4444 : 0xe2e8f0), 0);
    if (s_pinfo.snooze_left_s) {
        snprintf(buf, sizeof(buf), T(STR_P_SNOOZED), (unsigned)((s_pinfo.snooze_left_s + 59) / 60));
        label_text(s_pnl_snooze_lbl, buf);
    } else {
        label_text(s_pnl_snooze_lbl, T(STR_P_SNOOZE));
    }

    if (s_restart_armed_ms && lv_tick_elaps(s_restart_armed_ms) >= RESTART_ARM_MS)
        s_restart_armed_ms = 0;
    label_text(s_pnl_restart_lbl, T(s_restart_armed_ms ? STR_P_RESTART_SURE : STR_P_RESTART));
    lv_obj_set_style_text_color(s_pnl_restart_lbl,
                                col(s_restart_armed_ms ? 0xef4444 : 0xe2e8f0), 0);

    char wifi[64], bat[64], st[360], up[24];
    if (s_pinfo.wifi) {
        if (s_pinfo.rssi) snprintf(wifi, sizeof(wifi), "%s  %d dBm", s_pssid, s_pinfo.rssi);
        else snprintf(wifi, sizeof(wifi), "%s", s_pssid);
    } else {
        snprintf(wifi, sizeof(wifi), "%s", T(STR_P_NOT_CONNECTED));
    }
    if (s_pinfo.bat_pct < 0) snprintf(bat, sizeof(bat), "%s", T(STR_P_NO_BATTERY));
    else {
        // fork.10: the voltage after the percentage
        int l = snprintf(bat, sizeof(bat), "%d%%", s_pinfo.bat_pct);
        if (s_pinfo.bat_mv && l > 0 && l < (int)sizeof(bat))
            l += snprintf(bat + l, sizeof(bat) - l, "  %u.%02u V", s_pinfo.bat_mv / 1000u,
                          (s_pinfo.bat_mv % 1000u) / 10u);
        if (l > 0 && l < (int)sizeof(bat) && (s_pinfo.charging || s_pinfo.usb))
            snprintf(bat + l, sizeof(bat) - l, "  %s",
                     T(s_pinfo.charging ? STR_P_CHARGING : STR_P_PLUGGED));
    }
    // fork.10: uptime as "45 min", "5 h 12 min" or "3 d 4 h"
    const uint32_t u = s_pinfo.uptime_s;
    if (u < 3600) snprintf(up, sizeof(up), "%u min", (unsigned)(u / 60));
    else if (u < 86400) snprintf(up, sizeof(up), "%u h %u min", (unsigned)(u / 3600), (unsigned)(u % 3600 / 60));
    else snprintf(up, sizeof(up), "%u d %u h", (unsigned)(u / 86400), (unsigned)(u % 86400 / 3600));

    snprintf(st, sizeof(st),
             "%s: %s\nIP: %s    MQTT: %s\n%s: %s    %s: %s\n%s: %s\n%s: %s",
             T(STR_P_WIFI), wifi,
             s_pip[0] ? s_pip : "-",
             !s_pinfo.mqtt_configured ? T(STR_P_NOT_SET)
                 : (s_pinfo.mqtt ? T(STR_P_CONNECTED) : T(STR_P_NOT_CONNECTED)),
             T(STR_P_SENSOR), s_pmsg[0] ? s_pmsg : T(STR_P_OK),
             T(STR_P_UPTIME), up,
             T(STR_P_BATTERY), bat,
             T(STR_P_FAN_CLEANED), s_pfan[0] ? s_pfan : T(STR_P_NEVER));
    label_text(s_pnl_status, st);

    // fork.10: fan plug line and button
    static const int PLUG_TXT[] = {
        [UI_PLUG_NONE] = STR_P_NOT_SET, [UI_PLUG_CHECKING] = STR_P_PLUG_CHECKING,
        [UI_PLUG_ON] = STR_P_PLUG_ON, [UI_PLUG_OFF] = STR_P_PLUG_OFF,
        [UI_PLUG_NO_ANSWER] = STR_P_PLUG_NO_ANSWER,
    };
    const ui_plug_t pl = (s_pinfo.plug <= UI_PLUG_NO_ANSWER) ? s_pinfo.plug : UI_PLUG_NONE;
    snprintf(buf, sizeof(buf), "%s: %s", T(STR_P_PLUG), T((str_id_t)PLUG_TXT[pl]));
    label_text(s_pnl_plug_lbl, buf);
    text_color(s_pnl_plug_lbl, col(pl == UI_PLUG_ON ? 0x22c55e : pl == UI_PLUG_NO_ANSWER ? 0xf59e0b
                                   : pl == UI_PLUG_OFF ? 0xe2e8f0 : 0x94a3b8));
    if (pl == UI_PLUG_ON || pl == UI_PLUG_OFF || pl == UI_PLUG_NO_ANSWER) {
        label_text(s_pnl_plug_btn_lbl, T(pl == UI_PLUG_ON ? STR_P_PLUG_TURN_OFF
                                         : pl == UI_PLUG_OFF ? STR_P_PLUG_TURN_ON : STR_P_PLUG_RETRY));
        lv_obj_remove_flag(s_pnl_plug_btn, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_pnl_plug_btn, LV_OBJ_FLAG_HIDDEN);
    }
    // Without a button the label is centred; with one it sits to its left.
    if (lv_obj_has_flag(s_pnl_plug_btn, LV_OBJ_FLAG_HIDDEN))
        lv_obj_align(s_pnl_plug_lbl, LV_ALIGN_CENTER, 0, 76);
    else
        lv_obj_align(s_pnl_plug_lbl, LV_ALIGN_RIGHT_MID, -SCR_W / 2 + 10, 76);

    label_text(s_pnl_clean_lbl, T(s_pinfo.fan_cleaning ? STR_P_CLEANING : STR_P_CLEAN_FAN));
    text_color(s_pnl_clean_lbl, col(s_pinfo.fan_cleaning ? 0x94a3b8 : 0xe2e8f0));
}

void ui_set_panel_callbacks(const ui_panel_cb_t *cb)
{
    if (cb) s_pcb = *cb;
    else memset(&s_pcb, 0, sizeof(s_pcb));
}

void ui_set_panel_info(const ui_panel_info_t *info)
{
    if (!info) return;
    s_pinfo = *info;
    // Own copies: the caller's strings need not outlive the call.
    snprintf(s_pssid, sizeof(s_pssid), "%s", info->ssid ? info->ssid : "");
    snprintf(s_pip, sizeof(s_pip), "%s", info->ip ? info->ip : "");
    snprintf(s_pmsg, sizeof(s_pmsg), "%s", info->sensor_msg ? info->sensor_msg : "");
    snprintf(s_pfan, sizeof(s_pfan), "%s", info->fan_clean ? info->fan_clean : "");
    s_pinfo.ssid = s_pssid;
    s_pinfo.ip = s_pip;
    s_pinfo.sensor_msg = s_pmsg;
    s_pinfo.fan_clean = s_pfan;
    panel_refresh();
}

// ------------------------------------------------------------- clock mode
// fork.9 (owner, 10-12-2026): tap the clock for a full-screen clock. The time
// almost the full width (130 px tabular digits, ~377 px for "00:00"), the
// full date under it, temperature and humidity large, CO2 / PM2.5 / VOC
// smaller on a lower line. A tap anywhere returns to the page underneath; a
// drag down from the top still opens the panel. It never dims (owner): it
// stays at clock_brightness, set from the panel or the web page.
static lv_obj_t *s_ck_time, *s_ck_date, *s_ck_temp, *s_ck_hum;
static lv_obj_t *s_ck_name[3], *s_ck_val[3];
static lv_obj_t *s_ck_bat;      // fork.9.1: small battery level, on battery only
static lv_obj_t *s_ck_sleep;    // fork.10: "Sleeping: tap to wake"
static bool s_sleep_prev_clock; // fork.10: clock mode was on before sleeping
// fork.10.1 (owner): "Tap to wake" shows for this long after the sleep view
// appears (or lights up again from black), then only the clock and date stay.
#define SLEEP_HINT_S 10
static int s_sleep_hint_left;
static char s_ck_time_str[8] = "--:--";
static char s_ck_date_str[48];
static lv_point_t s_ck_press;
static bool s_ck_press_ignored;
static const air_metric_t CK_SMALL[3] = {AIR_CO2, AIR_PM25, AIR_VOC};

static void clock_refresh(void)
{
    if (!s_clock_view || !s_clock_on) return;
    char buf[32], v[16];
    label_text(s_ck_time, s_ck_time_str);
    label_text(s_ck_date, s_ck_date_str);
    // Temperature and humidity keep their units whatever the units toggle
    // says, like the climate page.
    fmt_value(v, sizeof(v), AIR_TEMP, s_last.v[AIR_TEMP]);
    snprintf(buf, sizeof(buf), "%s C", v);
    label_text(s_ck_temp, buf);
    fmt_value(v, sizeof(v), AIR_HUM, s_last.v[AIR_HUM]);
    snprintf(buf, sizeof(buf), "%s %%", v);
    label_text(s_ck_hum, buf);
    for (int i = 0; i < 3; i++) {
        const air_metric_t m = CK_SMALL[i];
        fmt_value(v, sizeof(v), m, s_last.v[m]);
        label_text(s_ck_val[i], v);
        text_color(s_ck_val[i], col(air_level_color(air_level(m, s_last.v[m]))));
    }
}

static void on_ck_pressed(lv_event_t *e)
{
    (void)e;
    lv_indev_t *in = lv_indev_active();
    if (in) lv_indev_get_point(in, &s_ck_press);
    s_ck_press_ignored = s_alarm_on || s_dimmed; // that touch silences / wakes
    panel_drag_press(&s_ck_press, !s_ck_press_ignored);
}

static void on_ck_pressing(lv_event_t *e)
{
    (void)e;
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    panel_drag_move(&p);
}

static void on_ck_released(lv_event_t *e)
{
    (void)e;
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    if (panel_drag_release(&p) || s_ck_press_ignored) return;
    const int dx = p.x - s_ck_press.x, dy = p.y - s_ck_press.y;
    if (dx > -TAP_MAX_MOVE && dx < TAP_MAX_MOVE && dy > -TAP_MAX_MOVE && dy < TAP_MAX_MOVE) {
        if (s_sleep_on) { // fork.10: a tap wakes the device
            ui_sleep_show(false);
            if (s_pcb.wake) s_pcb.wake();
        } else {
            ui_clock_show(false);
        }
    }
}

static void clock_build(void)
{
    s_clock_view = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(s_clock_view);
    lv_obj_set_size(s_clock_view, SCR_W, SCR_H);
    lv_obj_set_style_bg_color(s_clock_view, col(0x000000), 0);
    lv_obj_set_style_bg_opa(s_clock_view, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s_clock_view, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(s_clock_view, on_ck_pressed, LV_EVENT_PRESSED, NULL);
    lv_obj_add_event_cb(s_clock_view, on_ck_pressing, LV_EVENT_PRESSING, NULL);
    lv_obj_add_event_cb(s_clock_view, on_ck_released, LV_EVENT_RELEASED, NULL);
    lv_obj_add_flag(s_clock_view, LV_OBJ_FLAG_HIDDEN);

    // Time: 98 px line box centred at -75 (-124..-26). The circle is ~418 px
    // wide at y = -124, the top of the digits.
#if LV_USE_STDLIB_MALLOC == LV_STDLIB_BUILTIN
    // fork.9.1: LVGL's own 64 KB pool cannot fit the ~8 KB glyph buffer of
    // the big digits, and a failed LVGL allocation is an endless loop (the
    // fork.9 freeze). Until sdkconfig is regenerated with
    // CONFIG_LV_USE_CLIB_MALLOC, clock mode uses the 48 px font instead.
    s_ck_time = make_label(s_clock_view, &ui_font_48, 0xe2e8f0);
#else
    s_ck_time = make_label(s_clock_view, &font_clock_big, 0xe2e8f0);
#endif
    lv_obj_align(s_ck_time, LV_ALIGN_CENTER, 0, -75);
    s_ck_date = make_label(s_clock_view, &ui_font_22, 0x94a3b8);
    lv_obj_align(s_ck_date, LV_ALIGN_CENTER, 0, -2);

    s_ck_temp = make_label(s_clock_view, &ui_font_48, 0xf59e0b);
    lv_obj_align(s_ck_temp, LV_ALIGN_CENTER, -92, 54);
    s_ck_hum = make_label(s_clock_view, &ui_font_48, 0x38bdf8);
    lv_obj_align(s_ck_hum, LV_ALIGN_CENTER, 92, 54);

    // The lower line: at y = +150 (bottom of the values) the circle is ~356
    // px wide, so columns at +-108 with ~90 px values fit.
    for (int i = 0; i < 3; i++) {
        const int dx = (i - 1) * 108;
        s_ck_name[i] = make_label(s_clock_view, &ui_font_14, 0x64748b);
        label_text(s_ck_name[i], i18n_metric(CK_SMALL[i]));
        lv_obj_align(s_ck_name[i], LV_ALIGN_CENTER, dx, 104);
        s_ck_val[i] = value_unit_create(s_clock_view, &ui_font_22,
                                        air_metric_unit_ui(CK_SMALL[i]), dx, 128, NULL);
    }
    // fork.9.1 (owner): on battery a very small battery level at the bottom,
    // so it is clear why the screen will switch off after a few minutes.
    s_ck_bat = make_label(s_clock_view, &ui_font_14, 0x94a3b8);
    lv_obj_align(s_ck_bat, LV_ALIGN_CENTER, 0, 176);
    // fork.10: sleep view hint, where temperature and humidity go
    s_ck_sleep = make_label(s_clock_view, &ui_font_22, 0x64748b);
    label_text(s_ck_sleep, T(STR_SLEEP_HINT));
    lv_obj_align(s_ck_sleep, LV_ALIGN_CENTER, 0, 62);
    lv_obj_add_flag(s_ck_sleep, LV_OBJ_FLAG_HIDDEN);
}

// fork.10: sleep shows the clock view without the readings (nothing is
// measured while asleep).
static void sleep_widgets(bool sleeping)
{
    lv_obj_t *readings[] = {s_ck_temp, s_ck_hum, s_ck_name[0], s_ck_name[1], s_ck_name[2],
                            s_ck_val[0], s_ck_val[1], s_ck_val[2]};
    for (size_t i = 0; i < sizeof(readings) / sizeof(readings[0]); i++) {
        // value_unit_create() puts number + unit in a row: hide the row
        lv_obj_t *o = readings[i];
        if (o && i >= 5) o = lv_obj_get_parent(o);
        if (!o) continue;
        if (sleeping) lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    }
    if (sleeping) lv_obj_remove_flag(s_ck_sleep, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(s_ck_sleep, LV_OBJ_FLAG_HIDDEN);
    s_sleep_hint_left = sleeping ? SLEEP_HINT_S : 0;
}

void ui_sleep_show(bool on)
{
    if (!s_clock_view || on == s_sleep_on) return;
    if (on) s_sleep_prev_clock = s_clock_on;
    s_sleep_on = on;
    sleep_widgets(on);
    if (s_panel_shown) panel_close(false);
    // Same view and brightness as clock mode: enter it if needed, and on
    // waking go back to whatever was showing before.
    const bool want_clock = on || s_sleep_prev_clock;
    if (want_clock != s_clock_on) {
        ui_clock_show(want_clock);
    } else {
        clock_refresh();
        ui_wake();
    }
}

bool ui_sleep_is_on(void) { return s_sleep_on; }
bool ui_debug_sleep_hint(void) { return s_ck_sleep && !lv_obj_has_flag(s_ck_sleep, LV_OBJ_FLAG_HIDDEN); }

void ui_clock_show(bool on)
{
    if (!s_clock_view || on == s_clock_on) return;
    if (s_panel_shown) panel_close(false);
    s_clock_on = on;
    if (on) {
        lv_obj_remove_flag(s_clock_view, LV_OBJ_FLAG_HIDDEN);
        clock_refresh();
    } else {
        lv_obj_add_flag(s_clock_view, LV_OBJ_FLAG_HIDDEN);
    }
    ui_wake(); // undims if needed and applies current_brightness()
    if (s_set_brightness) s_set_brightness(current_brightness());
}

bool ui_clock_is_on(void) { return s_clock_on; }

void ui_refresh_brightness(void)
{
    if (!s_set_brightness) return;
    s_set_brightness(s_dimmed ? (s_on_battery ? 0 : s_cfg.night_brightness) : current_brightness());
}

void ui_set_date(int wday, int mday, int mon, int year)
{
    if (mday <= 0) s_ck_date_str[0] = '\0';
    else i18n_format_date(s_ck_date_str, sizeof(s_ck_date_str), wday, mday, mon, year);
    clock_refresh();
}

// ------------------------------------------------------------ swipes, taps
// fork.7 (owner, 10-12-2026): page changes felt slow (~0.6 s) and short or
// quick swipes often snapped back to the same page.
// - LVGL's scroll animation lasts 200-400 ms; every animated scroll of the
//   tileview passes its lv_anim_t through LV_EVENT_SCROLL_BEGIN before it
//   starts, so the duration is shortened there.
// - LVGL snaps to the nearest page from the release point plus the predicted
//   throw, so a short swipe goes back. If the finger moved at least
//   SWIPE_MIN_PX sideways and the snap would stay on the same page, the
//   animation is retargeted to the next page in that direction. Swipes do
//   not wrap (owner dropped that); edge taps do.
// - A tap (no drag) in the left or right EDGE_TAP_W px goes to the previous
//   or next page, wrapping round. Ignored when the tap was the one that woke
//   the screen, opened it from the idle view, or while the alarm rings (that
//   tap silences it instead).
// fork.7.1 (owner, 10-12-2026): swipes still felt ~0.4 s against ~0.2 s for
// edge taps, and some short swipes still did not move. Both go through the
// same animation, so the extra time is before it starts (finger tracking,
// release). The animation is cut to 120 ms, and UI_SWIPE_LOG prints the real
// numbers to the serial monitor so the next change is measured, not guessed.
// Swipes that start more vertical than horizontal never become an LVGL
// scroll at all (it locks the direction after 10 px), so nothing moved: those
// arrive as CLICKED and are handled there when clearly sideways.
// fork.8 (owner, after the fork.7.1 test): 120 ms felt too fast on edge
// taps, so taps go back to 180 ms and swipes keep 120. A swipe released early
// sometimes snapped back: at this frame rate the last touch points before the
// lift are often missed, so the measured distance is short. The threshold
// drops 35 -> 25 px, and a swipe also counts once the page itself has moved
// SWIPE_MIN_SHIFT px (LVGL only starts moving it after 10 px of finger).
#define SWIPE_ANIM_MS 120
#define TAP_ANIM_MS   180
#define SWIPE_MIN_PX  25
#define SWIPE_MIN_SHIFT 15
#define EDGE_TAP_W    70
#ifndef UI_SWIPE_LOG
#define UI_SWIPE_LOG  1
#endif

static bool s_tap_anim;        // the next page animation comes from a tap
static uint32_t s_t_release;   // lv_tick at finger release (0 = none)
static uint32_t s_t_anim;      // lv_tick when the page animation started


static bool pm_tap(const lv_point_t *p); // PM page focus (fork.9)

static void on_tile_pressed(lv_event_t *e)
{
    (void)e;
    lv_indev_t *in = lv_indev_active();
    if (in) lv_indev_get_point(in, &s_press_pt);
    s_press_ignored = s_dimmed || s_idle_shown || s_alarm_on;
    panel_drag_press(&s_press_pt, !s_press_ignored); // fork.9 finger tracking
}

static void on_tile_pressing(lv_event_t *e)
{
    (void)e;
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    panel_drag_move(&p);
}

static void on_tile_released(lv_event_t *e)
{
    (void)e;
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    panel_drag_release(&p); // sets s_drag_consumed when it was a panel drag
}

// fork.9: the clock label's tap area (the label is not clickable, so swipes
// and the panel drag that start on it still work).
static bool on_clock_label(const lv_point_t *p)
{
    if (!s_status_time) return false;
    lv_area_t a;
    lv_obj_get_coords(s_status_time, &a);
    return p->x >= a.x1 - 30 && p->x <= a.x2 + 30 && p->y >= a.y1 - 16 && p->y <= a.y2 + 16;
}

static void on_tile_clicked(lv_event_t *e)
{
    (void)e;
    if (s_press_ignored) return;
    if (s_drag_consumed) { s_drag_consumed = false; return; } // it was a panel drag
    lv_indev_t *in = lv_indev_active();
    if (!in) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    const int dx = p.x - s_press_pt.x, dy = p.y - s_press_pt.y;
    const int adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
    const bool tap = adx <= TAP_MAX_MOVE && ady <= TAP_MAX_MOVE;
    if (tap && on_clock_label(&s_press_pt)) { ui_clock_show(true); return; }
    if (tap && pm_tap(&s_press_pt)) return;
    if (s_cols < 2) return;
    int col;
    if (adx >= SWIPE_MIN_PX && adx > ady) {
        // A sideways swipe LVGL did not take as a scroll: no wrap, like swipes.
        col = s_cur_col + (dx < 0 ? 1 : -1);
        if (col < 0 || col >= s_cols) return;
    } else if (tap) {
        if (p.x < EDGE_TAP_W) col = (s_cur_col + s_cols - 1) % s_cols;
        else if (p.x >= SCR_W - EDGE_TAP_W) col = (s_cur_col + 1) % s_cols;
        else return;
    } else {
        return; // vertical drag: the panel handles it
    }
    s_t_release = lv_tick_get();
    s_tap_anim = tap; // a real tap, not the sideways fallback
    lv_tileview_set_tile_by_index(s_tv, (uint32_t)col, 0, LV_ANIM_ON);
    s_tap_anim = false;
}

static void on_throw_begin(lv_event_t *e)
{
    (void)e;
    s_t_release = lv_tick_get();
}

static void on_scroll_end(lv_event_t *e)
{
    // LVGL also sends SCROLL_END (with the indev as param) the moment the
    // finger's throw hands over to the snap animation; only the animation's
    // own end (param NULL) is the page actually arriving.
    if (lv_event_get_param(e)) return;
#if UI_SWIPE_LOG
    if (s_t_release && s_t_anim) {
        const uint32_t now = lv_tick_get();
        printf("ui: page change: release->anim %u ms, anim %u ms, total %u ms\n",
               (unsigned)(s_t_anim - s_t_release), (unsigned)(now - s_t_anim),
               (unsigned)(now - s_t_release));
    }
#endif
    s_t_release = s_t_anim = 0;
}

static void on_scroll_begin(lv_event_t *e)
{
    lv_anim_t *a = lv_event_get_param(e);
    if (!a) return; // a finger drag, not an animation
    lv_anim_set_duration(a, s_tap_anim ? TAP_ANIM_MS : SWIPE_ANIM_MS);
    s_t_anim = lv_tick_get();
    if (s_tap_anim) return;

    lv_indev_t *in = lv_indev_active();
    if (!in || lv_indev_get_state(in) != LV_INDEV_STATE_RELEASED) return;
    lv_point_t p;
    lv_indev_get_point(in, &p);
    const int dx = p.x - s_press_pt.x;
    const int w = SCR_W;
    // How far the page has already moved: + towards the next page.
    const int shift = lv_obj_get_scroll_x(s_tv) - s_cur_col * w;
    int dir = 0;
    if (dx <= -SWIPE_MIN_PX || shift >= SWIPE_MIN_SHIFT) dir = 1;
    else if (dx >= SWIPE_MIN_PX || shift <= -SWIPE_MIN_SHIFT) dir = -1;
    if (!dir) return;

    // The animation scrolls to x = -end_value (see lv_obj_scroll_by).
    const int target = (-a->end_value + w / 2) / w;
    if (target != s_cur_col) return; // LVGL already goes to another page
    const int next = s_cur_col + dir;
    if (next < 0 || next >= s_cols) return;
    a->end_value = -(next * w);
}

// -------------------------------------------------------------------- api
void ui_init(air_history_t *hist, const ui_config_t *cfg,
             void (*set_brightness)(uint8_t))
{
    s_hist = hist;
    s_cfg = *cfg;
    s_set_brightness = set_brightness;
    air_sample_clear(&s_last);

    ui_fonts_init(); // copies of the Montserrat fonts with the German fallback

    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, col(0x000000), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(scr, on_activity, LV_EVENT_PRESSED, NULL);

    s_tv = lv_tileview_create(scr);
    lv_obj_set_size(s_tv, SCR_W, SCR_H);
    lv_obj_set_style_bg_opa(s_tv, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_tv, 0, 0);
    lv_obj_set_scrollbar_mode(s_tv, LV_SCROLLBAR_MODE_OFF);
    lv_obj_add_event_cb(s_tv, on_tile_change, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(s_tv, on_scroll_begin, LV_EVENT_SCROLL_BEGIN, NULL); // fork.7
    lv_obj_add_event_cb(s_tv, on_throw_begin, LV_EVENT_SCROLL_THROW_BEGIN, NULL); // fork.7.1
    lv_obj_add_event_cb(s_tv, on_scroll_end, LV_EVENT_SCROLL_END, NULL);          // fork.7.1

    // Only enabled pages are created, in their natural order. Changing the
    // mask requires a restart (the web server restarts on save).
    s_cols = 0;
    for (int p = 0; p < UI_PAGE_COUNT; p++) {
        s_page_col[p] = -1;
        if (!((s_cfg.pages_mask >> p) & 1)) continue;
        lv_obj_t *tile = lv_tileview_add_tile(s_tv, s_cols, 0, LV_DIR_HOR);
        lv_obj_remove_flag(tile, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_event_cb(tile, on_tile_pressed, LV_EVENT_PRESSED, NULL); // fork.7
        lv_obj_add_event_cb(tile, on_tile_clicked, LV_EVENT_CLICKED, NULL);
        lv_obj_add_event_cb(tile, on_tile_pressing, LV_EVENT_PRESSING, NULL); // fork.9
        lv_obj_add_event_cb(tile, on_tile_released, LV_EVENT_RELEASED, NULL); // fork.9
        switch (p) {
        case PAGE_SUMMARY: build_summary(tile); break;
        case PAGE_CO2:     build_co2(tile);     break;
        case PAGE_PM:      build_pm(tile);      break;
        case PAGE_GAS:     build_gas(tile);     break;
        case PAGE_CLIMATE: build_climate(tile); break;
        default: break;
        }
        s_page_col[p] = s_cols;
        s_col_page[s_cols] = p;
        s_cols++;
    }
    if (s_cols == 0) { // empty mask: at least the summary
        lv_obj_t *tile = lv_tileview_add_tile(s_tv, 0, 0, LV_DIR_HOR);
        build_summary(tile);
        s_page_col[PAGE_SUMMARY] = 0;
        s_col_page[0] = PAGE_SUMMARY;
        s_cols = 1;
    }

    build_idle(scr);
    build_chrome(scr);
    clock_build(); // fork.9, on the top layer under the panel
    panel_build(); // fork.8, on the top layer above the chrome
    layout_dots();
    update_dots();
    if (s_set_brightness) s_set_brightness(s_cfg.brightness);
}

void ui_update(const air_sample_t *s)
{
    s_last = *s;
    // fork.8.1: hidden behind the blurred panel; with the live-blur fallback
    // updating would force a full-screen redraw + blur every second. The
    // panel's close catches up.
    if (s_panel_shown) return;
    clock_refresh(); // fork.9 (no-op unless clock mode is showing)
    char buf[48], buf2[16];

    // See CHART_REFRESH_TICKS.
    static int64_t chart_slot = INT64_MIN;
    static uint8_t chart_ticks;
    bool charts = false;
    if (s_hist && (s_hist->cur_slot != chart_slot || ++chart_ticks >= CHART_REFRESH_TICKS)) {
        chart_slot = s_hist->cur_slot;
        chart_ticks = 0;
        charts = true;
    }

    if (s_idle_panel) {
        const air_level_t glob = air_overall(s);
        label_text(s_idle_level, i18n_level(glob));
        text_color(s_idle_level, col(air_level_color(glob)));
        for (int m = 0; m < AIR_METRIC_COUNT; m++) {
            if (!s_idle_val[m]) continue;
            fmt_value(buf2, sizeof(buf2), (air_metric_t)m, s->v[m]);
            label_text(s_idle_val[m], buf2);
            text_color(s_idle_val[m],
                col(air_level_color(air_level((air_metric_t)m, s->v[m]))));
        }
    }

    for (int p = 0; p < UI_PAGE_COUNT; p++) {
        if (s_page_col[p] < 0) continue;
        switch (p) {
        case PAGE_SUMMARY: {
            const air_level_t lvl = air_overall(s);
            const air_metric_t drv = air_overall_driver(s);
            arc_color(s_g_summary.arc, col(air_level_color(lvl)));
            // The summary ring measures nothing: it is the traffic light. It
            // is painted fully in the level colour (empty only while there is
            // no data).
            lv_arc_set_value(s_g_summary.arc, lvl == AIR_LVL_UNKNOWN ? 0 : 1000);
            label_text(s_sum_center, i18n_level(lvl));
            text_color(s_sum_center, col(air_level_color(lvl)));
            if (lvl == AIR_LVL_UNKNOWN) {
                label_text(s_sum_sub, T(STR_WAITING));
            } else if (lvl == AIR_LVL_GOOD) {
                label_text(s_sum_sub, T(STR_ALL_OK));
            } else {
                snprintf(buf, sizeof(buf), T(STR_DRIVEN_BY), i18n_metric(drv));
                label_text(s_sum_sub, buf);
            }
            static const air_metric_t mini[4] = {AIR_CO2, AIR_PM25, AIR_TEMP, AIR_HUM};
            // Labels deliberately abbreviated: "Temperature" does not fit 62
            // px from the axis without spilling out of the ring's space.
            for (int i = 0; i < 4; i++) {
                // name on top; the unit now sits next to the number
                const char *rot = (mini[i] == AIR_TEMP) ? T(STR_LBL_TEMP)
                                : (mini[i] == AIR_HUM)  ? T(STR_LBL_HUM)
                                                        : i18n_metric(mini[i]);
                label_text(s_sum_name[i], rot);
                fmt_value(buf2, sizeof(buf2), mini[i], s->v[mini[i]]);
                label_text(s_sum_val[i], buf2);
                text_color(s_sum_val[i],
                    col(air_level_color(air_level(mini[i], s->v[mini[i]]))));
            }
            break;
        }
        case PAGE_CO2: {
            if (gauge_update(&s_g_co2, AIR_CO2, s->v[AIR_CO2])) {
                lv_obj_align(s_g_co2.value, LV_ALIGN_CENTER, 0, -44);
                lv_obj_align_to(s_g_co2.unit, s_g_co2.value, LV_ALIGN_OUT_BOTTOM_MID, 0, 2);
            }
            const air_level_t lvl = air_level(AIR_CO2, s->v[AIR_CO2]);
            label_text(s_co2_level, i18n_level(lvl));
            text_color(s_co2_level, col(air_level_color(lvl)));
            if (charts) chart_refresh(s_co2_chart, s_co2_ser, AIR_CO2);
            break;
        }
        case PAGE_PM: {
            if (gauge_update(&s_g_pm, AIR_PM25, s->v[AIR_PM25])) {
                lv_obj_align(s_g_pm.value, LV_ALIGN_CENTER, 0, -48);
                lv_obj_align_to(s_g_pm.unit, s_g_pm.value, LV_ALIGN_OUT_BOTTOM_MID, 0, 2);
            }
            const air_level_t lvl = air_level(AIR_PM25, s->v[AIR_PM25]);
            label_text(s_pm_level, i18n_level(lvl));
            text_color(s_pm_level, col(air_level_color(lvl)));

            if (charts) pm_chart_refresh(); // fork.9: all four, focus on top

            static const air_metric_t otras[3] = {AIR_PM1, AIR_PM4, AIR_PM10};
            for (int i = 0; i < 3; i++) {
                const float v = s->v[otras[i]];
                label_text(s_pm_name[i], i18n_metric(otras[i]));
                fmt_value(buf2, sizeof(buf2), otras[i], v);
                label_text(s_pm_val[i], buf2);
                text_color(s_pm_val[i],
                    col(air_level_color(air_level(otras[i], v))));
            }
            break;
        }
        case PAGE_GAS:
            gauge_update(&s_g_voc, AIR_VOC, s->v[AIR_VOC]);
            gauge_update(&s_g_nox, AIR_NOX, s->v[AIR_NOX]);
            if (charts) {
                chart_refresh_axis(s_gas_chart, s_gas_ser_voc, AIR_VOC, LV_CHART_AXIS_PRIMARY_Y);
                chart_refresh_axis(s_gas_chart, s_gas_ser_nox, AIR_NOX, LV_CHART_AXIS_SECONDARY_Y);
            }
            break;
        case PAGE_CLIMATE: {
            fmt_value(buf2, sizeof(buf2), AIR_TEMP, s->v[AIR_TEMP]);
            // The climate page keeps its units even with the units toggle off
            // (owner, 10-12-2026): it has plenty of room for them.
            snprintf(buf, sizeof(buf), "%s C", buf2);
            label_text(s_cl_temp, buf);
            fmt_value(buf2, sizeof(buf2), AIR_HUM, s->v[AIR_HUM]);
            snprintf(buf, sizeof(buf), "%s %%", buf2);
            label_text(s_cl_hum, buf);
            if (charts) {
                chart_refresh_axis(s_cl_chart, s_cl_ser, AIR_TEMP, LV_CHART_AXIS_PRIMARY_Y);
                chart_refresh_axis(s_cl_chart, s_cl_ser_hum, AIR_HUM, LV_CHART_AXIS_SECONDARY_Y);
            }
            break;
        }
        default: break;
        }
    }
}

void ui_set_status(const char *time_str, bool wifi, bool mqtt, bool mqtt_configured,
                   const char *msg, int bat_pct, bool charging, bool usb)
{
    if (!s_status_time) return;
    label_text(s_status_time, time_str ? time_str : "");
    // fork.9: clock mode shows the same time
    snprintf(s_ck_time_str, sizeof(s_ck_time_str), "%s", time_str && time_str[0] ? time_str : "--:--");
    clock_refresh();

    // fork.7: only problems are shown, in red (set in build_chrome).
    const char *net = !wifi ? T(STR_NO_WIFI) : (mqtt_configured && !mqtt) ? T(STR_NO_MQTT) : "";
    label_text(s_status_net, net);

    label_text(s_status_msg, msg ? msg : "");

    // Power indicator. LV_SYMBOL_USB is also a glyph from LVGL's fonts.
    if (bat_pct < 0) {
        // No battery: show a plug when USB powers the device (always true
        // without a battery, unless the PMU cannot be read).
        label_text(s_status_bat, usb ? LV_SYMBOL_USB : "");
        text_color(s_status_bat, col(0x94a3b8));
    } else {
        // The battery symbols are glyphs from LVGL's own fonts, so they do not
        // break the ASCII-only rule for text.
        const char *level = bat_pct >= 80 ? LV_SYMBOL_BATTERY_FULL
                          : bat_pct >= 55 ? LV_SYMBOL_BATTERY_3
                          : bat_pct >= 30 ? LV_SYMBOL_BATTERY_2
                          : bat_pct >= 12 ? LV_SYMBOL_BATTERY_1
                                          : LV_SYMBOL_BATTERY_EMPTY;
        // On battery: level icon and percentage. Plugged in: level icon plus
        // a lightning bolt (charging) or a plug (full, or charging paused)
        // INSTEAD of the percentage, so plugged in and on battery are told
        // apart at a glance (owner's choice, fork.3).
        char buf[32];
        if (usb || charging) {
            snprintf(buf, sizeof(buf), "%s %s", level, charging ? LV_SYMBOL_CHARGE : LV_SYMBOL_USB);
        } else {
            snprintf(buf, sizeof(buf), "%s %d%%", level, bat_pct);
        }
        label_text(s_status_bat, buf);
        // fork.8.1 (owner): red below 20 %, even while charging or plugged
        // in, so a low battery is never shown in a reassuring colour.
        const uint32_t color = bat_pct < 20 ? 0xef4444
                             : charging     ? 0x22c55e
                             : usb          ? 0x94a3b8
                             : bat_pct < 30 ? 0xf97316
                                            : 0x94a3b8;
        text_color(s_status_bat, col(color));
    }

    // fork.9.1: clock mode's small battery level, on battery only
    if (s_ck_bat) {
        if (s_on_battery && bat_pct >= 0) {
            char b[24];
            const char *lvl = bat_pct >= 80 ? LV_SYMBOL_BATTERY_FULL : bat_pct >= 55 ? LV_SYMBOL_BATTERY_3
                            : bat_pct >= 30 ? LV_SYMBOL_BATTERY_2 : bat_pct >= 12 ? LV_SYMBOL_BATTERY_1
                                            : LV_SYMBOL_BATTERY_EMPTY;
            snprintf(b, sizeof(b), "%s %d%%", lvl, bat_pct);
            label_text(s_ck_bat, b);
            text_color(s_ck_bat, col(bat_pct < 20 ? 0xef4444 : 0x64748b));
        } else {
            label_text(s_ck_bat, "");
        }
    }
}

void ui_set_on_battery(bool on_battery)
{
    if (on_battery == s_on_battery) return;
    s_on_battery = on_battery;
    // On PLUGGING IN it turns on: you have just walked up to the device and
    // want to see it. On unplugging it does NOT, which is exactly when to save
    // power; besides, the battery timeout is short and it will turn off by
    // itself soon.
    if (!on_battery) ui_wake();
}

void ui_idle_debug(uint32_t *idle_s, bool *dimmed, bool *idle_shown)
{
    *idle_s = s_idle_s;
    *dimmed = s_dimmed;
    *idle_shown = s_idle_shown;
}

void ui_goto_page(int page)
{
    if (page < 0 || page >= UI_PAGE_COUNT || s_page_col[page] < 0) return;
    s_cur_col = s_page_col[page];
    lv_tileview_set_tile_by_index(s_tv, s_cur_col, 0, LV_ANIM_OFF);
    update_dots();
    ui_wake();
}

void ui_wake(void)
{
    // Mark activity in LVGL: if we wake from code (profile change) and not a
    // finger, its counter would stay high and it would turn off again on the
    // next tick.
    lv_display_trigger_activity(NULL);
    s_idle_s = 0;
    if (s_idle_shown) {
        s_idle_shown = false;
        lv_obj_add_flag(s_idle_panel, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(s_tv, LV_OBJ_FLAG_HIDDEN); // return to the page you were on
    }
    if (s_dimmed) {
        s_dimmed = false;
        if (s_set_brightness) s_set_brightness(current_brightness());
    }
}

// Alarm banner on LVGL's top layer, above the pages and the idle view. Not
// clickable, so the touch that silences the alarm still reaches the screen.
static lv_obj_t *s_alarm_banner;

void ui_set_alarm(bool ringing, const char *reason)
{
    static int8_t last = -1;
    static char last_reason[64];
    if (!s_alarm_banner) {
        s_alarm_banner = lv_label_create(lv_layer_top());
        lv_obj_set_style_text_font(s_alarm_banner, &ui_font_22, 0);
        lv_obj_set_style_text_color(s_alarm_banner, col(0xffffff), 0);
        lv_obj_set_style_text_align(s_alarm_banner, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_style_bg_color(s_alarm_banner, col(0xdc2626), 0);
        lv_obj_set_style_bg_opa(s_alarm_banner, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(s_alarm_banner, 12, 0);
        lv_obj_set_style_pad_left(s_alarm_banner, 14, 0);
        lv_obj_set_style_pad_right(s_alarm_banner, 14, 0);
        lv_obj_set_style_pad_top(s_alarm_banner, 8, 0);
        lv_obj_set_style_pad_bottom(s_alarm_banner, 8, 0);
        lv_obj_remove_flag(s_alarm_banner, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_flag(s_alarm_banner, LV_OBJ_FLAG_HIDDEN);
        // Above the big number, below the clock and network status (-146/-124).
        lv_obj_align(s_alarm_banner, LV_ALIGN_CENTER, 0, -80);
    }
    if (!reason) reason = "";
    s_alarm_on = ringing; // fork.7: a tap while it rings silences, not pages
    // Redraw only when something changed: the ringing state or (fork.6) the
    // reason text, which can arrive a tick after the ring starts.
    if ((int8_t)ringing == last && strcmp(reason, last_reason) == 0) return;
    last = (int8_t)ringing;
    strncpy(last_reason, reason, sizeof(last_reason) - 1);
    last_reason[sizeof(last_reason) - 1] = '\0';
    if (ringing) {
        if (reason[0]) {
            // Two lines: what set it off, then how to stop it. ~270 px wide
            // at most ("PM2.5 high: 123 ug/m3 +2"), inside the ~437 px the
            // glass leaves at this height.
            char text[96];
            snprintf(text, sizeof(text), "%s\n%s", reason, T(STR_TAP_SILENCE));
            lv_label_set_text(s_alarm_banner, text);
        } else {
            lv_label_set_text(s_alarm_banner, T(STR_ALARM_TAP));
        }
        lv_obj_align(s_alarm_banner, LV_ALIGN_CENTER, 0, -80); // re-centre for the text width
        lv_obj_remove_flag(s_alarm_banner, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(s_alarm_banner, LV_OBJ_FLAG_HIDDEN);
    }
}

void ui_set_ip(const char *ip)
{
    if (!s_idle_ip) return;
    label_text(s_idle_ip, (ip && ip[0]) ? ip : "");
}

void ui_tick_1s(void)
{
    // Inactivity is tracked by LVGL, not a counter of ours. The reason: the
    // press event was being listened to on the screen object, but the tileview
    // covers it entirely and takes the touch, and in LVGL events do NOT bubble
    // to the parent unless asked. Result: the screen turned off and there was
    // no way to wake it by touching.
    const uint32_t inactivo_ms = lv_display_get_inactive_time(NULL);
    s_idle_s = inactivo_ms / 1000;

    // Dimming on inactivity (on AMOLED turning off really saves power). On
    // battery it turns off completely, without waiting for the configured
    // time: the default is 0 (never), which is fine plugged in but not on
    // battery.
    const uint32_t timeout = s_on_battery
        ? (s_cfg.screen_timeout_s && s_cfg.screen_timeout_s < UI_BATTERY_TIMEOUT_S
               ? s_cfg.screen_timeout_s : UI_BATTERY_TIMEOUT_S)
        : s_cfg.screen_timeout_s;
    const uint8_t dim_to = s_on_battery ? 0 : s_cfg.night_brightness;

    // fork.10: an open panel closes itself after UI_PANEL_AUTOCLOSE_S
    // without a touch (any touch on it restarts the count).
    if (s_panel_open && inactivo_ms >= UI_PANEL_AUTOCLOSE_S * 1000u) panel_close(true);

    // fork.10.1: the sleep hint goes after SLEEP_HINT_S seconds
    if (s_sleep_hint_left > 0 && --s_sleep_hint_left == 0 && s_ck_sleep)
        lv_obj_add_flag(s_ck_sleep, LV_OBJ_FLAG_HIDDEN);

    if (s_dimmed && inactivo_ms < 1500) {
        ui_wake(); // there was a touch: turn on and go back to the previous page
        if (s_sleep_on && s_ck_sleep) { // lit again from black: show the hint again
            lv_obj_remove_flag(s_ck_sleep, LV_OBJ_FLAG_HIDDEN);
            s_sleep_hint_left = SLEEP_HINT_S;
        }
    } else if (s_clock_on && s_on_battery && !s_dimmed && s_idle_s >= UI_CLOCK_BATTERY_OFF_S) {
        // fork.9.1 (owner): clock mode never dims on mains, but on battery
        // the screen goes black after 3 minutes; a touch brings the clock
        // back.
        s_dimmed = true;
        panel_close(false);
        if (s_set_brightness) s_set_brightness(0);
    } else if (timeout && !s_dimmed && !s_clock_on && s_idle_s >= timeout) {
        // (fork.9: never in clock mode, owner's choice, even on battery)
        s_dimmed = true;
        panel_close(false); // fork.8: the panel never stays open on its own
        if (s_set_brightness) s_set_brightness(dim_to);
        // On battery the screen turns off completely, so there is no point
        // drawing the summary; plugged in it dims and shows it.
        if (!s_on_battery && s_idle_panel) {
            s_idle_shown = true;
            lv_obj_add_flag(s_tv, LV_OBJ_FLAG_HIDDEN);
            lv_obj_remove_flag(s_idle_panel, LV_OBJ_FLAG_HIDDEN);
        }
    }
    // No automatic rotation: pages are swiped by finger. Auto-rotation costs
    // more than it gives, because the page you want is never the one showing.
}
