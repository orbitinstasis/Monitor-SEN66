#include "ha_mqtt.h"
#include "fork_features.h"
#include "net.h"
#include "pmu_axp2101.h"
#include "settings.h"
#include "version.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "mqtt_client.h"

static const char *TAG = "ha_mqtt";

static esp_mqtt_client_handle_t s_client;
static bool s_connected;
static bool s_available = true;
static char s_state_topic[64];
static char s_avty_topic[64];

// HA device class per metric. Empty = no class (HA has no class for PM4 or for
// Sensirion's VOC/NOx indices).
static const char *device_class(air_metric_t m)
{
    switch (m) {
    case AIR_PM1:  return "pm1";
    case AIR_PM25: return "pm25";
    case AIR_PM10: return "pm10";
    case AIR_HUM:  return "humidity";
    case AIR_TEMP: return "temperature";
    case AIR_CO2:  return "carbon_dioxide";
    case AIR_NOISE: return "sound_pressure";
    default:       return "";
    }
}

static const char *icon(air_metric_t m)
{
    switch (m) {
    case AIR_VOC:  return "mdi:air-filter";
    case AIR_NOX:  return "mdi:molecule";
    case AIR_PM4:  return "mdi:blur";
    default:       return "";
    }
}

// "device" block common to all entities: this is what makes HA group them as
// one device instead of nine loose ones.
static int append_device(char *buf, size_t len)
{
    const settings_t *cfg = settings_get();
    return snprintf(buf, len,
        "\"dev\":{\"ids\":[\"%s\"],\"name\":\"%s\","
        "\"mdl\":\"SEN66 + ESP32-S3 AMOLED 1.75\",\"mf\":\"DIY\",\"sw\":\"%s\"}",
        net_device_id(), cfg->device_name, APP_VERSION);
}

static void publish_discovery_one(air_metric_t m)
{
    const settings_t *cfg = settings_get();
    const char *key = air_metric_key(m);
    char topic[160];
    char payload[640];

    snprintf(topic, sizeof(topic), "%s/sensor/%s/%s/config",
             cfg->mqtt_prefix, net_device_id(), key);

    int n = snprintf(payload, sizeof(payload),
        "{\"name\":\"%s\",\"uniq_id\":\"%s_%s\","
        "\"stat_t\":\"%s\",\"avty_t\":\"%s\","
        "\"val_tpl\":\"{{ value_json.%s }}\","
        "\"stat_cla\":\"measurement\",\"sug_dsp_prc\":%d,",
        air_metric_label(m), net_device_id(), key,
        s_state_topic, s_avty_topic, key, air_metric_decimals(m));

    if (air_metric_unit_ha(m)[0]) {
        n += snprintf(payload + n, sizeof(payload) - n,
                      "\"unit_of_meas\":\"%s\",", air_metric_unit_ha(m));
    }
    if (device_class(m)[0]) {
        n += snprintf(payload + n, sizeof(payload) - n,
                      "\"dev_cla\":\"%s\",", device_class(m));
    }
    if (icon(m)[0]) {
        n += snprintf(payload + n, sizeof(payload) - n, "\"ic\":\"%s\",", icon(m));
    }
    n += append_device(payload + n, sizeof(payload) - n);
    n += snprintf(payload + n, sizeof(payload) - n, "}");

    esp_mqtt_client_publish(s_client, topic, payload, n, 0, 1 /* retained */);
}

// Extra entities that do not come from the sensor: the overall traffic light
// and the signal strength.
static void publish_discovery_extras(void)
{
    const settings_t *cfg = settings_get();
    char topic[160], payload[640];
    int n;

    snprintf(topic, sizeof(topic), "%s/sensor/%s/level/config",
             cfg->mqtt_prefix, net_device_id());
    n = snprintf(payload, sizeof(payload),
        "{\"name\":\"Air quality\",\"uniq_id\":\"%s_level\","
        "\"stat_t\":\"%s\",\"avty_t\":\"%s\",\"val_tpl\":\"{{ value_json.level }}\","
        "\"ic\":\"mdi:weather-windy\",",
        net_device_id(), s_state_topic, s_avty_topic);
    n += append_device(payload + n, sizeof(payload) - n);
    n += snprintf(payload + n, sizeof(payload) - n, "}");
    esp_mqtt_client_publish(s_client, topic, payload, n, 0, 1);

    snprintf(topic, sizeof(topic), "%s/sensor/%s/rssi/config",
             cfg->mqtt_prefix, net_device_id());
    n = snprintf(payload, sizeof(payload),
        "{\"name\":\"WiFi\",\"uniq_id\":\"%s_rssi\","
        "\"stat_t\":\"%s\",\"avty_t\":\"%s\",\"val_tpl\":\"{{ value_json.rssi }}\","
        "\"unit_of_meas\":\"dBm\",\"dev_cla\":\"signal_strength\","
        "\"stat_cla\":\"measurement\",\"ent_cat\":\"diagnostic\",",
        net_device_id(), s_state_topic, s_avty_topic);
    n += append_device(payload + n, sizeof(payload) - n);
    n += snprintf(payload + n, sizeof(payload) - n, "}");
    esp_mqtt_client_publish(s_client, topic, payload, n, 0, 1);
}

// Battery. Only if a cell is connected: without one these entities would
// appear in Home Assistant and never say anything, and a mains-powered device
// has no reason to show a phantom percentage.
static void publish_discovery_battery(void)
{
    pmu_status_t b;
    if (!pmu_available() || pmu_read(&b) != ESP_OK || !b.present) return;

    const settings_t *cfg = settings_get();
    char topic[160], payload[640];
    int n;

    // All of it as diagnostic: it is information about the device, not the
    // air.
    struct { const char *comp, *key, *name, *extra, *tpl; } ent[] = {
        {"sensor", "battery", "Battery",
         "\"dev_cla\":\"battery\",\"unit_of_meas\":\"%\",\"stat_cla\":\"measurement\",",
         "{{ value_json.bat }}"},
        {"sensor", "bat_mv", "Battery voltage",
         "\"dev_cla\":\"voltage\",\"unit_of_meas\":\"mV\",\"stat_cla\":\"measurement\",",
         "{{ value_json.bat_mv }}"},
        {"binary_sensor", "charging", "Charging",
         "\"dev_cla\":\"battery_charging\",\"pl_on\":\"ON\",\"pl_off\":\"OFF\",",
         "{{ 'ON' if value_json.charging else 'OFF' }}"},
        {"binary_sensor", "usb", "USB power",
         "\"dev_cla\":\"plug\",\"pl_on\":\"ON\",\"pl_off\":\"OFF\",",
         "{{ 'ON' if value_json.usb else 'OFF' }}"},
    };

    for (size_t i = 0; i < sizeof(ent) / sizeof(ent[0]); i++) {
        snprintf(topic, sizeof(topic), "%s/%s/%s/%s/config",
                 cfg->mqtt_prefix, ent[i].comp, net_device_id(), ent[i].key);
        n = snprintf(payload, sizeof(payload),
            "{\"name\":\"%s\",\"uniq_id\":\"%s_%s\","
            "\"stat_t\":\"%s\",\"avty_t\":\"%s\",\"val_tpl\":\"%s\","
            "%s\"ent_cat\":\"diagnostic\",",
            ent[i].name, net_device_id(), ent[i].key,
            s_state_topic, s_avty_topic, ent[i].tpl, ent[i].extra);
        n += append_device(payload + n, sizeof(payload) - n);
        n += snprintf(payload + n, sizeof(payload) - n, "}");
        esp_mqtt_client_publish(s_client, topic, payload, n, 0, 1);
    }
    ESP_LOGI(TAG, "battery detected: its 4 entities published");
}

static void publish_discovery(void)
{
    // Empty prefix = we do not want auto-discovery (e.g. Homebridge is used
    // instead of Home Assistant). Without this the messages went out anyway,
    // with the topic starting with '/', which is junk retained on the broker.
    if (settings_get()->mqtt_prefix[0] == '\0') {
        ESP_LOGI(TAG, "no discovery prefix, not publishing config");
        return;
    }
    for (int m = 0; m < AIR_METRIC_COUNT; m++) {
        if (m == AIR_NOISE && !FEATURE_MICROPHONE) continue; // no sound meter
        publish_discovery_one((air_metric_t)m);
    }
    publish_discovery_extras();
    publish_discovery_battery();
    ESP_LOGI(TAG, "discovery published (%d air entities)", AIR_METRIC_COUNT + 2);
}

static void mqtt_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg; (void)base;
    const esp_mqtt_event_handle_t e = data;
    switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_CONNECTED:
        s_connected = true;
        ESP_LOGI(TAG, "connected to the broker");
        // We restate what we know about the sensor, which may be down just as
        // the broker comes back.
        esp_mqtt_client_publish(s_client, s_avty_topic,
                                s_available ? "online" : "offline", 0, 1, 1);
        publish_discovery();
        break;
    case MQTT_EVENT_DISCONNECTED:
        s_connected = false;
        ESP_LOGW(TAG, "disconnected from the broker");
        break;
    case MQTT_EVENT_ERROR:
        if (e && e->error_handle) {
            ESP_LOGW(TAG, "mqtt error (type %d)", e->error_handle->error_type);
        }
        break;
    default:
        break;
    }
}

void ha_mqtt_start(void)
{
    const settings_t *cfg = settings_get();
    if (cfg->mqtt_uri[0] == '\0') {
        ESP_LOGW(TAG, "no broker configured, not publishing");
        return;
    }
    if (s_client) return;

    snprintf(s_state_topic, sizeof(s_state_topic), "%s/state", net_device_id());
    snprintf(s_avty_topic, sizeof(s_avty_topic), "%s/status", net_device_id());

    const esp_mqtt_client_config_t mcfg = {
        .broker.address.uri = cfg->mqtt_uri,
        .credentials.username = cfg->mqtt_user[0] ? cfg->mqtt_user : NULL,
        .credentials.authentication.password = cfg->mqtt_pass[0] ? cfg->mqtt_pass : NULL,
        .credentials.client_id = net_device_id(),
        .session.last_will = {
            .topic = s_avty_topic,
            .msg = "offline",
            .qos = 1,
            .retain = true,
        },
        .session.keepalive = 30,
        .network.reconnect_timeout_ms = 5000,
    };
    s_client = esp_mqtt_client_init(&mcfg);
    if (!s_client) {
        ESP_LOGE(TAG, "could not create the client for '%s'", cfg->mqtt_uri);
        return;
    }
    esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID, mqtt_event, NULL);
    esp_mqtt_client_start(s_client);
    ESP_LOGI(TAG, "client started towards %s", cfg->mqtt_uri);
}

void ha_mqtt_stop(void)
{
    if (!s_client) return;
    esp_mqtt_client_publish(s_client, s_avty_topic, "offline", 0, 1, 1);
    esp_mqtt_client_stop(s_client);
    esp_mqtt_client_destroy(s_client);
    s_client = NULL;
    s_connected = false;
}

bool ha_mqtt_connected(void) { return s_connected; }

void ha_mqtt_set_available(bool available)
{
    if (available == s_available) return;
    s_available = available;
    ESP_LOGW(TAG, "availability -> %s", available ? "online" : "offline");
    if (s_client && s_connected) {
        esp_mqtt_client_publish(s_client, s_avty_topic,
                                available ? "online" : "offline", 0, 1, 1);
    }
}

void ha_mqtt_publish(const air_sample_t *s)
{
    if (!s_client || !s_connected || !s->valid || !s_available) return;

    char json[512];
    int n = snprintf(json, sizeof(json), "{");
    for (int m = 0; m < AIR_METRIC_COUNT; m++) {
        // Metrics without data are omitted: HA keeps the last known value
        // instead of showing "unknown" while the sensor warms up.
        if (isnan(s->v[m])) continue;
        n += snprintf(json + n, sizeof(json) - n, "%s\"%s\":%.*f",
                      n > 1 ? "," : "", air_metric_key((air_metric_t)m),
                      air_metric_decimals((air_metric_t)m), s->v[m]);
    }
    // The level goes as a stable English identifier, NOT translated: if it
    // changed with the display language it would break Home Assistant
    // automations, which compare against the value.
    static const char *const NIVEL[] = {"good", "fair", "moderate", "poor", "bad"};
    const air_level_t lvl = air_overall(s);
    n += snprintf(json + n, sizeof(json) - n, "%s\"level\":\"%s\",\"rssi\":%d",
                  n > 1 ? "," : "",
                  lvl < AIR_LVL_COUNT ? NIVEL[lvl] : "unknown", net_rssi());

    pmu_status_t b;
    if (pmu_available() && pmu_read(&b) == ESP_OK && b.present) {
        n += snprintf(json + n, sizeof(json) - n,
                      ",\"bat\":%d,\"bat_mv\":%u,\"charging\":%s,\"usb\":%s",
                      b.percent, b.millivolts,
                      b.charging ? "true" : "false", b.vbus ? "true" : "false");
    }
    n += snprintf(json + n, sizeof(json) - n, "}");

    // RETAINED on purpose: whoever subscribes later (Home Assistant or
    // Homebridge on restart) gets the last state immediately instead of being
    // blind until the next send. Stale data if the device dies is already
    // covered by the availability topic with the last will.
    esp_mqtt_client_publish(s_client, s_state_topic, json, n, 0, 1);
}
