#include "pmu_axp2101.h"

#include <string.h>

#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "axp2101";

#define AXP_ADDR              0x34
#define REG_STATUS1           0x00  // bit3: battery connected; bit5: VBUS valid
#define REG_STATUS2           0x01  // bits6:5 == 01 charging; bit3: VBUS absent
#define REG_IC_TYPE           0x03
#define REG_GAUGE_WDT_CTRL    0x18  // bit3: fuel gauge
#define REG_ADC_CHANNEL_CTRL  0x30  // bit0: measure battery voltage
#define REG_ADC_DATA0         0x34  // voltage: H5 at 0x34, L8 at 0x35
#define REG_BAT_DET_CTRL      0x68  // bit0: battery detection
#define REG_BAT_PERCENT       0xA4
#define REG_INPUT_CUR_LIMIT   0x16  // bits2:0 input limit
#define REG_ICC_CHG_SET       0x62  // bits4:0 charge current

#define CACHE_US (2 * 1000 * 1000)

static i2c_master_dev_handle_t s_dev;
static pmu_status_t s_cache;
static int64_t s_cache_us;

static esp_err_t rd(uint8_t reg, uint8_t *val)
{
    return i2c_master_transmit_receive(s_dev, &reg, 1, val, 1, 100);
}

static esp_err_t wr(uint8_t reg, uint8_t val)
{
    const uint8_t buf[2] = {reg, val};
    return i2c_master_transmit(s_dev, buf, 2, 100);
}

static esp_err_t set_bit(uint8_t reg, int bit)
{
    uint8_t v;
    ESP_RETURN_ON_ERROR(rd(reg, &v), TAG, "rd %02x", reg);
    return wr(reg, (uint8_t)(v | (1u << bit)));
}

esp_err_t pmu_init(i2c_master_bus_handle_t bus)
{
    const i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = AXP_ADDR,
        .scl_speed_hz = 400000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bus, &cfg, &s_dev), TAG, "add dev");

    uint8_t id = 0;
    if (rd(REG_IC_TYPE, &id) != ESP_OK) {
        ESP_LOGW(TAG, "no answer at 0x%02x", AXP_ADDR);
        s_dev = NULL;
        return ESP_ERR_NOT_FOUND;
    }
    ESP_LOGI(TAG, "PMU presente (IC type 0x%02x)", id);

    // We only turn on what is needed to measure. We do NOT touch the rails:
    // BLDO1 powers the AMOLED and turning it off leaves the screen black with
    // no error.
    set_bit(REG_BAT_DET_CTRL, 0);      // battery detection
    set_bit(REG_ADC_CHANNEL_CTRL, 0);  // battery voltage ADC
    set_bit(REG_GAUGE_WDT_CTRL, 3);    // fuel gauge (the % at 0xA4)
    s_cache_us = 0;
    return ESP_OK;
}

bool pmu_available(void) { return s_dev != NULL; }

esp_err_t pmu_charge_limits(uint16_t *input_ma, uint16_t *charge_ma)
{
    if (!s_dev) return ESP_ERR_INVALID_STATE;

    // AXP2101 tables (via XPowersLib, which is what Waveshare uses).
    static const uint16_t entrada[] = {100, 500, 900, 1000, 1500, 2000};
    static const uint16_t carga[] = {
        0, 0, 0, 0, 100, 125, 150, 175, 200, 300, 400, 500,
        600, 700, 800, 900, 1000,
    };

    uint8_t v = 0;
    ESP_RETURN_ON_ERROR(rd(REG_INPUT_CUR_LIMIT, &v), TAG, "in lim");
    const uint8_t i = v & 0x07;
    *input_ma = (i < sizeof(entrada) / sizeof(entrada[0])) ? entrada[i] : 0;

    ESP_RETURN_ON_ERROR(rd(REG_ICC_CHG_SET, &v), TAG, "icc");
    const uint8_t c = v & 0x1F;
    *charge_ma = (c < sizeof(carga) / sizeof(carga[0])) ? carga[c] : 0;
    return ESP_OK;
}

esp_err_t pmu_set_charge_current(uint16_t ma)
{
    if (!s_dev) return ESP_ERR_INVALID_STATE;

    // Same steps as the read table; we look for the largest one that does not
    // exceed what was requested, never above it.
    static const struct { uint8_t code; uint16_t ma; } tabla[] = {
        {4, 100}, {5, 125}, {6, 150}, {7, 175}, {8, 200}, {9, 300},
        {10, 400}, {11, 500}, {12, 600}, {13, 700}, {14, 800}, {15, 900},
        {16, 1000},
    };
    uint8_t code = tabla[0].code;
    uint16_t elegido = tabla[0].ma;
    for (size_t i = 0; i < sizeof(tabla) / sizeof(tabla[0]); i++) {
        if (tabla[i].ma <= ma) { code = tabla[i].code; elegido = tabla[i].ma; }
    }

    uint8_t v = 0;
    ESP_RETURN_ON_ERROR(rd(REG_ICC_CHG_SET, &v), TAG, "rd icc");
    ESP_RETURN_ON_ERROR(wr(REG_ICC_CHG_SET, (uint8_t)((v & 0xE0) | code)), TAG, "wr icc");
    ESP_LOGI(TAG, "charge current set to %u mA", elegido);
    return ESP_OK;
}

esp_err_t pmu_read(pmu_status_t *out)
{
    if (!s_dev) return ESP_ERR_INVALID_STATE;

    const int64_t now = esp_timer_get_time();
    if (s_cache_us && now - s_cache_us < CACHE_US) {
        *out = s_cache;
        return ESP_OK;
    }

    uint8_t st1 = 0, st2 = 0, pct = 0, vh = 0, vl = 0;
    ESP_RETURN_ON_ERROR(rd(REG_STATUS1, &st1), TAG, "status1");
    ESP_RETURN_ON_ERROR(rd(REG_STATUS2, &st2), TAG, "status2");

    pmu_status_t s = {0};
    s.present = (st1 >> 3) & 1;
    s.charging = ((st2 >> 5) & 0x03) == 0x01;
    // BOTH conditions are needed: STATUS2 bit3 saying there is VBUS and
    // STATUS1 bit5 saying it is valid. Checking only the first, the device
    // kept believing it was plugged in with the cable out, and the battery
    // profile never activated.
    s.vbus = !((st2 >> 3) & 1) && ((st1 >> 5) & 1);
    s.percent = -1;

    if (s.present) {
        if (rd(REG_BAT_PERCENT, &pct) == ESP_OK && pct <= 100) s.percent = (int8_t)pct;
        if (rd(REG_ADC_DATA0, &vh) == ESP_OK && rd(REG_ADC_DATA0 + 1, &vl) == ESP_OK) {
            s.millivolts = (uint16_t)(((vh & 0x1F) << 8) | vl);
        }
    }

    s_cache = s;
    s_cache_us = now;
    *out = s;
    return ESP_OK;
}
