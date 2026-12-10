#include "sound.h"
#include "board.h"
#include "alarm_config.h"
#include "fork_features.h"

#include <math.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

static const char *TAG = "sound";

#define ES8311_ADDR 0x18

#define SAMPLE_RATE 16000
#define MCLK_MULT   256

static i2s_chan_handle_t s_tx;
static i2s_chan_handle_t s_rx;
static i2c_master_dev_handle_t s_codec;
static QueueHandle_t s_queue;
static bool s_ready;
static uint8_t s_volume = 60;

// --------------------------------------------------------------- codec
// The espressif/es8311 component uses the OLD I2C API (i2c_port_t) and we use
// the new one: they cannot coexist on the same port. So the sequence is done by
// hand, copied from that same component, with the clock dividers fixed for our
// only frequency (16 kHz with MCLK at 4.096 MHz: row {4096000, 16000,
// pre_div 1, mult 0, adc/dac_div 1, bclk_div 4, osr 0x10, lrck 0x00FF} of its
// table).
static esp_err_t reg_write(uint8_t reg, uint8_t val)
{
    const uint8_t b[2] = {reg, val};
    return i2c_master_transmit(s_codec, b, 2, 100);
}

static esp_err_t reg_read(uint8_t reg, uint8_t *val)
{
    return i2c_master_transmit_receive(s_codec, &reg, 1, val, 1, 100);
}

static esp_err_t codec_init(void)
{
    uint8_t v;
    ESP_RETURN_ON_ERROR(reg_write(0x00, 0x1F), TAG, "reset");
    vTaskDelay(pdMS_TO_TICKS(20));
    ESP_RETURN_ON_ERROR(reg_write(0x00, 0x00), TAG, "reset2");
    ESP_RETURN_ON_ERROR(reg_write(0x00, 0x80), TAG, "power on");

    // Clocks: all active, MCLK from the MCLK pin (this board wires it to
    // GPIO42; the old note about deriving it from BCLK was for another
    // revision).
    ESP_RETURN_ON_ERROR(reg_write(0x01, 0x3F), TAG, "clk");
    if (reg_read(0x02, &v) == ESP_OK) reg_write(0x02, v & 0x07);
    reg_write(0x03, 0x10);   // fs_mode 0, adc_osr 0x10
    reg_write(0x04, 0x10);   // dac_osr
    reg_write(0x05, 0x00);   // adc_div y dac_div a 1
    if (reg_read(0x06, &v) == ESP_OK) reg_write(0x06, (uint8_t)((v & 0xE0) | 0x03)); // bclk_div 4
    if (reg_read(0x07, &v) == ESP_OK) reg_write(0x07, (uint8_t)(v & 0xC0));          // lrck_h
    reg_write(0x08, 0xFF);   // lrck_l

    // Format: slave, I2S, 16 bits
    if (reg_read(0x00, &v) == ESP_OK) reg_write(0x00, (uint8_t)(v & 0xBF));
    reg_write(0x09, 3 << 2);
    reg_write(0x0A, 3 << 2);

    reg_write(0x0D, 0x01);   // power the analogue section
    reg_write(0x0E, 0x02);
    reg_write(0x12, 0x00);   // turn on the DAC
    reg_write(0x13, 0x10);   // output to the amplifier
    reg_write(0x1C, 0x6A);
    reg_write(0x37, 0x08);
    // fork.7: unmute the DAC explicitly. The resets in reg 0x00 above only
    // reset the digital blocks, NOT the registers, and the codec stays
    // powered across a reflash (USB). Other firmware (PrintSphere, through
    // esp_codec_dev) mutes the DAC in reg 0x31 between sounds; after
    // flashing this firmware over it the speaker stayed silent until a power
    // cycle (owner, 10-12-2026, confirmed by unplugging). 0x00 = DAC unmuted,
    // the reset default.
    reg_write(0x31, 0x00);
    return ESP_OK;
}

// A tone: frequency, duration and silence after.
typedef struct { uint16_t hz, ms, gap_ms; } tone_t;

static void play_tone(const tone_t *t)
{
    if (t->hz) {
        // Square wave: louder than a sine at the same amplitude and trivial to
        // generate. For a buzzer that is exactly what you want.
        const int samples = SAMPLE_RATE * t->ms / 1000;
        const int period = SAMPLE_RATE / t->hz;
        static int16_t buf[512];
        int done = 0;
        while (done < samples) {
            const int n = (samples - done > 512) ? 512 : samples - done;
            for (int i = 0; i < n; i++) {
                buf[i] = (((done + i) % period) < period / 2) ? 6000 : -6000;
            }
            size_t written = 0;
            i2s_channel_write(s_tx, buf, n * sizeof(int16_t), &written, 200);
            done += n;
        }
    }
    if (t->gap_ms) {
        static int16_t silencio[256] = {0};
        int samples = SAMPLE_RATE * t->gap_ms / 1000;
        while (samples > 0) {
            const int n = samples > 256 ? 256 : samples;
            size_t written = 0;
            i2s_channel_write(s_tx, silencio, n * sizeof(int16_t), &written, 200);
            samples -= n;
        }
    }
}

// Repeating-alarm state. Written by any task, read by sound_task.
static volatile int64_t s_ring_until_us;   // esp_timer time when the ring ends; 0 = stop
static volatile bool s_ring_active;        // sound_task is (or is about to be) ringing
static volatile int64_t s_snooze_until_us; // no ringing before this time
static volatile int64_t s_quiet_until_us;  // fork.6: quiet after a silence
// Ring pattern, set from the settings by sound_ring_config(). Read by
// sound_task at the start of each beep, so a change applies on the next one.
static volatile uint16_t s_ring_on_ms = ALARM_BEEP_ON_MS;
static volatile uint16_t s_ring_off_ms = ALARM_BEEP_OFF_MS;
static volatile uint16_t s_ring_hz = ALARM_BEEP_HZ;
static volatile uint16_t s_ring_max_s = ALARM_RING_MAX_S;

// Plays the on/off pattern until the deadline passes or someone stops it.
// Stop latency is at most one beep plus one gap (~1 s with the defaults).
static void ring_loop(void)
{
    bool amp_on = false;
    for (;;) {
        if (esp_timer_get_time() >= s_ring_until_us) {
            s_ring_active = false;
            // Re-check: sound_ring_start() may have extended the deadline
            // between the test above and clearing the flag.
            if (esp_timer_get_time() >= s_ring_until_us) break;
            s_ring_active = true;
        }
        if (!amp_on) {
            gpio_set_level(BOARD_I2S_PIN_PA_EN, 1);
            amp_on = true;
        }
        const tone_t beep = {s_ring_hz, s_ring_on_ms, 0};
        const tone_t gap = {0, 0, s_ring_off_ms};
        play_tone(&beep);
        if (esp_timer_get_time() < s_ring_until_us) play_tone(&gap);
    }
    if (amp_on) gpio_set_level(BOARD_I2S_PIN_PA_EN, 0);
}

// Without microphones the transmit channel runs only while a sound plays
// (upstream's behaviour before the sound meter existed). An enabled I2S
// channel holds the CPU clock at maximum, so this is what lets frequency
// scaling save power between alerts.
static void tx_on(void)
{
#if !FEATURE_MICROPHONE
    i2s_channel_enable(s_tx);
#endif
}

static void tx_off(void)
{
#if !FEATURE_MICROPHONE
    i2s_channel_disable(s_tx);
#endif
}

static void sound_task(void *arg)
{
    (void)arg;
    sound_effect_t fx;
    for (;;) {
        if (xQueueReceive(s_queue, &fx, portMAX_DELAY) != pdTRUE) continue;
        if (fx == SOUND_RING) {
            tx_on();
            ring_loop();
            tx_off();
            continue;
        }

        static const tone_t alerta[] = {{880, 180, 90}, {880, 180, 0}, {0, 0, 0}};
        static const tone_t despejado[] = {{880, 120, 20}, {660, 160, 0}, {0, 0, 0}};
        static const tone_t prueba[] = {{660, 120, 40}, {880, 120, 40}, {1100, 160, 0}, {0, 0, 0}};
        const tone_t *seq = fx == SOUND_ALERT ? alerta
                          : fx == SOUND_CLEAR ? despejado : prueba;

        // The amplifier is only on while sound plays: leaving it on puts a
        // constant hiss through the speaker. The transmit channel is NOT
        // turned off between alerts: in full duplex it generates MCLK, BCLK
        // and WS, and without them the microphones' ES7210 delivers nothing.
        // With auto_clear it sends silence, which cannot be heard because the
        // amplifier is still off.
        tx_on();
        gpio_set_level(BOARD_I2S_PIN_PA_EN, 1);
        for (const tone_t *t = seq; t->hz || t->gap_ms; t++) play_tone(t);
        gpio_set_level(BOARD_I2S_PIN_PA_EN, 0);
        tx_off();
    }
}

esp_err_t sound_init(i2c_master_bus_handle_t bus)
{
    const gpio_config_t pa = {
        .pin_bit_mask = 1ULL << BOARD_I2S_PIN_PA_EN,
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&pa), TAG, "pa_en");
    gpio_set_level(BOARD_I2S_PIN_PA_EN, 0);

    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true;
    // BOTH channels of the same port are created: the microphones (ES7210)
    // share MCLK, BCLK and WS with the speaker (ES8311), so the input cannot
    // go on another port. mic.c is what uses it.
#if FEATURE_MICROPHONE
    ESP_RETURN_ON_ERROR(i2s_new_channel(&chan_cfg, &s_tx, &s_rx), TAG, "i2s chan");
#else
    // No microphones (fork_features.h): transmit channel only.
    ESP_RETURN_ON_ERROR(i2s_new_channel(&chan_cfg, &s_tx, NULL), TAG, "i2s chan");
#endif

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,
                                                        I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            .mclk = BOARD_I2S_PIN_MCLK,
            .bclk = BOARD_I2S_PIN_BCLK,
            .ws   = BOARD_I2S_PIN_LRCLK,
            .dout = BOARD_I2S_PIN_DOUT,
            .din  = I2S_GPIO_UNUSED,
        },
    };
    std_cfg.clk_cfg.mclk_multiple = MCLK_MULT;
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_tx, &std_cfg), TAG, "i2s std");

    // Reception is stereo even though only one microphone matters: the chip
    // outputs two slots and the second is not a mic, it is the playback
    // reference. Discarding it is mic.c's job.
#if FEATURE_MICROPHONE
    i2s_std_config_t rx_cfg = std_cfg;
    rx_cfg.slot_cfg = (i2s_std_slot_config_t)
        I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
    rx_cfg.gpio_cfg.dout = I2S_GPIO_UNUSED;
    rx_cfg.gpio_cfg.din  = BOARD_I2S_PIN_DIN;
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_rx, &rx_cfg), TAG, "i2s std rx");
#endif

    const i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = ES8311_ADDR,
        .scl_speed_hz = 400000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bus, &dev_cfg, &s_codec), TAG, "add codec");

    uint8_t chip = 0;
    if (reg_read(0xFD, &chip) != ESP_OK) {
        ESP_LOGW(TAG, "the codec does not answer at 0x%02x", ES8311_ADDR);
        return ESP_ERR_NOT_FOUND;
    }
    ESP_RETURN_ON_ERROR(codec_init(), TAG, "codec");
    sound_set_volume(s_volume);

#if FEATURE_MICROPHONE
    // Always on: in full duplex the transmit channel generates the clocks the
    // microphones need.
    ESP_RETURN_ON_ERROR(i2s_channel_enable(s_tx), TAG, "i2s tx enable");
#endif

    s_queue = xQueueCreate(4, sizeof(sound_effect_t));
    ESP_RETURN_ON_FALSE(s_queue, ESP_ERR_NO_MEM, TAG, "queue");
    // On core 0 with networking: core 1 handles the display and the sensor.
    xTaskCreatePinnedToCore(sound_task, "sound", 3072, NULL, 4, NULL, 0);

    s_ready = true;
    ESP_LOGI(TAG, "audio ready (ES8311, %d Hz)", SAMPLE_RATE);
    return ESP_OK;
}

bool sound_available(void) { return s_ready; }

i2s_chan_handle_t sound_i2s_rx(void) { return s_rx; }

void sound_play(sound_effect_t fx)
{
    if (!s_ready) return;
    xQueueSend(s_queue, &fx, 0); // no waiting: a lost alert is not serious
}

void sound_ring_start(void)
{
    if (!s_ready) return;
    const int64_t now = esp_timer_get_time();
    if (now < s_snooze_until_us || now < s_quiet_until_us) return;
    s_ring_until_us = now + (int64_t)s_ring_max_s * 1000000;
    if (!s_ring_active) {
        s_ring_active = true;
        const sound_effect_t fx = SOUND_RING;
        if (xQueueSend(s_queue, &fx, 0) != pdTRUE) s_ring_active = false;
    }
}

void sound_ring_stop(void) { s_ring_until_us = 0; }

static uint16_t clamp16(uint16_t v, uint16_t lo, uint16_t hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

void sound_ring_config(uint16_t on_ms, uint16_t off_ms, uint16_t hz, uint16_t max_s)
{
    // Clamped here too: a zero frequency would divide by zero in play_tone().
    s_ring_on_ms = clamp16(on_ms, ALARM_BEEP_MS_MIN, ALARM_BEEP_MS_MAX);
    s_ring_off_ms = clamp16(off_ms, ALARM_BEEP_MS_MIN, ALARM_BEEP_MS_MAX);
    s_ring_hz = clamp16(hz, ALARM_BEEP_HZ_MIN, ALARM_BEEP_HZ_MAX);
    s_ring_max_s = clamp16(max_s, ALARM_RING_S_MIN, ALARM_RING_S_MAX);
}

bool sound_ringing(void) { return s_ring_active; }

void sound_snooze(uint32_t minutes)
{
    if (minutes > ALARM_SNOOZE_MAX_MIN) minutes = ALARM_SNOOZE_MAX_MIN;
    s_snooze_until_us = minutes ? esp_timer_get_time() + (int64_t)minutes * 60 * 1000000 : 0;
    if (minutes) sound_ring_stop();
    else s_quiet_until_us = 0; // "Cancel snooze" ends a quiet period too
}

void sound_silence(uint32_t quiet_min)
{
    if (quiet_min > ALARM_QUIET_MAX_MIN) quiet_min = ALARM_QUIET_MAX_MIN;
    sound_ring_stop();
    s_quiet_until_us = quiet_min ? esp_timer_get_time() + (int64_t)quiet_min * 60 * 1000000 : 0;
}

uint32_t sound_quiet_left_s(void)
{
    const int64_t left = s_quiet_until_us - esp_timer_get_time();
    return left > 0 ? (uint32_t)(left / 1000000) : 0;
}

uint32_t sound_snooze_left_s(void)
{
    const int64_t left = s_snooze_until_us - esp_timer_get_time();
    return left > 0 ? (uint32_t)(left / 1000000) : 0;
}

void sound_set_volume(uint8_t percent)
{
    if (percent > 100) percent = 100;
    s_volume = percent;
    if (s_codec) reg_write(0x32, percent ? (uint8_t)((percent * 256 / 100) - 1) : 0);
}
