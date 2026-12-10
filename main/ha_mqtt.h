// Publishing to Home Assistant over MQTT with auto-discovery.
//
// On connect it publishes a retained discovery message for each metric under
// <prefix>/sensor/<id>/<key>/config, so the device appears in HA on its own as
// a single device with all its entities. The state goes as a single JSON to
// <id>/state and availability (with LWT) to <id>/status.
#pragma once

#include <stdbool.h>

#include "air.h"

void ha_mqtt_start(void);
void ha_mqtt_stop(void);
bool ha_mqtt_connected(void);

// Publishes the current sample. Does not block (queues in the MQTT client).
// Publishes nothing if the device is marked unavailable.
void ha_mqtt_publish(const air_sample_t *s);

// Marks the device as available or not. Without this, if the sensor stops
// responding, Home Assistant would keep showing the last known value as if it
// were current: stale data dressed up as fresh.
void ha_mqtt_set_available(bool available);
