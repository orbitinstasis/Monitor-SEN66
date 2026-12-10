// Driver for the Sensirion SEN66 over I2C (address 0x6B, 100 kHz max).
//
// The SEN66 shares its address with the board's QMI8658 IMU, so this driver
// creates and manages its OWN I2C bus (port 1) on the expansion header pins.
// See board.h.
//
// Protocol verified against Sensirion's official driver
// (github.com/Sensirion/raspberry-pi-i2c-sen66, generated from model 1.7.3).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#include "air.h"

// Bits from sen66_read_status()
#define SEN66_ST_FAN_ERROR    (1u << 4)
#define SEN66_ST_RHT_ERROR    (1u << 6)
#define SEN66_ST_GAS_ERROR    (1u << 7)
#define SEN66_ST_CO2_2_ERROR  (1u << 9)
#define SEN66_ST_HCHO_ERROR   (1u << 10)
#define SEN66_ST_PM_ERROR     (1u << 11)
#define SEN66_ST_CO2_1_ERROR  (1u << 12)
#define SEN66_ST_FAN_WARNING  (1u << 21)

// Brings up the bus and locates the sensor. If it does not answer on the pins
// in board.h and `autodetect` is true, it sweeps the candidate pairs and keeps
// whichever answers (reporting it on the console so it can be fixed in
// board.h).
esp_err_t sen66_init(bool autodetect);
// Releases the bus so it can be brought up again (recovery after failures).
void sen66_deinit(void);
void sen66_pins(int *sda, int *scl);
bool sen66_present(void);

// Configuration. All of these require the sensor stopped (call them before
// start).
esp_err_t sen66_set_temp_offset(float celsius);
esp_err_t sen66_set_altitude(uint16_t meters);
esp_err_t sen66_set_co2_asc(bool enabled);

// VOC algorithm state (8 bytes). The VOC indices are not an absolute
// measurement: the sensor learns the room over hours and then says whether
// things are better or worse than usual. Saving and restoring that state stops
// every restart from throwing the learning away.
//
// CAREFUL with the order: it can be read at any time, but WRITING it only
// works with the sensor STOPPED, and it is applied when the next measurement
// starts. Always restore BEFORE sen66_start().
#define SEN66_VOC_STATE_LEN 8
esp_err_t sen66_get_voc_state(uint8_t state[SEN66_VOC_STATE_LEN]);
esp_err_t sen66_set_voc_state(const uint8_t state[SEN66_VOC_STATE_LEN]);

esp_err_t sen66_start(void);
esp_err_t sen66_stop(void);

// ESP_OK if there was new data, ESP_ERR_NOT_FINISHED if the sensor does not
// have it ready yet (one arrives per second).
esp_err_t sen66_read(air_sample_t *out);
// fork.6 diagnostic: raw VOC and NOx ticks (0xFFFF = unknown). See sen66.c.
esp_err_t sen66_read_gas_raw(uint16_t *voc, uint16_t *nox);

esp_err_t sen66_serial(char *buf, size_t len);
esp_err_t sen66_product_name(char *buf, size_t len);
esp_err_t sen66_version(uint8_t *major, uint8_t *minor);
esp_err_t sen66_read_status(uint32_t *status);
esp_err_t sen66_reset(void);

// Starts the fan clean (10 s at maximum speed). Recommended once a week.
// Requires the sensor STOPPED (SEN6x datasheet 1.0, 4.8.23: "Available in:
// Idle mode"); while measuring it returns ACK and the fan does not spin (seen
// by the author of PR 4 with sensor firmware 4.0). You must wait >= 10 s
// before sen66_start(). Use fan_clean_run() from app_main.
esp_err_t sen66_fan_clean(void);

// Forced CO2 recalibration to a known reference value (e.g. 420 ppm outdoors).
// Requires the sensor stopped. `correction` returns the correction applied;
// 0xFFFF means it failed.
esp_err_t sen66_forced_co2_recal(uint16_t target_ppm, uint16_t *correction);

// ASCII text with the active errors, "OK" if there are none.
void sen66_status_text(uint32_t status, char *buf, size_t len);
