// Mini-driver for the AXP2101 PMU (I2C 0x34) to read the battery state.
//
// Read only: the board boots with the rails already configured by the factory
// firmware, and touching them from here is the fast track to a black screen
// (BLDO1 powers the AMOLED).
//
// Registers verified against XPowersLib, which is what Waveshare's official
// example for this board uses.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

typedef struct {
    bool present;       // a battery is connected
    bool charging;      // it is charging right now
    bool vbus;          // there is external USB power
    int8_t percent;     // 0..100, -1 if unknown
    uint16_t millivolts;// cell voltage
} pmu_status_t;

esp_err_t pmu_init(i2c_master_bus_handle_t bus);

// Readings cached ~2 s: querying it over I2C every frame causes brightness
// flicker (lesson from CapsuleRadar).
esp_err_t pmu_read(pmu_status_t *out);
bool pmu_available(void);

// Charging diagnostics: USB input current limit and battery charge current, in
// mA. If the battery charges slowly, the first thing to check is whether
// either of them is low.
esp_err_t pmu_charge_limits(uint16_t *input_ma, uint16_t *charge_ma);

// Battery charge current. The AXP2101 starts at 200 mA from the factory, which
// with a 1000 mAh cell is almost 5 hours to fill it. It only accepts the steps
// in its table; the value is rounded down to the nearest one.
//
// Rule: do not exceed 0.5C. With 1000 mAh that is 500 mA.
esp_err_t pmu_set_charge_current(uint16_t ma);
