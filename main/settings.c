#include "settings.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#include "alarm_config.h"

#include "esp_check.h"
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "settings";

#define NVS_NS   "sen66"
#define NVS_KEY  "cfg"
// Bumping this version invalidates what is saved and goes back to the
// defaults.
#define CFG_VERSION 1

static settings_t s_cfg;

void settings_defaults(settings_t *s)
{
    memset(s, 0, sizeof(*s));
    strcpy(s->mqtt_prefix, "homeassistant");
    strcpy(s->device_name, "Monitor SEN66");
    // United Kingdom (this fork's default); the libc handles daylight saving
    // on its own.
    strcpy(s->tz, "GMT0BST,M3.5.0/1,M10.5.0");
    strcpy(s->ntp, "pool.ntp.org");
    s->brightness = 180;
    s->night_brightness = 20;
    s->screen_timeout_s = 0;      // always on by default: it is a monitor
    s->page_dwell_s = 12;
    s->pages_mask = (1 << SETTINGS_PAGES) - 1; // fork.10: 0x1F (no noise page)
    s->chart_span_min = 60;
    s->temp_offset_dc = 0;
    s->altitude_m = 0;
    s->co2_asc = true;
    s->alarm_enabled = true;
    s->alarm_co2_ppm = 1200;
    s->alarm_clear_ppm = 1000; // hysteresis: does not beep every time it brushes the threshold
    s->alarm_volume = 60;
    strcpy(s->lang, "en");
    // Measured (09-09-2026), not assumed: two anchor points 10 dB apart
    // against a phone sound-meter app gave 112.4 and 112.2. What matters is
    // that the two figures agree: the error is a constant offset, not a slope,
    // so a single constant works across the whole range. The reference is a
    // phone, not a class 2 sound meter, so the zero may be off by a couple of
    // dB for everyone equally; the ES7210 gain is fixed in the driver, so the
    // value holds from board to board.
    s->noise_offset_db = 112;
    s->fan_off_delay_min = SETTINGS_FAN_DELAY_DEFAULT; // fork.10.2

    // VOC: 100 is the room's normal air on Sensirion's index; 250 is clearly
    // elevated. The rise alert catches a leak before the absolute level gets
    // there. PM2.5 35 ug/m3 matches the common 24 h guideline band.
    for (int m = 0; m < AIR_METRIC_COUNT; m++) {
        alarm_rule_default((air_metric_t)m, &s->alarm_rule[m]);
    }
    s->alarm_voc_rise_enabled = true;
    s->alarm_voc_rise = ALARM_VOC_RISE_DEFAULT;
    s->alarm_voc_rise_min = ALARM_VOC_RISE_MIN_DEFAULT;
    s->alarm_beep_on_ms = ALARM_BEEP_ON_MS;
    s->alarm_beep_off_ms = ALARM_BEEP_OFF_MS;
    s->alarm_beep_hz = ALARM_BEEP_HZ;
    s->alarm_ring_s = ALARM_RING_MAX_S;
    s->alarm_snooze_min = ALARM_SNOOZE_DEFAULT_MIN;
    s->brightness_min = SETTINGS_BRIGHTNESS_MIN_DEFAULT;
    s->alarm_quiet_min = ALARM_QUIET_DEFAULT_MIN;
    s->show_units = true;
    s->clock_brightness = SETTINGS_CLOCK_BRIGHTNESS_DEFAULT;
    s->default_page = 0;
    s->large_text = false;
}

static uint16_t clamp_u16(uint16_t v, uint16_t lo, uint16_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

void settings_sanitize_alarms(settings_t *s)
{
    for (int m = 0; m < AIR_METRIC_COUNT; m++) {
        alarm_rule_sanitize((air_metric_t)m, &s->alarm_rule[m]);
    }
    s->alarm_voc_rise = clamp_u16(s->alarm_voc_rise, 1, ALARM_VOC_RISE_MAX);
    s->alarm_voc_rise_min = (uint8_t)clamp_u16(s->alarm_voc_rise_min, 1, ALARM_VOC_RISE_MIN_MAX);
    s->alarm_beep_on_ms = clamp_u16(s->alarm_beep_on_ms, ALARM_BEEP_MS_MIN, ALARM_BEEP_MS_MAX);
    s->alarm_beep_off_ms = clamp_u16(s->alarm_beep_off_ms, ALARM_BEEP_MS_MIN, ALARM_BEEP_MS_MAX);
    s->alarm_beep_hz = clamp_u16(s->alarm_beep_hz, ALARM_BEEP_HZ_MIN, ALARM_BEEP_HZ_MAX);
    s->alarm_ring_s = clamp_u16(s->alarm_ring_s, ALARM_RING_S_MIN, ALARM_RING_S_MAX);
    s->alarm_snooze_min = clamp_u16(s->alarm_snooze_min, 1, ALARM_SNOOZE_MAX_MIN);
    s->alarm_quiet_min = clamp_u16(s->alarm_quiet_min, 0, ALARM_QUIET_MAX_MIN);
}

void settings_sanitize_display(settings_t *s)
{
    if (s->brightness_min > SETTINGS_BRIGHTNESS_MIN_MAX) s->brightness_min = SETTINGS_BRIGHTNESS_MIN_MAX;
    if (s->brightness < s->brightness_min) s->brightness = s->brightness_min;
    if (s->brightness < 1) s->brightness = 1; // brightness_min may be 0
    // fork.9: clock mode never dims, so 0 would be a black screen that looks
    // broken; it is not floored by brightness_min (a bedside clock may want
    // to be very dim).
    if (s->clock_brightness < 1) s->clock_brightness = 1;
    if (s->default_page > SETTINGS_PAGE_CLOCK) s->default_page = 0;
    if (s->fan_off_delay_min > SETTINGS_FAN_DELAY_MAX) s->fan_off_delay_min = SETTINGS_FAN_DELAY_MAX;
    // fork.10: the noise page (5) is gone
    if (s->default_page >= SETTINGS_PAGES && s->default_page != SETTINGS_PAGE_CLOCK) s->default_page = 0;
}

esp_err_t settings_load(void)
{
    settings_defaults(&s_cfg);

    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_RETURN_ON_ERROR(err, TAG, "nvs init");

    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        ESP_LOGI(TAG, "no saved settings, using defaults");
        return ESP_OK;
    }

    uint8_t ver = 0;
    // We start from the defaults and let what is saved overwrite them. We
    // accept blobs SHORTER than the current struct: as long as new fields are
    // always added at the end, updating the firmware does not force you to
    // reconfigure the network and the broker, which is what used to happen.
    settings_t tmp = s_cfg;
    size_t len = sizeof(tmp);
    if (nvs_get_u8(h, "ver", &ver) == ESP_OK && ver == CFG_VERSION &&
        nvs_get_blob(h, NVS_KEY, &tmp, &len) == ESP_OK && len <= sizeof(tmp)) {
        if (len < sizeof(tmp)) {
            ESP_LOGI(TAG, "settings from an earlier version (%u of %u bytes):"
                          " the new fields keep their defaults",
                     (unsigned)len, (unsigned)sizeof(tmp));
        }
        // Settings saved before the alarm rule table existed (upstream, or an
        // earlier build): carry the old CO2 alarm over to the CO2 rule. The
        // other rules keep their defaults.
        if (len < offsetof(settings_t, alarm_rule) + sizeof(tmp.alarm_rule)) {
            tmp.alarm_rule[AIR_CO2].enabled = tmp.alarm_enabled;
            tmp.alarm_rule[AIR_CO2].on = tmp.alarm_co2_ppm;
            tmp.alarm_rule[AIR_CO2].off = tmp.alarm_clear_ppm;
            ESP_LOGI(TAG, "CO2 alarm migrated to the rule table (%s, %u/%u ppm)",
                     tmp.alarm_enabled ? "on" : "off",
                     tmp.alarm_co2_ppm, tmp.alarm_clear_ppm);
        }
        settings_sanitize_alarms(&tmp);
        settings_sanitize_display(&tmp);
        s_cfg = tmp;
        ESP_LOGI(TAG, "settings loaded (wifi='%s', mqtt='%s')",
                 s_cfg.wifi_ssid, s_cfg.mqtt_uri);
    } else {
        ESP_LOGW(TAG, "incompatible settings (v%u), going back to defaults", ver);
    }
    nvs_close(h);
    return ESP_OK;
}

esp_err_t settings_save(void)
{
    settings_sanitize_alarms(&s_cfg);
    settings_sanitize_display(&s_cfg);
    // Keep the legacy CO2 fields in step with the CO2 rule, so going back to
    // upstream firmware keeps the CO2 alarm as configured here.
    s_cfg.alarm_enabled = s_cfg.alarm_rule[AIR_CO2].enabled;
    s_cfg.alarm_co2_ppm = (uint16_t)lroundf(s_cfg.alarm_rule[AIR_CO2].on);
    s_cfg.alarm_clear_ppm = (uint16_t)lroundf(s_cfg.alarm_rule[AIR_CO2].off);

    nvs_handle_t h;
    ESP_RETURN_ON_ERROR(nvs_open(NVS_NS, NVS_READWRITE, &h), TAG, "open");
    esp_err_t err = nvs_set_blob(h, NVS_KEY, &s_cfg, sizeof(s_cfg));
    if (err == ESP_OK) err = nvs_set_u8(h, "ver", CFG_VERSION);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    if (err == ESP_OK) ESP_LOGI(TAG, "settings saved");
    return err;
}

settings_t *settings_get(void) { return &s_cfg; }

#define NVS_KEY_VOC "voc_state"

esp_err_t settings_save_voc_state(const void *state, size_t len)
{
    nvs_handle_t h;
    ESP_RETURN_ON_ERROR(nvs_open(NVS_NS, NVS_READWRITE, &h), TAG, "open");
    esp_err_t err = nvs_set_blob(h, NVS_KEY_VOC, state, len);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

// fork.10
#define NVS_KEY_BAMBU "bambu_tok"

esp_err_t settings_save_bambu_token(const char *token)
{
    nvs_handle_t h;
    ESP_RETURN_ON_ERROR(nvs_open(NVS_NS, NVS_READWRITE, &h), TAG, "open");
    esp_err_t err;
    if (!token || !token[0]) {
        err = nvs_erase_key(h, NVS_KEY_BAMBU);
        if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
    } else {
        err = nvs_set_blob(h, NVS_KEY_BAMBU, token, strlen(token) + 1);
    }
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);
    return err;
}

esp_err_t settings_load_bambu_token(char *out, size_t len)
{
    if (!len) return ESP_ERR_INVALID_ARG;
    out[0] = '\0';
    nvs_handle_t h;
    ESP_RETURN_ON_ERROR(nvs_open(NVS_NS, NVS_READONLY, &h), TAG, "open");
    size_t got = len;
    esp_err_t err = nvs_get_blob(h, NVS_KEY_BAMBU, out, &got);
    nvs_close(h);
    if (err == ESP_OK && (got == 0 || out[got - 1] != '\0')) {
        out[0] = '\0';
        return ESP_ERR_INVALID_SIZE;
    }
    return err;
}

esp_err_t settings_load_voc_state(void *state, size_t len)
{
    nvs_handle_t h;
    ESP_RETURN_ON_ERROR(nvs_open(NVS_NS, NVS_READONLY, &h), TAG, "open");
    size_t got = len;
    esp_err_t err = nvs_get_blob(h, NVS_KEY_VOC, state, &got);
    nvs_close(h);
    if (err == ESP_OK && got != len) return ESP_ERR_INVALID_SIZE;
    return err;
}
