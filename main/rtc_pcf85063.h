// Mini-driver for the PCF85063 RTC (I2C 0x51). Firmware only.
//
// Original convention: the RTC stores LOCAL TIME (not UTC). Simpler for a
// gadget without a network; the summer/winter time change requires setting the
// time again (or it will come on its own once WiFi/NTP is integrated). Note:
// app_main now stores UTC in the RTC (see clock_to_rtc).
#pragma once

#include <time.h>
#include "driver/i2c_master.h"
#include "esp_err.h"

esp_err_t rtc_pcf85063_init(i2c_master_bus_handle_t bus);

// Reads the time. Returns ESP_ERR_INVALID_STATE if the RTC lost the time (OS
// bit: oscillator stopped at some point, e.g. no battery).
esp_err_t rtc_pcf85063_get(struct tm *out);

// Writes the time (and clears the OS bit).
esp_err_t rtc_pcf85063_set(const struct tm *t);
