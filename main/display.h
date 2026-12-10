#pragma once

#include "driver/i2c_master.h"
#include "esp_err.h"
#include "lvgl.h"

// Brings up the CO5300 AMOLED (QSPI), the CST9217 touch panel and the LVGL
// port.
esp_err_t display_init(void);

lv_display_t *display_get(void);

// On-board I2C bus (shared with RTC/IMU/PMU). The SEN66 does NOT go here.
i2c_master_bus_handle_t display_i2c_bus(void);

// Brightness 0..255 via panel command 0x51 (this board has no backlight PWM).
// 0 turns it off completely.
void display_set_brightness(uint8_t level);
