// Local web server: status panel, configuration and OTA update. All local, no
// cloud. Listens on port 80 both on the home network and on the configuration
// access point (192.168.4.1).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#include "air.h"
#include "history.h"

// Callback the server uses to ask for the latest sample (whoever implements it
// protects access to the shared state).
typedef void (*webcfg_sample_fn)(air_sample_t *out);

esp_err_t webcfg_start(webcfg_sample_fn get_sample);

// Forced CO2 recalibration. The panel only REQUESTS it; the sensor task runs
// it, because the command requires measurement STOPPED and doing the
// stop/start from the server thread would clash with the once-a-second
// reading. `request` returns false if it cannot be accepted right now, and
// `status` gives the text of the last attempt to show in the panel.
typedef bool (*webcfg_recal_fn)(uint16_t target_ppm);
typedef void (*webcfg_recal_status_fn)(char *out, size_t len);

void webcfg_set_co2_recal(webcfg_recal_fn request, webcfg_recal_status_fn status);

// Stop and start measurement by hand, for diagnostics. Same route as the
// recalibration: the panel only requests it. Stopped, NOTHING is measured.
typedef bool (*webcfg_fan_fn)(bool on);
void webcfg_set_fan(webcfg_fan_fn fn);

// Fan clean. Like the recalibration: the panel only requests it, sensor_task
// runs it (the command requires the sensor stopped).
typedef bool (*webcfg_fanclean_fn)(void);
void webcfg_set_fan_clean(webcfg_fanclean_fn fn);

// History for the web panel's chart and CSV export (/api/history). The
// getter returns the shared ring buffer; it is read without a lock, like the
// on-screen charts do, so at worst one minute's slot is momentarily torn.
typedef const air_history_t *(*webcfg_history_fn)(void);
void webcfg_set_history(webcfg_history_fn fn);
