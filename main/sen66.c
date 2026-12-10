#include "sen66.h"
#include "board.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_rom_sys.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "sen66";

#define SEN66_ADDR 0x6B

// Commands (see the header for the source)
#define CMD_START_MEASUREMENT   0x0021
#define CMD_STOP_MEASUREMENT    0x0104
#define CMD_GET_DATA_READY      0x0202
#define CMD_READ_VALUES         0x0300
#define CMD_READ_RAW_VALUES     0x0405 // SEN66: RH, T, VOC ticks, NOx ticks, CO2
#define CMD_FAN_CLEAN           0x5607
#define CMD_TEMP_OFFSET         0x60B2
#define CMD_VOC_ALGO_STATE      0x6181
#define CMD_FORCED_CO2_RECAL    0x6707
#define CMD_CO2_ASC             0x6711
#define CMD_SENSOR_ALTITUDE     0x6736
#define CMD_PRODUCT_NAME        0xD014
#define CMD_SERIAL_NUMBER       0xD033
#define CMD_GET_VERSION         0xD100
#define CMD_READ_STATUS         0xD206
#define CMD_DEVICE_RESET        0xD304

// "Unknown" values the sensor returns while warming up
#define UNKNOWN_U16 0xFFFF
#define UNKNOWN_I16 0x7FFF

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_dev;
static int s_sda = -1, s_scl = -1;
static bool s_present;

// The SEN66 protocol is write-wait-read, and the I2C driver's lock only covers
// each individual step. With the sensor task polling every 500 ms and the web
// server asking for the status, one would slip in between the other's write
// and read and the responses got crossed: /api/state would say "no response"
// with readings from a second ago right next to it.
static SemaphoreHandle_t s_mutex;

#define SEN66_LOCK()   do { if (s_mutex) xSemaphoreTake(s_mutex, portMAX_DELAY); } while (0)
#define SEN66_UNLOCK() do { if (s_mutex) xSemaphoreGive(s_mutex); } while (0)

// Wraps a call that uses the bus so it is atomic with respect to other tasks.
#define SEN66_GUARDED(expr) ({ SEN66_LOCK(); esp_err_t _e = (expr); SEN66_UNLOCK(); _e; })

// ------------------------------------------------------------------ CRC-8
// Polynomial 0x31, init 0xFF, not reflected (Sensirion)
static uint8_t crc8(const uint8_t *d, size_t n)
{
    uint8_t crc = 0xFF;
    for (size_t i = 0; i < n; i++) {
        crc ^= d[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc & 0x80) ? (uint8_t)((crc << 1) ^ 0x31) : (uint8_t)(crc << 1);
        }
    }
    return crc;
}

// --------------------------------------------------------------- transport
// Writes a 16-bit command followed by `nargs` words, each with its CRC, and
// waits `delay_ms` (the SEN66 does NOT use clock stretching: it NACKs while
// busy, hence the explicit wait from the datasheet).
static esp_err_t cmd_write(uint16_t cmd, const uint16_t *args, int nargs, int delay_ms)
{
    ESP_RETURN_ON_FALSE(s_dev, ESP_ERR_INVALID_STATE, TAG, "not initialised");

    uint8_t buf[2 + 8 * 3];
    ESP_RETURN_ON_FALSE(nargs <= 8, ESP_ERR_INVALID_ARG, TAG, "too many args");

    int n = 0;
    buf[n++] = (uint8_t)(cmd >> 8);
    buf[n++] = (uint8_t)(cmd & 0xFF);
    for (int i = 0; i < nargs; i++) {
        buf[n]     = (uint8_t)(args[i] >> 8);
        buf[n + 1] = (uint8_t)(args[i] & 0xFF);
        buf[n + 2] = crc8(&buf[n], 2);
        n += 3;
    }

    esp_err_t err = i2c_master_transmit(s_dev, buf, n, 100);
    if (err != ESP_OK) return err;
    if (delay_ms > 0) vTaskDelay(pdMS_TO_TICKS(delay_ms));
    return ESP_OK;
}

// Reads `nwords` words (3 bytes each on the bus: data + data + CRC).
static esp_err_t cmd_read(uint16_t *out, int nwords)
{
    ESP_RETURN_ON_FALSE(s_dev, ESP_ERR_INVALID_STATE, TAG, "not initialised");
    ESP_RETURN_ON_FALSE(nwords <= 16, ESP_ERR_INVALID_ARG, TAG, "read too long");

    uint8_t buf[16 * 3];
    ESP_RETURN_ON_ERROR(i2c_master_receive(s_dev, buf, nwords * 3, 200), TAG, "rx");

    for (int i = 0; i < nwords; i++) {
        const uint8_t *w = &buf[i * 3];
        if (crc8(w, 2) != w[2]) {
            ESP_LOGW(TAG, "bad CRC in word %d", i);
            return ESP_ERR_INVALID_CRC;
        }
        out[i] = (uint16_t)((w[0] << 8) | w[1]);
    }
    return ESP_OK;
}

static esp_err_t cmd_query(uint16_t cmd, int delay_ms, uint16_t *out, int nwords)
{
    ESP_RETURN_ON_ERROR(cmd_write(cmd, NULL, 0, delay_ms), TAG, "cmd %04x", cmd);
    return cmd_read(out, nwords);
}

// Converts words to a zero-terminated ASCII string (name / serial number)
static void words_to_ascii(const uint16_t *w, int nwords, char *buf, size_t len)
{
    // The sensor already returns the string zero-terminated and pads the rest
    // with zeros, so copying and guaranteeing the terminator is enough.
    size_t n = 0;
    for (int i = 0; i < nwords && n + 2 < len; i++) {
        buf[n++] = (char)(w[i] >> 8);
        buf[n++] = (char)(w[i] & 0xFF);
    }
    buf[n] = '\0';
}

// -------------------------------------------------------------------- init
// If the ESP32 restarts in the middle of a transaction (reflash, watchdog,
// reset button), the SEN66 is left sending its byte: it holds SDA low
// waiting for clock pulses that never arrive, and the bus is dead.
// It is released by giving it the missing pulses by hand and finishing with
// a STOP. This must be done BEFORE installing the driver, which takes the pins.
static void bus_recover(int sda, int scl)
{
    const gpio_config_t io = {
        .pin_bit_mask = (1ULL << sda) | (1ULL << scl),
        .mode = GPIO_MODE_INPUT_OUTPUT_OD, // open drain: nobody drives it high
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    if (gpio_config(&io) != ESP_OK) return;

    gpio_set_level(sda, 1);
    gpio_set_level(scl, 1);
    esp_rom_delay_us(10);

    int pulses = 0;
    while (gpio_get_level(sda) == 0 && pulses < 9) { // 9 = byte + ACK
        gpio_set_level(scl, 0);
        esp_rom_delay_us(5);
        gpio_set_level(scl, 1);
        esp_rom_delay_us(5);
        pulses++;
    }
    // STOP: SDA rises while SCL is high
    gpio_set_level(sda, 0);
    esp_rom_delay_us(5);
    gpio_set_level(scl, 1);
    esp_rom_delay_us(5);
    gpio_set_level(sda, 1);
    esp_rom_delay_us(5);

    if (pulses) ESP_LOGW(TAG, "I2C bus stuck, released with %d pulses", pulses);
    gpio_reset_pin(sda);
    gpio_reset_pin(scl);
}

static esp_err_t bus_open(int sda, int scl)
{
    const i2c_master_bus_config_t bus_cfg = {
        .i2c_port = BOARD_SEN66_I2C_PORT,
        .sda_io_num = sda,
        .scl_io_num = scl,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus_cfg, &s_bus), TAG, "bus %d/%d", sda, scl);

    const i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = SEN66_ADDR,
        .scl_speed_hz = 100000, // SEN66 maximum
    };
    esp_err_t err = i2c_master_bus_add_device(s_bus, &dev_cfg, &s_dev);
    if (err != ESP_OK) {
        i2c_del_master_bus(s_bus);
        s_bus = NULL;
    }
    return err;
}

static void bus_close(void)
{
    if (s_dev) { i2c_master_bus_rm_device(s_dev); s_dev = NULL; }
    if (s_bus) { i2c_del_master_bus(s_bus); s_bus = NULL; }
}

static esp_err_t sen66_product_name_unlocked(char *buf, size_t len);

// Checks that whatever answers at 0x6B really is a SEN6x and not something
// else.
static bool looks_like_sen66(void)
{
    char name[32] = {0};
    if (sen66_product_name_unlocked(name, sizeof(name)) != ESP_OK) return false;
    ESP_LOGI(TAG, "product: '%s'", name);
    return strncmp(name, "SEN6", 4) == 0;
}

esp_err_t sen66_init(bool autodetect)
{
    if (!s_mutex) s_mutex = xSemaphoreCreateMutex();
    static const int candidates[][2] = BOARD_SEN66_CANDIDATES;
    const int n = autodetect ? (int)(sizeof(candidates) / sizeof(candidates[0])) : 1;

    for (int i = 0; i < n; i++) {
        const int sda = (i == 0) ? BOARD_SEN66_PIN_SDA : candidates[i][0];
        const int scl = (i == 0) ? BOARD_SEN66_PIN_SCL : candidates[i][1];
        if (i > 0 && sda == BOARD_SEN66_PIN_SDA && scl == BOARD_SEN66_PIN_SCL) continue;

        bus_recover(sda, scl);
        if (bus_open(sda, scl) != ESP_OK) continue;

        // Retries: after a restart the sensor can take a while to respond
        // again, and a single pass reported it as missing (seen on the board).
        bool found = false;
        for (int attempt = 0; attempt < 3 && !found; attempt++) {
            if (attempt) vTaskDelay(pdMS_TO_TICKS(60));
            found = (i2c_master_probe(s_bus, SEN66_ADDR, 100) == ESP_OK) && looks_like_sen66();
        }

        if (found) {
            s_sda = sda;
            s_scl = scl;
            s_present = true;
            if (i > 0) {
                ESP_LOGW(TAG, "found at SDA=%d SCL=%d (not the ones in board.h);"
                              " set those values in BOARD_SEN66_PIN_*", sda, scl);
            } else {
                ESP_LOGI(TAG, "ready at SDA=%d SCL=%d", sda, scl);
            }
            return ESP_OK;
        }
        bus_close();
        if (i == 0 && autodetect) ESP_LOGW(TAG, "no answer at SDA=%d SCL=%d, sweeping header", sda, scl);
    }

    s_present = false;
    ESP_LOGE(TAG, "sensor not found (check I2C wiring, 3V3 and GND)");
    return ESP_ERR_NOT_FOUND;
}

void sen66_deinit(void)
{
    bus_close();
    s_present = false;
}

void sen66_pins(int *sda, int *scl) { *sda = s_sda; *scl = s_scl; }
bool sen66_present(void) { return s_present; }

// ------------------------------------------------------------ configuration
esp_err_t sen66_set_temp_offset(float celsius)
{
    // offset in 1/200 C, slope in 1/10000, time constant in s, slot 0..4. We
    // only touch the fixed offset of slot 0.
    const uint16_t args[4] = {
        (uint16_t)(int16_t)lrintf(celsius * 200.0f), 0, 0, 0,
    };
    return SEN66_GUARDED(cmd_write(CMD_TEMP_OFFSET, args, 4, 20));
}

esp_err_t sen66_set_altitude(uint16_t meters)
{
    return SEN66_GUARDED(cmd_write(CMD_SENSOR_ALTITUDE, &meters, 1, 20));
}

esp_err_t sen66_set_co2_asc(bool enabled)
{
    const uint16_t v = enabled ? 1 : 0;
    return SEN66_GUARDED(cmd_write(CMD_CO2_ASC, &v, 1, 20));
}

static esp_err_t sen66_get_voc_state_unlocked(uint8_t state[SEN66_VOC_STATE_LEN])
{
    uint16_t w[SEN66_VOC_STATE_LEN / 2];
    ESP_RETURN_ON_ERROR(cmd_query(CMD_VOC_ALGO_STATE, 20, w, SEN66_VOC_STATE_LEN / 2),
                        TAG, "get voc state");
    for (int i = 0; i < SEN66_VOC_STATE_LEN / 2; i++) {
        state[i * 2]     = (uint8_t)(w[i] >> 8);
        state[i * 2 + 1] = (uint8_t)(w[i] & 0xFF);
    }
    return ESP_OK;
}

esp_err_t sen66_set_voc_state(const uint8_t state[SEN66_VOC_STATE_LEN])
{
    uint16_t w[SEN66_VOC_STATE_LEN / 2];
    for (int i = 0; i < SEN66_VOC_STATE_LEN / 2; i++) {
        w[i] = (uint16_t)((state[i * 2] << 8) | state[i * 2 + 1]);
    }
    // Only takes effect with the sensor stopped; while running it is silently
    // ignored.
    return SEN66_GUARDED(cmd_write(CMD_VOC_ALGO_STATE, w, SEN66_VOC_STATE_LEN / 2, 20));
}

// -------------------------------------------------------------- measurement
esp_err_t sen66_start(void)
{
    return SEN66_GUARDED(cmd_write(CMD_START_MEASUREMENT, NULL, 0, 50));
}

esp_err_t sen66_stop(void)
{
    return SEN66_GUARDED(cmd_write(CMD_STOP_MEASUREMENT, NULL, 0, 1400));
}

static float scaled_u16(uint16_t raw, float div)
{
    return (raw == UNKNOWN_U16) ? NAN : (float)raw / div;
}

static float scaled_i16(uint16_t raw, float div)
{
    const int16_t v = (int16_t)raw;
    return (v == UNKNOWN_I16) ? NAN : (float)v / div;
}

static esp_err_t sen66_read_unlocked(air_sample_t *out)
{
    uint16_t ready[1];
    ESP_RETURN_ON_ERROR(cmd_query(CMD_GET_DATA_READY, 20, ready, 1), TAG, "data ready");
    // high word = padding, low word = flag
    if ((ready[0] & 0xFF) == 0) return ESP_ERR_NOT_FINISHED;

    uint16_t w[9];
    ESP_RETURN_ON_ERROR(cmd_query(CMD_READ_VALUES, 20, w, 9), TAG, "read values");

    out->v[AIR_PM1]  = scaled_u16(w[0], 10.0f);
    out->v[AIR_PM25] = scaled_u16(w[1], 10.0f);
    out->v[AIR_PM4]  = scaled_u16(w[2], 10.0f);
    out->v[AIR_PM10] = scaled_u16(w[3], 10.0f);
    out->v[AIR_HUM]  = scaled_i16(w[4], 100.0f);
    out->v[AIR_TEMP] = scaled_i16(w[5], 200.0f);
    out->v[AIR_VOC]  = scaled_i16(w[6], 10.0f);
    out->v[AIR_NOX]  = scaled_i16(w[7], 10.0f);
    out->v[AIR_CO2]  = (w[8] == UNKNOWN_U16) ? NAN : (float)w[8];
    out->valid = true;
    out->age_s = 0;
    return ESP_OK;
}

// ------------------------------------------------------------ information
static esp_err_t sen66_serial_unlocked(char *buf, size_t len)
{
    uint16_t w[16];
    ESP_RETURN_ON_ERROR(cmd_query(CMD_SERIAL_NUMBER, 20, w, 16), TAG, "serial");
    words_to_ascii(w, 16, buf, len);
    return ESP_OK;
}

static esp_err_t sen66_product_name_unlocked(char *buf, size_t len)
{
    uint16_t w[16];
    ESP_RETURN_ON_ERROR(cmd_query(CMD_PRODUCT_NAME, 20, w, 16), TAG, "name");
    words_to_ascii(w, 16, buf, len);
    return ESP_OK;
}

static esp_err_t sen66_version_unlocked(uint8_t *major, uint8_t *minor)
{
    uint16_t w[1];
    ESP_RETURN_ON_ERROR(cmd_query(CMD_GET_VERSION, 20, w, 1), TAG, "version");
    *major = (uint8_t)(w[0] >> 8);
    *minor = (uint8_t)(w[0] & 0xFF);
    return ESP_OK;
}

static esp_err_t sen66_read_status_unlocked(uint32_t *status)
{
    uint16_t w[2];
    ESP_RETURN_ON_ERROR(cmd_query(CMD_READ_STATUS, 20, w, 2), TAG, "status");
    *status = ((uint32_t)w[0] << 16) | w[1];
    return ESP_OK;
}

esp_err_t sen66_reset(void)
{
    return SEN66_GUARDED(cmd_write(CMD_DEVICE_RESET, NULL, 0, 1200));
}

esp_err_t sen66_fan_clean(void)
{
    return SEN66_GUARDED(cmd_write(CMD_FAN_CLEAN, NULL, 0, 20));
}

static esp_err_t sen66_forced_co2_recal_unlocked(uint16_t target_ppm, uint16_t *correction)
{
    ESP_RETURN_ON_ERROR(cmd_write(CMD_FORCED_CO2_RECAL, &target_ppm, 1, 500),
                        TAG, "recal");
    uint16_t w[1];
    ESP_RETURN_ON_ERROR(cmd_read(w, 1), TAG, "recal rx");
    if (correction) *correction = w[0];
    return (w[0] == 0xFFFF) ? ESP_FAIL : ESP_OK;
}

void sen66_status_text(uint32_t status, char *buf, size_t len)
{
    static const struct { uint32_t bit; const char *txt; } k[] = {
        {SEN66_ST_FAN_ERROR,   "fan"},
        {SEN66_ST_RHT_ERROR,   "temp/hum"},
        {SEN66_ST_GAS_ERROR,   "VOC/NOx"},
        {SEN66_ST_CO2_1_ERROR, "CO2"},
        {SEN66_ST_CO2_2_ERROR, "CO2(2)"},
        {SEN66_ST_HCHO_ERROR,  "HCHO"},
        {SEN66_ST_PM_ERROR,    "particulates"},
        {SEN66_ST_FAN_WARNING, "fan warning"},
    };
    buf[0] = '\0';
    size_t n = 0;
    for (size_t i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        if (!(status & k[i].bit)) continue;
        int w = snprintf(buf + n, len - n, "%s%s", n ? ", " : "", k[i].txt);
        if (w <= 0 || (size_t)w >= len - n) break;
        n += (size_t)w;
    }
    if (!n) snprintf(buf, len, "OK");
}

// ---------------------------------------------------------------- wrappers
// Everything that touches the bus goes through here: a write-wait-read
// sequence must be atomic with respect to the other tasks.
esp_err_t sen66_read(air_sample_t *out) { return SEN66_GUARDED(sen66_read_unlocked(out)); }

// fork.6 diagnostic. "Read Measured Raw Values" for the SEN66 (0x0405, 20 ms,
// only while measuring) returns five words: raw RH (int16 / 100), raw T
// (int16 / 200), raw VOC ticks (uint16), raw NOx ticks (uint16) and raw CO2
// (uint16 ppm). Unknown = 0xFFFF; the NOx ticks read 0xFFFF for the first
// 10-11 s after power-on. Word order and code checked against Sensirion's
// SEN6x documentation as quoted by the sen66-interface and python-i2c-sen65
// drivers (10-12-2026). Ticks are proportional to the log of the sensor
// resistance: a working pixel wobbles by a few ticks even in clean air.
static esp_err_t sen66_read_gas_raw_unlocked(uint16_t *voc, uint16_t *nox)
{
    uint16_t w[5];
    ESP_RETURN_ON_ERROR(cmd_query(CMD_READ_RAW_VALUES, 20, w, 5), TAG, "raw values");
    *voc = w[2];
    *nox = w[3];
    return ESP_OK;
}
esp_err_t sen66_read_gas_raw(uint16_t *voc, uint16_t *nox)
{
    return SEN66_GUARDED(sen66_read_gas_raw_unlocked(voc, nox));
}
esp_err_t sen66_serial(char *buf, size_t len) { return SEN66_GUARDED(sen66_serial_unlocked(buf, len)); }
esp_err_t sen66_product_name(char *buf, size_t len) { return SEN66_GUARDED(sen66_product_name_unlocked(buf, len)); }
esp_err_t sen66_version(uint8_t *ma, uint8_t *mi) { return SEN66_GUARDED(sen66_version_unlocked(ma, mi)); }
esp_err_t sen66_read_status(uint32_t *st) { return SEN66_GUARDED(sen66_read_status_unlocked(st)); }
esp_err_t sen66_get_voc_state(uint8_t st[SEN66_VOC_STATE_LEN]) { return SEN66_GUARDED(sen66_get_voc_state_unlocked(st)); }
esp_err_t sen66_forced_co2_recal(uint16_t ppm, uint16_t *corr) { return SEN66_GUARDED(sen66_forced_co2_recal_unlocked(ppm, corr)); }
