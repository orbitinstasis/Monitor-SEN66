// Monitor SEN66: air quality on the Waveshare ESP32-S3-Touch-AMOLED-1.75
//
// Boot order (it matters):
//   1. settings from NVS
//   2. display and LVGL, BEFORE bringing up WiFi, so the DMA buffers get
//      the contiguous internal RAM they need (lesson from CapsuleRadar)
//   3. RTC -> system clock, so the history has a time axis
//   4. SEN66 on its own I2C bus (shares address 0x6B with the IMU)
//   5. WiFi, web server and MQTT
//
// Division of work: the sensor task talks on I2C bus 1 and the LVGL port
// task on bus 0 (touch), so no bus is shared between cores and they do
// not need serialising.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_lvgl_port.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "air.h"
#include "alarm.h"
#include "display.h"
#include "ha_mqtt.h"
#include "history.h"
#include "net.h"
#include "pmu_axp2101.h"
#include "sound.h"
#include "i18n.h"
#include "rtc_pcf85063.h"
#include "sen66.h"
#include "settings.h"
#include "tapo.h"
#include "bambu.h"
#include "ui.h"
#include "version.h"
#include "webcfg.h"

static const char *TAG = "app";

#define MQTT_PERIOD_S 10
// If this passes without a good reading, the screen shows the sensor as lost.
#define SAMPLE_STALE_S 15
// With no good reading in this time we consider the sensor down: we stop
// publishing and announce it as unavailable.
#define SENSOR_DEAD_S 60
// How often to try bringing it back once it is down.
#define SENSOR_RETRY_S 30
// How often to save the VOC algorithm state.
#define VOC_SAVE_PERIOD_S 3600
// --- Battery profile ----------------------------------------------------
// Unplugging USB applies three savings, and none of them costs accuracy: the
// screen turns off (see ui_set_on_battery), the radio sleeps between beacons
// and it publishes every minute instead of every ten seconds.
//
// What is NOT done, deliberately: cycling the SEN66 fan. It would be by far
// the biggest saving, but the fan is what moves air through the chamber:
// stopped, particles are not measured at all, CO2 notices changes late, the
// VOC/NOx indices lose their 1 Hz sampling and temperature rises from
// self-heating. Also, the SEN5x DID have an official low-power mode and the
// SEN66 does not, which suggests it is not recommended on this model. If it
// is ever wanted, first measure how long readings take to settle after
// starting.
#define BATT_MQTT_PERIOD_S 60

// Sensirion recommends cleaning the fan once a week. With a manual button
// nobody presses it, so it is scheduled. The date of the last one goes to NVS:
// if it were only kept in RAM, every restart would reset the count and, given
// how often this restarts, it would never get cleaned.
#define FAN_CLEAN_PERIOD_S (7 * 24 * 3600)

// How often to log the battery. Used to measure real consumption: two points
// apart in time give the discharge slope.
#define BATT_LOG_PERIOD_S 300
// How often the power source is CHECKED (different from how often it is
// logged): this decides how long the screen takes to turn on when the cable is
// plugged in.
#define PMU_POLL_PERIOD_S 2

static air_history_t *s_hist;
static SemaphoreHandle_t s_lock;
static air_sample_t s_sample;      // protected by s_lock
static int64_t s_last_read_us;
static bool s_sensor_ok;
static bool s_had_reading;   // a reading has arrived since boot
// Defined further down, next to the recalibration; used by fan_clean_check.
static esp_err_t fan_clean_run(void);
// Written by the sensor task and read by the UI timer. LVGL is not
// thread-safe: touching its objects from the sensor task was asking for
// trouble, and changing the brightness from there also competes with the
// screen flush.
static volatile bool s_on_battery;

// ------------------------------------------------------------------- clock
// The RTC stores UTC; local time comes from the TZ in the settings. That way
// NTP, the RTC and the charts all talk about the same time.

// timegm() is not declared in ESP-IDF's newlib without _GNU_SOURCE, and
// mktime() would treat the time as local. The days-from-civil algorithm
// (Howard Hinnant) is short and does not depend on the libc.
static time_t tm_to_utc(const struct tm *t)
{
    int y = t->tm_year + 1900;
    const unsigned m = (unsigned)t->tm_mon + 1;
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + (unsigned)t->tm_mday - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    const int64_t days = (int64_t)era * 146097 + (int64_t)doe - 719468;
    return (time_t)(days * 86400 + t->tm_hour * 3600 + t->tm_min * 60 + t->tm_sec);
}

static void clock_from_rtc(void)
{
    struct tm tm_utc;
    esp_err_t err = rtc_pcf85063_get(&tm_utc);
    if (err == ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "the RTC lost the time (no battery?); waiting for NTP");
        return;
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "RTC not available: %s", esp_err_to_name(err));
        return;
    }
    const time_t t = tm_to_utc(&tm_utc);
    if (t < 1700000000) { // before Nov 2023: garbage
        ESP_LOGW(TAG, "RTC time not believable, waiting for NTP");
        return;
    }
    struct timeval tv = {.tv_sec = t};
    settimeofday(&tv, NULL);
    ESP_LOGI(TAG, "time taken from the RTC: %s", asctime(&tm_utc));
}

static void clock_to_rtc(void)
{
    const time_t now = time(NULL);
    struct tm tm_utc;
    gmtime_r(&now, &tm_utc);
    if (rtc_pcf85063_set(&tm_utc) == ESP_OK) ESP_LOGI(TAG, "RTC time set");
}

// ------------------------------------------------------------------ sensor
// The VOC index is not an absolute measurement: the sensor learns the room
// over hours. Without this, every restart throws away that learning and the
// indices mean nothing for quite a while.
static void voc_state_restore(void)
{
    uint8_t st[SEN66_VOC_STATE_LEN];
    if (settings_load_voc_state(st, sizeof(st)) != ESP_OK) {
        ESP_LOGI(TAG, "no saved VOC state: the sensor will learn from scratch");
        return;
    }
    // It only takes effect with the sensor stopped, hence this goes before the
    // start.
    if (sen66_set_voc_state(st) == ESP_OK) {
        ESP_LOGI(TAG, "VOC algorithm state restored");
    }
}

static void voc_state_save(void)
{
    uint8_t st[SEN66_VOC_STATE_LEN];
    if (sen66_get_voc_state(st) != ESP_OK) return;
    const int64_t t0 = esp_timer_get_time();
    if (settings_save_voc_state(st, sizeof(st)) == ESP_OK) {
        // We measure the cost: writing to NVS blocks, and we wanted to know
        // whether these 8 bytes justify its reputation for freezing for a
        // second.
        ESP_LOGI(TAG, "VOC state saved (%lld ms)",
                 (esp_timer_get_time() - t0) / 1000);
    }
}

static void sensor_configure(void)
{
    const settings_t *cfg = settings_get();
    char serial[36] = "?";
    uint8_t maj = 0, min = 0;

    if (sen66_serial(serial, sizeof(serial)) == ESP_OK &&
        sen66_version(&maj, &min) == ESP_OK) {
        ESP_LOGI(TAG, "SEN66 serial %s, firmware %u.%u", serial, maj, min);
    }

    // These settings require the sensor stopped, so they go before the start.
    if (cfg->temp_offset_dc != 0) {
        sen66_set_temp_offset(cfg->temp_offset_dc / 10.0f);
        ESP_LOGI(TAG, "temperature correction: %+.1f C", cfg->temp_offset_dc / 10.0f);
    }
    if (cfg->altitude_m != 0) sen66_set_altitude(cfg->altitude_m);
    sen66_set_co2_asc(cfg->co2_asc);
}

// Weekly fan clean (10 s at maximum speed). It needs real time, so it does
// nothing until the RTC or NTP give a trustworthy clock.
static void fan_clean_check(void)
{
    const time_t ahora = time(NULL);
    if (ahora < 1700000000) return; // no reliable time yet

    settings_t *cfg = settings_get();
    if (cfg->last_fan_clean == 0) {
        // First boot with this feature: we do not clean straight away, we just
        // record the date to start counting.
        cfg->last_fan_clean = (uint32_t)ahora;
        settings_save();
        return;
    }
    if ((uint32_t)ahora - cfg->last_fan_clean < FAN_CLEAN_PERIOD_S) return;

    ESP_LOGI(TAG, "weekly fan clean");
    if (fan_clean_run() == ESP_OK) {
        cfg->last_fan_clean = (uint32_t)ahora;
        settings_save();
    }
}

// fork.6: what set off the alarm, for the screen banner and the web panel
// ("CO2 high: 1250 ppm", "VOC jump: 312"). Protected by s_lock. Empty for
// the test alarm. Raw VOC/NOx ticks for the NOx diagnostic, read every few
// seconds by sensor_task (0xFFFF = unknown).
static char s_alarm_reason[48];
static volatile uint16_t s_raw_voc = 0xFFFF, s_raw_nox = 0xFFFF;

// `m` = the metric that triggered (or AIR_VOC with rise=true for the jump
// alert), `v` its current value, `others` = how many OTHER threshold rules
// are active at the same time.
static void alarm_set_reason(air_metric_t m, float v, bool rise, int others)
{
    char buf[sizeof(s_alarm_reason)];
    if (rise) {
        snprintf(buf, sizeof(buf), "%s: %.0f", T(STR_ALARM_JUMP), v);
    } else {
        char what[24];
        snprintf(what, sizeof(what), T(STR_ALARM_HIGH), i18n_metric(m));
        snprintf(buf, sizeof(buf), "%s: %.*f %s", what, air_metric_decimals(m), v,
                 air_metric_unit_ui(m));
    }
    if (others > 0) {
        const size_t l = strlen(buf);
        snprintf(buf + l, sizeof(buf) - l, " +%d", others);
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    strlcpy(s_alarm_reason, buf, sizeof(s_alarm_reason));
    xSemaphoreGive(s_lock);
}

static void alarm_reason_get(char *out, size_t len)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    strlcpy(out, s_alarm_reason, len);
    xSemaphoreGive(s_lock);
}

static bool gas_raw_get(uint16_t *voc, uint16_t *nox)
{
    *voc = s_raw_voc;
    *nox = s_raw_nox;
    return *voc != 0xFFFF || *nox != 0xFFFF;
}

// Sound alerts: one threshold rule per metric (settings alarm_rule[], set in
// the web panel) plus the VOC jump detector. The decision logic lives in
// alarm.c (pure, tested on a PC); this only feeds it readings and drives the
// speaker. A trigger starts the repeating alarm (sound.c), which stops when
// silenced (web panel or touch), after the auto-silence time, or when every
// threshold alarm is back to normal. While snoozed, alarms are logged but do not ring.
static void alarm_log(air_metric_t m, alarm_event_t e, float v)
{
    if (e == ALARM_EV_NONE) return;
    const int dec = air_metric_decimals(m);
    if (e == ALARM_EV_TRIGGER) {
        ESP_LOGW(TAG, "%s %.*f %s: alert", air_metric_label(m), dec, v, air_metric_unit_ui(m));
    } else {
        ESP_LOGI(TAG, "%s %.*f %s: back to normal", air_metric_label(m), dec, v, air_metric_unit_ui(m));
    }
}

static void alarm_check(const air_sample_t *s)
{
    static alarm_hyst_t hyst[AIR_METRIC_COUNT];
    static alarm_rise_t voc_rise; // zero-initialised = empty
    const settings_t *cfg = settings_get();
    if (!sound_available()) return;

    const uint32_t now_s = (uint32_t)(esp_timer_get_time() / 1000000);
    bool alert = false, clear = false, any_active = false;
    int n_active = 0;
    // fork.6: the last trigger of this sample names the alarm on the banner.
    air_metric_t trig_m = AIR_CO2;
    float trig_v = NAN;
    bool trig_rise = false;

    for (int i = 0; i < AIR_METRIC_COUNT; i++) {
        const air_metric_t m = (air_metric_t)i;
        if (!air_metric_in_use(m)) continue; // fork.10: no sound meter
        float v = s->v[m];
        // The VOC and NOx indices read 0 while Sensirion's algorithm warms up
        // (power-on, fan clean). Treat that as "no reading", not as clean air,
        // or a fan clean would clear an active alarm.
        if ((m == AIR_VOC || m == AIR_NOX) && !(v > 0)) v = NAN;
        const alarm_rule_t *r = &cfg->alarm_rule[m];
        const alarm_event_t e = alarm_hyst_update(&hyst[m], r->enabled, v, r->on, r->off);
        alarm_log(m, e, v);
        if (e == ALARM_EV_TRIGGER) {
            alert = true;
            trig_m = m;
            trig_v = v;
        }
        clear |= (e == ALARM_EV_CLEAR);
        any_active |= hyst[m].active;
        n_active += hyst[m].active ? 1 : 0;
    }

    // The rise alert beeps and re-arms quietly: when the jump settles the
    // air may still be bad, so a "cleared" tone would be misleading.
    const float voc_v = (s->v[AIR_VOC] > 0) ? s->v[AIR_VOC] : NAN;
    const alarm_event_t e = alarm_rise_update(&voc_rise, cfg->alarm_voc_rise_enabled, voc_v,
                                              now_s, cfg->alarm_voc_rise,
                                              (uint32_t)cfg->alarm_voc_rise_min * 60);
    if (e == ALARM_EV_TRIGGER) {
        ESP_LOGW(TAG, "VOC jumped %u points in %u min (now %.0f): alert",
                 cfg->alarm_voc_rise, cfg->alarm_voc_rise_min, voc_v);
        alert = true;
        trig_m = AIR_VOC;
        trig_v = voc_v;
        trig_rise = true;
    } else if (e == ALARM_EV_CLEAR) {
        ESP_LOGI(TAG, "VOC rise settled (now %.0f): re-armed", voc_v);
    }

    // fork.9 (owner, after the fork.8 test): a rule that tripped during a
    // snooze or the quiet period after a silence stays latched until it drops
    // below its re-arm level, so when the snooze or quiet period ended with
    // the air still bad, nothing rang. Now it rings once more at that moment.
    // Threshold rules only: the VOC jump alert is a one-off by nature.
    static bool was_held;
    const bool held = sound_snooze_left_s() > 0 || sound_quiet_left_s() > 0;
    const bool held_ended = was_held && !held;
    was_held = held;
    if (held_ended && !alert && any_active && !sound_ringing()) {
        for (int i = 0; i < AIR_METRIC_COUNT; i++) {
            if (!hyst[i].active) continue;
            trig_m = (air_metric_t)i;
            trig_v = s->v[i];
            break;
        }
        ESP_LOGW(TAG, "snooze/quiet period over with %d alert(s) still active: reminder ring",
                 n_active);
        sound_ring_start();
        alarm_set_reason(trig_m, trig_v, false, n_active - 1);
        return;
    }

    if (alert) {
        const uint32_t snoozed = sound_snooze_left_s();
        const uint32_t quiet = sound_quiet_left_s();
        if (snoozed) ESP_LOGI(TAG, "alarm snoozed (%u s left): not ringing", (unsigned)snoozed);
        else if (quiet) ESP_LOGI(TAG, "quiet after silencing (%u s left): not ringing", (unsigned)quiet);
        else sound_ring_start();
        // Set AFTER starting the ring: the UI clears the reason whenever it
        // sees nothing ringing, so setting it first could lose it. "Others" =
        // active threshold rules besides the one that just fired (a jump
        // alert is not a threshold rule, so it does not count itself).
        alarm_set_reason(trig_m, trig_v, trig_rise, n_active - (trig_rise ? 0 : 1));
    } else if (clear && !any_active) {
        if (sound_ringing()) sound_ring_stop();
        // The all-clear plays during the quiet period after a silence (it is
        // short and it is good news), but not during a snooze.
        if (!sound_snooze_left_s()) sound_play(SOUND_CLEAR);
    }
}

// ------------------------------------------------ forced CO2 recalibration
// The web panel only requests it; sensor_task runs it. The command requires
// measurement STOPPED, and doing the stop/start from the server thread would
// clash with the once-a-second reading.
static volatile uint16_t s_recal_ppm;   // 0 = no pending request
static char s_recal_msg[96];            // protected by s_lock

static void recal_set_msg(const char *m)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    strlcpy(s_recal_msg, m, sizeof(s_recal_msg));
    xSemaphoreGive(s_lock);
}

static volatile bool s_fanclean_req;   // manual fan clean pending

// fork.8: settings changed from the swipe-down panel (brightness, units).
// They are already applied in RAM; this asks sensor_task to write them to NVS
// PANEL_SAVE_DELAY_MS after the last change. Never from the LVGL context: an
// NVS write freezes both cores for ~1 s. Debounced so dragging the slider
// back and forth costs one write.
// Milliseconds in a uint32_t on purpose: written by the LVGL task and read by
// sensor_task, and a 32-bit store is atomic on this chip where a 64-bit one is
// not. Compared by signed difference, so the 49-day wrap does not matter.
#define PANEL_SAVE_DELAY_MS 5000
static volatile uint32_t s_panel_save_due_ms; // 0 = nothing pending

static uint32_t now_ms(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void panel_save_request(void)
{
    s_panel_save_due_ms = (now_ms() + PANEL_SAVE_DELAY_MS) | 1; // never 0
}

static void panel_brightness_changed(uint8_t level)
{
    settings_get()->brightness = level;
    settings_sanitize_display(settings_get()); // keeps it >= brightness_min
    panel_save_request();
}

static void panel_units_changed(bool show)
{
    settings_get()->show_units = show;
    panel_save_request();
}

static void panel_snooze(uint32_t minutes)
{
    ESP_LOGI(TAG, "panel: %s", minutes ? "alarms snoozed" : "snooze cancelled");
    sound_snooze(minutes);
}

static void panel_reboot_task(void *arg)
{
    (void)arg;
    // A pending panel change is written first, so a restart right after
    // moving the slider does not lose it.
    if (s_panel_save_due_ms) {
        s_panel_save_due_ms = 0;
        settings_save();
    }
    vTaskDelay(pdMS_TO_TICKS(300));
    esp_restart();
}

static void panel_restart(void)
{
    ESP_LOGW(TAG, "panel: restart requested");
    xTaskCreate(panel_reboot_task, "reboot", 4096, NULL, 5, NULL); // room for an NVS write
}

// fork.9.1: the web panel's preview has ended
static void web_brightness_restore(void)
{
    if (lvgl_port_lock(200)) {
        ui_refresh_brightness();
        lvgl_port_unlock();
    }
}

// fork.9
static void panel_clock_brightness_changed(uint8_t level)
{
    settings_get()->clock_brightness = level;
    settings_sanitize_display(settings_get());
    panel_save_request();
}

static void panel_large_text_changed(bool large)
{
    // Every page is built with the text size, so it applies on a restart;
    // panel_reboot_task saves the pending change first.
    ESP_LOGI(TAG, "panel: large text %s, restarting", large ? "on" : "off");
    settings_get()->large_text = large;
    panel_save_request();
    panel_restart();
}

// ------------------------------------------------------- fork.10: panel
// Fan plug from the swipe-down panel. tapo_run() blocks for up to ~12 s, so
// it never runs in the LVGL task (the UI would freeze) nor in the web server.
// A small task is created on demand, runs the latest request (later ones
// replace an unstarted one) and deletes itself when nothing is left, so its
// 6 KB stack only exists while the plug is being talked to. tapo_run() has
// its own mutex, so a web press at the same time just waits its turn.
// The manual button always wins over the printer automation (Bambu phase
// 1b) until the next print event; there is no automation yet.
static portMUX_TYPE s_plug_mux = portMUX_INITIALIZER_UNLOCKED;
static int s_plug_req = -1;             // tapo_action_t, -1 = none (under s_plug_mux)
static volatile bool s_plug_running;    // the worker exists

static void plug_task(void *arg)
{
    (void)arg;
    for (;;) {
        portENTER_CRITICAL(&s_plug_mux);
        const int a = s_plug_req;
        s_plug_req = -1;
        if (a < 0) s_plug_running = false;
        portEXIT_CRITICAL(&s_plug_mux);
        if (a < 0) break;
        tapo_result_t r;
        tapo_run((tapo_action_t)a, &r);
        ESP_LOGI(TAG, "panel: fan plug %s: %s", a == TAPO_ON ? "on" : a == TAPO_OFF ? "off" : "check", r.msg);
    }
    vTaskDelete(NULL);
}

static void plug_request(tapo_action_t a)
{
    if (!settings_get()->tapo_host[0]) return;
    bool start = false;
    portENTER_CRITICAL(&s_plug_mux);
    s_plug_req = (int)a;
    if (!s_plug_running) s_plug_running = start = true;
    portEXIT_CRITICAL(&s_plug_mux);
    if (start && xTaskCreate(plug_task, "plug", 6144, NULL, 4, NULL) != pdPASS) {
        portENTER_CRITICAL(&s_plug_mux);
        s_plug_running = false;
        s_plug_req = -1;
        portEXIT_CRITICAL(&s_plug_mux);
        ESP_LOGW(TAG, "panel: no memory for the fan plug task");
    }
}

static ui_plug_t plug_ui_state(void)
{
    if (!settings_get()->tapo_host[0]) return UI_PLUG_NONE;
    if (s_plug_running || tapo_busy()) return UI_PLUG_CHECKING;
    switch (tapo_last()) {
    case TAPO_KNOWN_ON:  return UI_PLUG_ON;
    case TAPO_KNOWN_OFF: return UI_PLUG_OFF;
    default:             return UI_PLUG_NO_ANSWER; // failed, or never asked
    }
}

static void panel_opened(void)
{
    // Opening the panel silences a ringing alarm (owner, 10-12-2026), the
    // same as any other touch, but at once rather than on the next tick.
    if (sound_ringing()) {
        ESP_LOGI(TAG, "alarm silenced by opening the panel (quiet for %u min)",
                 settings_get()->alarm_quiet_min);
        sound_silence(settings_get()->alarm_quiet_min);
    }
    plug_request(TAPO_STATUS);
}

static void panel_plug_check(void) { plug_request(TAPO_STATUS); }
static void panel_plug_set(bool on)
{
    bambu_fan_manual(on); // fork.10.2: wins over the automation until the next print event
    plug_request(on ? TAPO_ON : TAPO_OFF);
}

// fork.10.2: "Fan follows the printer" (called from the bambu task)
static void printer_fan(bool on) { plug_request(on ? TAPO_ON : TAPO_OFF); }

// ------------------------------------------------------- fork.10: sleep
// Sleep (web page or panel): the screen shows only the clock and the date;
// the SEN66 stops measuring (its fan stops), WiFi, the web server, MQTT and
// the printer connection are off, no alarms. Only a touch wakes it. All of
// it runs in sensor_task: it owns the sensor, and stopping WiFi or the web
// server from the LVGL task or from inside a web request is not safe.
static volatile int s_sleep_req;   // 1 = go to sleep, -1 = wake (sensor_task clears it)
static volatile bool s_asleep;     // set while asleep (from entering until awake)

static void panel_sleep(void) { s_sleep_req = 1; }   // the sleep view already shows
static void panel_wake(void) { s_sleep_req = -1; }   // the sleep view already hid

static bool web_sleep(void)
{
    if (s_asleep) return false;
    s_sleep_req = 1;
    return true;
}

static bool panel_fan_clean_request(void); // below, next to fanclean_request
static void panel_fan_clean(void) { panel_fan_clean_request(); }

// ---------------------------------------------- fork.10: memory report
// Free internal heap before/after each subsystem at boot, so the cost of each
// one is visible in the serial log (owner, before adding the Bambu TLS
// connection; fork.9.1 had 94 KB free at the end of boot).
static size_t s_mem_prev;

static void mem_step(const char *what)
{
    const size_t now = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    const size_t big = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
    if (s_mem_prev) {
        ESP_LOGI(TAG, "memory: %-22s %+5d KB  -> %3u KB internal free (largest block %u KB), PSRAM %u KB",
                 what, (int)(((long)now - (long)s_mem_prev) / 1024), (unsigned)(now / 1024),
                 (unsigned)(big / 1024),
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
    } else {
        ESP_LOGI(TAG, "memory: %-22s         %3u KB internal free (largest block %u KB), PSRAM %u KB",
                 what, (unsigned)(now / 1024), (unsigned)(big / 1024),
                 (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
    }
    s_mem_prev = now;
}

static bool recal_request(uint16_t ppm)
{
    if (ppm < 400 || ppm > 2000) return false;
    if (!s_sensor_ok || s_recal_ppm != 0 || s_fanclean_req || s_asleep) return false;
    recal_set_msg("recalibrating...");
    s_recal_ppm = ppm;
    return true;
}

static void recal_status(char *out, size_t len)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    strlcpy(out, s_recal_msg, len);
    xSemaphoreGive(s_lock);
}

// Stop and start measurement by hand. Used to measure how much noise the
// sensor fan adds, which decides whether a sound meter makes sense inside this
// case. It takes the same path as the recalibration and for the same reason:
// stopping it from the server thread would clash with the once-a-second
// reading.
//
// CAREFUL: stopped, NOTHING is measured. It is a diagnostic, not a
// power-saving mode; that decision has already been made and is reasoned in
// the comment in app_main.
static volatile int s_fan_request;  // 0 = nothing, 1 = start, -1 = stop

static bool fan_request(bool on)
{
    if (!s_sensor_ok) return false;
    s_fan_request = on ? 1 : -1;
    return true;
}

// Only from sensor_task.
static void recal_run(uint16_t ppm)
{
    char msg[96];

    // Stopping throws away the VOC learning, so it is saved before and
    // restored after: that state can be read while running, but only written
    // while stopped.
    uint8_t voc[SEN66_VOC_STATE_LEN];
    const bool tengo_voc = (sen66_get_voc_state(voc) == ESP_OK);

    uint16_t bruto = 0xFFFF;
    esp_err_t err = sen66_stop();
    if (err == ESP_OK) {
        // Sensirion asks for 600 ms between stopping and recalibrating.
        // sen66_stop() already waits more than enough, but writing it down
        // costs nothing and protects against someone shortening that wait one
        // day.
        vTaskDelay(pdMS_TO_TICKS(600));
        err = sen66_forced_co2_recal(ppm, &bruto);
    }

    if (err == ESP_OK && bruto != 0xFFFF) {
        // The correction comes with a 0x8000 offset, in ppm.
        const int corr = (int)bruto - 0x8000;
        snprintf(msg, sizeof(msg), "recalibrated to %u ppm (correction %+d ppm)", ppm, corr);
        ESP_LOGI(TAG, "%s", msg);
    } else {
        snprintf(msg, sizeof(msg), "recalibration failed (%s)", esp_err_to_name(err));
        ESP_LOGW(TAG, "%s", msg);
    }

    // ALWAYS start measuring again, even if it failed: leaving the sensor
    // stopped would be worse than never trying.
    if (tengo_voc) sen66_set_voc_state(voc);
    if (sen66_start() != ESP_OK) {
        strlcat(msg, " and the sensor does not restart", sizeof(msg));
        ESP_LOGE(TAG, "the sensor does not restart after recalibrating");
        s_sensor_ok = false;  // let the dead-sensor detection pick it up
    }
    recal_set_msg(msg);
}

// ------------------------------------------------------------- fan clean
// Only from sensor_task. "Start Fan Cleaning" is only available in Idle
// (datasheet, command table: "During measurement: no"). Sent while measuring,
// the sensor accepts and ignores it, which is what used to happen: the button
// did nothing and the weekly clean was recorded as done without the fan
// spinning. Now: stop, clean, wait the 10 s the datasheet asks for, restart.
// The VOC state is saved and restored, as in the recalibration.
static esp_err_t fan_clean_run(void)
{
    uint8_t voc[SEN66_VOC_STATE_LEN];
    const bool have_voc = (sen66_get_voc_state(voc) == ESP_OK);

    esp_err_t err = sen66_stop();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "fan clean: the sensor does not stop (%s)", esp_err_to_name(err));
        return err;
    }
    err = sen66_fan_clean();
    if (err != ESP_OK) ESP_LOGW(TAG, "fan clean: the command failed (%s)", esp_err_to_name(err));
    // 10 s at maximum speed; the datasheet asks to wait >= 10 s before
    // measuring.
    vTaskDelay(pdMS_TO_TICKS(11000));

    if (have_voc) sen66_set_voc_state(voc);
    if (sen66_start() != ESP_OK) {
        ESP_LOGE(TAG, "the sensor does not restart after the fan clean");
        s_sensor_ok = false;  // let the dead-sensor detection pick it up
    }
    return err;
}

static bool fanclean_request(void)
{
    if (!s_sensor_ok || s_recal_ppm != 0 || s_fanclean_req || s_asleep) return false;
    s_fanclean_req = true;
    return true;
}

// fork.10: the panel's Clean fan button takes the web button's path
static bool panel_fan_clean_request(void)
{
    const bool ok = fanclean_request();
    ESP_LOGI(TAG, "panel: fan clean %s", ok ? "requested" : "not possible now (busy or no sensor)");
    return ok;
}

// Resets the bus and the sensor. An I2C hiccup used to leave the device silent
// until the next manual restart.
static void sensor_recover(void)
{
    ESP_LOGW(TAG, "the sensor has not responded for %d s: resetting the bus", SENSOR_DEAD_S);
    sen66_deinit();
    vTaskDelay(pdMS_TO_TICKS(200));
    if (sen66_init(false) != ESP_OK) return;
    sensor_configure();
    voc_state_restore();
    if (sen66_start() != ESP_OK) { sen66_deinit(); return; }
    s_sensor_ok = true;
    ESP_LOGI(TAG, "sensor recovered");
}

static void get_sample_for_web(air_sample_t *out); // UI section below

// fork.10: only from sensor_task (see s_sleep_req)
static void sleep_enter(void)
{
    ESP_LOGW(TAG, "sleep: entering (sensor, WiFi, web server, MQTT and printer off)");
    s_asleep = true; // from here the readings and alarms stop
    if (lvgl_port_lock(1000)) {
        ui_sleep_show(true); // no-op when the panel's button already showed it
        lvgl_port_unlock();
    }
    if (sound_ringing()) sound_ring_stop();
    // When the web page asked, let its reply go out before the server stops.
    vTaskDelay(pdMS_TO_TICKS(1500));
    if (s_sensor_ok) {
        voc_state_save(); // the VOC learning survives the stop
        const esp_err_t e = sen66_stop();
        if (e != ESP_OK) ESP_LOGW(TAG, "sleep: the sensor did not stop (%s)", esp_err_to_name(e));
    }
    ha_mqtt_stop();
    bambu_set_paused(true);
    webcfg_stop();
    net_stop();
    mem_step("asleep");
}

static void sleep_leave(void)
{
    ESP_LOGW(TAG, "sleep: waking up");
    net_resume();
    if (webcfg_start(get_sample_for_web) != ESP_OK) ESP_LOGE(TAG, "sleep: web server did not restart");
    ha_mqtt_start();
    bambu_set_paused(false);
    xSemaphoreTake(s_lock, portMAX_DELAY);
    air_sample_clear(&s_sample); // no stale values on the screen
    s_alarm_reason[0] = '\0';
    xSemaphoreGive(s_lock);
    s_had_reading = false;       // shows "warming up" until the first reading
    s_last_read_us = 0;
    if (s_sensor_ok) {
        // The VOC and NOx indices read 0 for ~45 s after a start (treated as
        // no reading by alarm_check), and CO2 needs a few seconds.
        voc_state_restore();
        if (sen66_start() != ESP_OK) {
            ESP_LOGE(TAG, "sleep: the sensor did not restart");
            s_sensor_ok = false; // the dead-sensor detection takes over
        }
    }
    s_asleep = false;
    mem_step("awake");
}

static void sensor_task(void *arg)
{
    (void)arg;
    int64_t next_mqtt_us = 0;
    int64_t next_retry_us = 0;
    int64_t next_batt_us = 0;
    int64_t next_pmu_us = 0;
    int64_t next_voc_us = esp_timer_get_time() + (int64_t)VOC_SAVE_PERIOD_S * 1000000;
    int64_t alive_since_us = esp_timer_get_time();

    bool on_battery = false;

    for (;;) {
        const int64_t now = esp_timer_get_time();

        // ---- profile depending on whether USB is present ----
        // DETECTING the change and LOGGING it are two different cadences. They used
        // to run together every 5 minutes, which is why plugging in the cable did not
        // turn the screen on: the device did not notice until five minutes later.
        // pmu_read() already caches ~2 s, so polling at that rate is free.
        if (pmu_available() && now >= next_pmu_us) {
            next_pmu_us = now + (int64_t)PMU_POLL_PERIOD_S * 1000000;
            pmu_status_t b;
            if (pmu_read(&b) == ESP_OK) {
                const bool sin_usb = b.present && !b.vbus;
                if (sin_usb != on_battery) {
                    on_battery = sin_usb;
                    ESP_LOGW(TAG, "%s profile", on_battery ? "BATTERY" : "mains");
                    net_set_power_save(on_battery);
                    s_on_battery = on_battery; // the UI picks it up on its tick
                }
                if (b.present && now >= next_batt_us) {
                    next_batt_us = now + (int64_t)BATT_LOG_PERIOD_S * 1000000;
                    ESP_LOGI(TAG, "battery %d%% (%u mV)%s", b.percent, b.millivolts,
                             b.charging ? " charging" : b.vbus ? " on USB" : " ON BATTERY");
                }
            }
        }

        if (s_recal_ppm != 0) {
            recal_run(s_recal_ppm);
            s_recal_ppm = 0;
        }

        // fork.8: deferred save of swipe-down panel changes
        const uint32_t due = s_panel_save_due_ms;
        if (due && (int32_t)(now_ms() - due) >= 0) {
            s_panel_save_due_ms = 0;
            ESP_LOGI(TAG, "panel: saving settings");
            settings_save();
        }

        // fork.10: sleep and wake
        if (s_sleep_req > 0) {
            s_sleep_req = 0;
            if (!s_asleep) sleep_enter();
        } else if (s_sleep_req < 0) {
            s_sleep_req = 0;
            if (s_asleep) {
                sleep_leave();
                alive_since_us = esp_timer_get_time(); // fresh start for the dead-sensor check
            }
        }
        if (s_asleep) {
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }

        // fork.10: one memory line 30 s after boot, once WiFi, the web
        // server and (if on) the printer connection have settled.
        static bool mem_logged;
        if (!mem_logged && now > 30 * 1000000LL) {
            mem_logged = true;
            mem_step("30 s after boot");
        }

        if (s_fanclean_req) {
            ESP_LOGI(TAG, "manual fan clean");
            const esp_err_t e = fan_clean_run();
            s_fanclean_req = false;
            const time_t t = time(NULL);
            if (e == ESP_OK && t > 1700000000) {
                // Resets the weekly count: we have just cleaned.
                settings_get()->last_fan_clean = (uint32_t)t;
                settings_save();
            }
        }

        if (s_fan_request != 0) {
            const bool encender = s_fan_request > 0;
            s_fan_request = 0;
            const esp_err_t e = encender ? sen66_start() : sen66_stop();
            ESP_LOGW(TAG, "measurement %s by hand: %s", encender ? "started" : "stopped",
                     esp_err_to_name(e));
            // With measurement stopped no readings arrive, and after
            // SENSOR_DEAD_S the dead-sensor detection would try to recover it.
            // For a short diagnostic that does not matter; if it drags on, it
            // recovers by itself.
        }

        if (s_sensor_ok) {
            air_sample_t fresh;
            air_sample_clear(&fresh);
            const esp_err_t err = sen66_read(&fresh);

            if (err == ESP_OK) {
                s_last_read_us = esp_timer_get_time();
                s_had_reading = true;
                // fork.6 NOx diagnostic: raw gas ticks every 5 s (one extra
                // 20 ms I2C read; cheap, and only right after a good read so
                // the sensor is known to be measuring).
                static int64_t next_raw_us;
                if (s_last_read_us >= next_raw_us) {
                    next_raw_us = s_last_read_us + 5 * 1000000;
                    uint16_t rv, rn;
                    if (sen66_read_gas_raw(&rv, &rn) == ESP_OK) {
                        s_raw_voc = rv;
                        s_raw_nox = rn;
                    }
                }
                alarm_check(&fresh);
                xSemaphoreTake(s_lock, portMAX_DELAY);
                s_sample = fresh;
                xSemaphoreGive(s_lock);
                air_history_push(s_hist, &fresh, time(NULL));
            } else if (err != ESP_ERR_NOT_FINISHED) {
                ESP_LOGW(TAG, "read failed: %s", esp_err_to_name(err));
            }
        }

        // Reference for freshness: the last good reading or, if there has not
        // been one yet, the start of the task.
        const int64_t ref = s_last_read_us ? s_last_read_us : alive_since_us;
        const bool vivo = s_sensor_ok && (now - ref) < (int64_t)SENSOR_DEAD_S * 1000000;

        ha_mqtt_set_available(vivo);
        if (!vivo && now >= next_retry_us) {
            next_retry_us = now + (int64_t)SENSOR_RETRY_S * 1000000;
            sensor_recover();
            alive_since_us = esp_timer_get_time();
        }

        if (vivo && now >= next_voc_us) {
            next_voc_us = now + (int64_t)VOC_SAVE_PERIOD_S * 1000000;
            voc_state_save();
            fan_clean_check(); // piggyback on the same hourly wake-up
        }

        if (vivo && now >= next_mqtt_us) {
            next_mqtt_us = now + (int64_t)(on_battery ? BATT_MQTT_PERIOD_S : MQTT_PERIOD_S) * 1000000;
            air_sample_t snap;
            xSemaphoreTake(s_lock, portMAX_DELAY);
            snap = s_sample;
            xSemaphoreGive(s_lock);
            ha_mqtt_publish(&snap);
        }

        // The SEN66 delivers one value per second; polling every 500 ms
        // catches it fresh without hammering the bus.
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

// ---------------------------------------------------------------------- UI
static const air_history_t *get_history_for_web(void) { return s_hist; }

static void get_sample_for_web(air_sample_t *out)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_sample;
    xSemaphoreGive(s_lock);
    if (out->valid && s_last_read_us) {
        out->age_s = (uint32_t)((esp_timer_get_time() - s_last_read_us) / 1000000);
    }
}

static void status_message(char *buf, size_t len)
{
    const uint32_t age = s_last_read_us
        ? (uint32_t)((esp_timer_get_time() - s_last_read_us) / 1000000) : UINT32_MAX;

    if (!s_sensor_ok) {
        snprintf(buf, len, "%s", T(STR_NO_SENSOR));
    } else if (!s_had_reading) {
        snprintf(buf, len, "%s", T(STR_WARMING));
    } else if (age > SAMPLE_STALE_S) {
        // This used to say "warming up" as well, which after five hours of
        // running is a lie.
        snprintf(buf, len, "%s", T(STR_NOT_RESPONDING));
    } else if (net_state() == NET_PORTAL) {
        snprintf(buf, len, T(STR_SETUP_AT), net_ap_ssid());
    } else {
        buf[0] = '\0';
    }
}

// A single 1 Hz timer for everything periodic in the UI: refresh values,
// rotate pages and dim. The LVGL port calls it, so we are already in the right
// context.
static void ui_timer_cb(lv_timer_t *t)
{
    (void)t;
    air_sample_t snap;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    snap = s_sample;
    xSemaphoreGive(s_lock);

    char time_str[8] = "--:--";
    const time_t now = time(NULL);
    if (now > 1700000000) {
        struct tm lt;
        localtime_r(&now, &lt);
        strftime(time_str, sizeof(time_str), "%H:%M", &lt);
        ui_set_date(lt.tm_wday, lt.tm_mday, lt.tm_mon, lt.tm_year + 1900); // fork.9 clock mode
    } else {
        ui_set_date(0, 0, 0, 0); // no trustworthy date yet
    }

    char msg[48];
    status_message(msg, sizeof(msg));

    ui_update(&snap);
    int bat_pct = -1;
    uint16_t bat_mv = 0;
    bool charging = false, usb = false;
    pmu_status_t b;
    if (pmu_available() && pmu_read(&b) == ESP_OK) {
        usb = b.vbus;
        if (b.present) {
            bat_pct = b.percent;
            bat_mv = b.millivolts;
            charging = b.charging;
        }
    }
    ui_set_ip(net_ip());
    ui_set_status(time_str, net_state() == NET_CONNECTED, ha_mqtt_connected(),
                  settings_get()->mqtt_uri[0] != '\0', msg, bat_pct, charging, usb);
    ui_set_on_battery(s_on_battery);

    // fork.10: date of the last fan clean (dd/mm/yyyy, local time)
    char fan_date[16] = "";
    const uint32_t lfc = settings_get()->last_fan_clean;
    if (lfc > 1700000000) {
        const time_t t = (time_t)lfc;
        struct tm ft;
        localtime_r(&t, &ft);
        strftime(fan_date, sizeof(fan_date), "%d/%m/%Y", &ft);
    }

    // fork.8: what the swipe-down panel shows (cheap while it is closed)
    const ui_panel_info_t pi = {
        .wifi = net_state() == NET_CONNECTED,
        .ssid = settings_get()->wifi_ssid,
        .ip = net_ip(),
        .rssi = net_rssi(),
        .mqtt_configured = settings_get()->mqtt_uri[0] != '\0',
        .mqtt = ha_mqtt_connected(),
        .sensor_msg = msg,
        .bat_pct = bat_pct, .charging = charging, .usb = usb,
        .snooze_left_s = sound_snooze_left_s(),
        // fork.10
        .bat_mv = bat_mv,
        .uptime_s = (uint32_t)(esp_timer_get_time() / 1000000),
        .fan_clean = fan_date,
        .fan_cleaning = s_fanclean_req,
        .plug = plug_ui_state(),
    };
    ui_set_panel_info(&pi);

    // Touch to silence the alarm. LVGL resets its inactivity timer on every
    // touch, so a touch after the ring started shows up as an inactivity time
    // shorter than the time since we first saw the ring. ui_wake() also marks
    // activity, which is why the start time is taken right after calling it.
    static uint32_t ring_seen_ms; // lv_tick when the ring was first seen; 0 = none
    if (sound_ringing()) {
        if (!ring_seen_ms) {
            ui_wake();                     // light the screen so the banner is seen
            ring_seen_ms = lv_tick_get() | 1;
        } else if (lv_display_get_inactive_time(NULL) + 300 < lv_tick_elaps(ring_seen_ms)) {
            ESP_LOGI(TAG, "alarm silenced by touch (quiet for %u min)",
                     settings_get()->alarm_quiet_min);
            sound_silence(settings_get()->alarm_quiet_min);
        }
    } else {
        ring_seen_ms = 0;
    }
    // The reason belongs to the ring in progress: once nothing rings it is
    // cleared, so a later test alarm shows the plain "ALARM" text.
    char reason[sizeof(s_alarm_reason)];
    if (sound_ringing()) {
        alarm_reason_get(reason, sizeof(reason));
    } else {
        reason[0] = '\0';
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_alarm_reason[0] = '\0';
        xSemaphoreGive(s_lock);
    }
    ui_set_alarm(sound_ringing(), reason);

    ui_tick_1s();
}

void app_main(void)
{
    ESP_LOGI(TAG, "%s v%s", APP_NAME, APP_VERSION);

    // fork.4: dynamic frequency scaling, 80-240 MHz, no light sleep (as
    // PrintSphere does on this board). Drivers hold the clock up while they
    // work (SPI flushes, WiFi, I2S), so this only saves power when idle. The
    // speaker's I2S channel only runs while a sound plays (the microphones
    // were removed in fork.10). Needs CONFIG_PM_ENABLE.
#if CONFIG_PM_ENABLE
    {
        const esp_pm_config_t pm = {
            .max_freq_mhz = CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ,
            .min_freq_mhz = 80,
            .light_sleep_enable = false,
        };
        const esp_err_t pm_err = esp_pm_configure(&pm);
        if (pm_err != ESP_OK) ESP_LOGW(TAG, "frequency scaling not enabled: %s", esp_err_to_name(pm_err));
    }
#endif

    mem_step("start");
    ESP_ERROR_CHECK(settings_load());
    const settings_t *cfg = settings_get();
    // fork.10: every cJSON allocation goes to PSRAM (a Bambu status report
    // parses into thousands of small nodes). Before anything uses cJSON.
    bambu_json_hooks();
    tapo_init();
    i18n_set_lang(i18n_lang_from_code(cfg->lang));
    setenv("TZ", cfg->tz, 1);
    tzset();

    s_lock = xSemaphoreCreateMutex();
    air_sample_clear(&s_sample);

    // 26 KB of history: to PSRAM, because DMA and TLS need the internal RAM.
    s_hist = heap_caps_malloc(sizeof(air_history_t), MALLOC_CAP_SPIRAM);
    if (!s_hist) s_hist = malloc(sizeof(air_history_t));
    ESP_ERROR_CHECK(s_hist ? ESP_OK : ESP_ERR_NO_MEM);
    air_history_init(s_hist, 60);

    mem_step("settings, history");
    ESP_ERROR_CHECK(display_init());
    mem_step("display");

    ESP_ERROR_CHECK(rtc_pcf85063_init(display_i2c_bus()));
    pmu_init(display_i2c_bus()); // no ESP_ERROR_CHECK: we can live without a PMU
    // The AXP2101 starts with 200 mA charging, which with this device's 1000
    // mAh cell is almost five hours. 500 mA is half C: fast and gentle.
    pmu_set_charge_current(500);
    if (sound_init(display_i2c_bus()) == ESP_OK) {
        const settings_t *c = settings_get();
        sound_set_volume(c->alarm_volume);
        sound_ring_config(c->alarm_beep_on_ms, c->alarm_beep_off_ms,
                          c->alarm_beep_hz, c->alarm_ring_s);
    }
    clock_from_rtc();
    net_set_time_sync_cb(clock_to_rtc);
    mem_step("RTC, PMU, sound");

    s_sensor_ok = (sen66_init(true) == ESP_OK);
    if (s_sensor_ok) {
        sensor_configure();
        voc_state_restore();
        if (sen66_start() != ESP_OK) {
            ESP_LOGE(TAG, "measurement did not start");
            s_sensor_ok = false;
        }
    }
    mem_step("sensor");

    // fork.10: bit 5 (the removed noise page) is reserved and ignored; keep
    // at least the summary page if that leaves nothing.
    uint8_t pages_mask = cfg->pages_mask & (uint8_t)((1u << UI_PAGE_COUNT) - 1);
    if (!pages_mask) pages_mask = 1;
    const ui_config_t uicfg = {
        .page_dwell_s = cfg->page_dwell_s,
        .pages_mask = pages_mask,
        .show_units = cfg->show_units,
        .chart_span_min = cfg->chart_span_min,
        .brightness = cfg->brightness,
        .night_brightness = cfg->night_brightness,
        .screen_timeout_s = cfg->screen_timeout_s,
        .brightness_min = cfg->brightness_min,
        .clock_brightness = cfg->clock_brightness,
        .large_text = cfg->large_text,
    };
    const ui_panel_cb_t panel_cb = {
        .brightness_changed = panel_brightness_changed,
        .units_changed = panel_units_changed,
        .snooze = panel_snooze,
        .restart = panel_restart,
        .clock_brightness_changed = panel_clock_brightness_changed,
        .large_text_changed = panel_large_text_changed,
        // fork.10
        .opened = panel_opened,
        .plug_check = panel_plug_check,
        .plug_set = panel_plug_set,
        .fan_clean = panel_fan_clean,
        .sleep = panel_sleep,
        .wake = panel_wake,
    };
    lvgl_port_lock(0);
    ui_init(s_hist, &uicfg, display_set_brightness);
    ui_set_panel_callbacks(&panel_cb);
    // fork.9: frozen blurred background for the swipe-down panel (~470 KB of
    // PSRAM). Needs LV_USE_SNAPSHOT, which sdkconfig.defaults enables; an
    // sdkconfig generated before fork.9 does not have it until it is deleted
    // and regenerated, and then the panel uses the live blur instead.
    {
        const size_t bd_len = ui_backdrop_bytes();
        void *bd = heap_caps_malloc(bd_len, MALLOC_CAP_SPIRAM);
        if (bd && ui_set_backdrop_buffer(bd, bd_len)) {
            ESP_LOGI(TAG, "panel backdrop: frozen picture (%u KB PSRAM)", (unsigned)(bd_len / 1024));
        } else {
            free(bd);
            ESP_LOGW(TAG, "panel backdrop: live blur (%s)", bd ? "LV_USE_SNAPSHOT is off: delete"
                     " sdkconfig and rebuild to get the smoother frozen one" : "no PSRAM");
        }
    }
    // fork.9.1: say which LVGL allocator this build uses. With LVGL's own
    // 64 KB pool, clock mode's big digits did not fit and the screen froze;
    // ui.c then falls back to a smaller clock font.
#if LV_USE_STDLIB_MALLOC == LV_STDLIB_BUILTIN
    ESP_LOGW(TAG, "LVGL memory: built-in %d KB pool (old sdkconfig): delete sdkconfig and"
                  " rebuild for the C heap; clock mode uses a smaller font until then",
             (int)(LV_MEM_SIZE / 1024));
#else
    ESP_LOGI(TAG, "LVGL memory: C heap (PSRAM for blocks of 4 KB and more)");
#endif
    ESP_LOGI(TAG, "large text: %s, start-up view: %u", cfg->large_text ? "on" : "off",
             (unsigned)cfg->default_page);
    // fork.9: the page (or clock mode) shown at boot
    if (cfg->default_page == SETTINGS_PAGE_CLOCK) ui_clock_show(true);
    else ui_goto_page(cfg->default_page); // ignored if that page is hidden
    lv_timer_create(ui_timer_cb, 1000, NULL);
    lvgl_port_unlock();
    mem_step("screen pages, panel");

    ESP_ERROR_CHECK(net_init());
    ESP_ERROR_CHECK(net_start());
    mem_step("WiFi (more once joined)");
    net_mdns_start(); // fork.10.1: http://airring.local
    mem_step("mDNS");
    ESP_ERROR_CHECK(webcfg_start(get_sample_for_web));
    mem_step("web server");
    webcfg_set_co2_recal(recal_request, recal_status);
    webcfg_set_fan(fan_request);
    webcfg_set_fan_clean(fanclean_request);
    webcfg_set_history(get_history_for_web);
    webcfg_set_diag(alarm_reason_get, gas_raw_get);
    webcfg_set_brightness_restore(web_brightness_restore); // fork.9.1
    webcfg_set_sleep(web_sleep);                           // fork.10
    ha_mqtt_start();
    mem_step("MQTT (Home Assistant)");
    bambu_set_fan_cb(printer_fan); // fork.10.2
    bambu_init(); // fork.10: does nothing until printer monitoring is on
    mem_step("printer monitoring");

    if (pmu_available()) {
        pmu_status_t b;
        if (pmu_read(&b) == ESP_OK) {
            ESP_LOGI(TAG, "battery: %s, %d%%, %u mV%s%s",
                     b.present ? "present" : "absent", b.percent, b.millivolts,
                     b.charging ? ", charging" : "", b.vbus ? ", on USB" : "");
        }
        uint16_t in_ma = 0, chg_ma = 0;
        if (pmu_charge_limits(&in_ma, &chg_ma) == ESP_OK) {
            ESP_LOGI(TAG, "limits: USB input %u mA, charge %u mA", in_ma, chg_ma);
        }
    }

    // fork.10: 4096 -> 6144: sleep and wake stop and start the web server
    // and WiFi from this task.
    xTaskCreatePinnedToCore(sensor_task, "sen66", 6144, NULL, 5, NULL, 1);
    mem_step("sensor task");

    ESP_LOGI(TAG, "boot complete (free internal heap: %u KB, PSRAM: %u KB)",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
}
