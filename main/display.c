#include "display.h"
#include "board.h"

#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_lcd_co5300.h"
#include "esp_lcd_panel_interface.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_touch.h"
#include "esp_lcd_touch_cst9217.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "esp_lvgl_port.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <string.h>

static const char *TAG = "display";

#define LCD_CMD_BRIGHTNESS 0x51 // write display brightness (MIPI DCS)
#define LCD_CMD_WRCTRLD    0x53 // write CTRL display: bit 5 (BCTRL) enables brightness

// In QSPI mode the CO5300 only accepts a command wrapped as
// (opcode 0x02 << 24) | (command << 8). The esp_lcd_co5300 driver does that for
// its own commands, but a raw esp_lcd_panel_io_tx_param() call does not, and
// upstream sent a bare 0x51: the panel ignored it, so the brightness setting
// (web slider, dimming) never changed anything (owner-reported, 09-12-2026).
// PrintSphere's BSP for this same board wraps it like this.
#define CO5300_QSPI_CMD(c) ((int)((0x02u << 24) | (((unsigned)(c) & 0xFFu) << 8)))


static lv_display_t *s_disp;
static i2c_master_bus_handle_t s_i2c_bus;
static esp_lcd_panel_io_handle_t s_panel_io;
static esp_lcd_panel_handle_t s_panel;
static bool s_disp_on = true;

// ------------------------------------------------- PSRAM buffer + staging
// fork.4: LVGL draws into a buffer in PSRAM (8 MB, plenty) instead of a big
// internal DMA buffer (up to 144 KB, which left only ~42 KB of internal heap).
// The SPI DMA cannot read PSRAM (upstream tried: "transmit failed" +
// watchdog), so each flush is copied to the panel in strips of
// DISPLAY_STAGE_ROWS rows through two small internal DMA buffers used in
// turn: while one strip goes out by DMA, the CPU copies the next. Same
// technique as PrintSphere's driver for this board.
//
// Safety of the two-slot scheme: every esp_lcd_panel_draw_bitmap() first
// sends the window commands (CASET/RASET) with tx_param, which waits for all
// queued colour transfers to finish. So when strip k+1 is copied into the slot
// strip k-1 used, strip k-1 has already gone out.
//
// If the screen feels slower than before, this is the first suspect: set
// DISPLAY_PSRAM_BUFFER to 0 to go back to the old internal buffer, or try more
// staging rows. (Owner asked to be reminded of this if he reports slowness.)
// Owner's A/B on the device (10-12-2026): at 0, swiping is smoother but the
// screen tears and only 32 KB of internal heap is left at boot (82 KB at 1).
// Kept at 1; tear-free sync on the TE pin is planned (CLAUDE.md, fork.7).
#define DISPLAY_PSRAM_BUFFER 1
#define DISPLAY_STAGE_ROWS   16   // even: keeps every strip 2 px aligned

#if DISPLAY_PSRAM_BUFFER // fork.6: compiled only when used (no unused warnings at 0)
static esp_lcd_panel_t s_stage_panel;   // wrapper handed to esp_lvgl_port
static esp_lcd_panel_handle_t s_real_panel;
static uint16_t *s_stage;               // 2 slots of H_RES x DISPLAY_STAGE_ROWS
static uint8_t s_stage_slot;

static esp_err_t stage_draw_bitmap(esp_lcd_panel_t *p, int x1, int y1, int x2, int y2,
                                   const void *data)
{
    (void)p;
    if (!data || !esp_ptr_external_ram(data)) {
        return esp_lcd_panel_draw_bitmap(s_real_panel, x1, y1, x2, y2, data);
    }
    const int w = x2 - x1, h = y2 - y1;
    if (w <= 0 || h <= 0 || w > BOARD_LCD_H_RES) return ESP_ERR_INVALID_ARG;
    const size_t slot_px = (size_t)BOARD_LCD_H_RES * DISPLAY_STAGE_ROWS;
    const uint16_t *src = data;
    for (int y = 0; y < h;) {
        const int rows = (h - y) > DISPLAY_STAGE_ROWS ? DISPLAY_STAGE_ROWS : (h - y);
        uint16_t *dst = s_stage + (size_t)s_stage_slot * slot_px;
        s_stage_slot ^= 1;
        memcpy(dst, src + (size_t)y * w, (size_t)w * rows * sizeof(uint16_t));
        esp_err_t err = esp_lcd_panel_draw_bitmap(s_real_panel, x1, y1 + y, x2, y1 + y + rows, dst);
        if (err != ESP_OK) return err;
        y += rows;
    }
    return ESP_OK;
}

// Everything else goes straight to the real panel.
static esp_err_t stage_reset(esp_lcd_panel_t *p) { (void)p; return esp_lcd_panel_reset(s_real_panel); }
static esp_err_t stage_init(esp_lcd_panel_t *p) { (void)p; return esp_lcd_panel_init(s_real_panel); }
static esp_err_t stage_del(esp_lcd_panel_t *p) { (void)p; return esp_lcd_panel_del(s_real_panel); }
static esp_err_t stage_mirror(esp_lcd_panel_t *p, bool mx, bool my) { (void)p; return esp_lcd_panel_mirror(s_real_panel, mx, my); }
static esp_err_t stage_swap_xy(esp_lcd_panel_t *p, bool sw) { (void)p; return esp_lcd_panel_swap_xy(s_real_panel, sw); }
static esp_err_t stage_set_gap(esp_lcd_panel_t *p, int x, int y) { (void)p; return esp_lcd_panel_set_gap(s_real_panel, x, y); }
static esp_err_t stage_invert(esp_lcd_panel_t *p, bool inv) { (void)p; return esp_lcd_panel_invert_color(s_real_panel, inv); }
static esp_err_t stage_on_off(esp_lcd_panel_t *p, bool on) { (void)p; return esp_lcd_panel_disp_on_off(s_real_panel, on); }
static esp_err_t stage_sleep(esp_lcd_panel_t *p, bool sl) { (void)p; return esp_lcd_panel_disp_sleep(s_real_panel, sl); }
#endif // DISPLAY_PSRAM_BUFFER

// Returns the panel handle to give esp_lvgl_port: the staging wrapper if the
// staging buffers could be allocated, otherwise the real panel (and *psram is
// set false so the caller keeps the old internal buffer).
static esp_lcd_panel_handle_t stage_wrap(esp_lcd_panel_handle_t real, bool *psram)
{
    *psram = false;
#if DISPLAY_PSRAM_BUFFER
    s_stage = heap_caps_malloc((size_t)2 * BOARD_LCD_H_RES * DISPLAY_STAGE_ROWS * sizeof(uint16_t),
                               MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
    if (!s_stage || !heap_caps_get_free_size(MALLOC_CAP_SPIRAM)) {
        free(s_stage);
        s_stage = NULL;
        ESP_LOGW(TAG, "PSRAM buffer not possible, using the internal buffer");
        return real;
    }
    s_real_panel = real;
    s_stage_panel = (esp_lcd_panel_t){
        .reset = stage_reset, .init = stage_init, .del = stage_del,
        .draw_bitmap = stage_draw_bitmap, .mirror = stage_mirror, .swap_xy = stage_swap_xy,
        .set_gap = stage_set_gap, .invert_color = stage_invert, .disp_on_off = stage_on_off,
        .disp_sleep = stage_sleep,
    };
    *psram = true;
    return &s_stage_panel;
#else
    return real;
#endif
}

// ----------------------------------------------------------------- touch
// Replacement for lvgl_port_add_touch(): does exactly the same except for one
// thing, the read does NOT abort. esp_lvgl_port wraps esp_lcd_touch_read_data()
// in ESP_ERROR_CHECK, and an occasional invalid response from the CST9217 (seen
// right when the WiFi radio starts) rebooted the whole device. The error was
// 0x108 (ESP_ERR_INVALID_RESPONSE), which the driver only returns when the
// confirmation byte is not 0xAB: the I2C read did happen. A real NACK is
// retried 5 times and comes out as ESP_FAIL; both are tolerated here. If
// someone enables OTA rollback (it is not enabled here), that panic on first
// boot would also discard the new image.
// A failed touch read means "no touch", not "die".
// (Upstream: esp-bsp #700; the 2.7.2 fix only covers the encoder case.)
static lv_indev_t *s_touch_indev;

static void IRAM_ATTR touch_isr_cb(esp_lcd_touch_handle_t tp)
{
    (void)tp;
    lvgl_port_task_wake(LVGL_PORT_EVENT_TOUCH, s_touch_indev);
}

static void touch_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    esp_lcd_touch_handle_t tp = lv_indev_get_driver_data(indev);
    esp_lcd_touch_point_data_t pts[CONFIG_ESP_LCD_TOUCH_MAX_POINTS] = {0};
    uint8_t cnt = 0;

    if (esp_lcd_touch_read_data(tp) != ESP_OK ||
        esp_lcd_touch_get_data(tp, pts, &cnt, CONFIG_ESP_LCD_TOUCH_MAX_POINTS) != ESP_OK) {
        // Logged, but without flooding the log if the bus is having a bad day.
        static unsigned fails;
        if ((++fails & 0x3F) == 1) ESP_LOGW(TAG, "touch read failed (x%u)", fails);
        data->state = LV_INDEV_STATE_RELEASED;
        return;
    }
    if (cnt > 0) {
        data->point.x = pts[0].x;
        data->point.y = pts[0].y;
        data->state = LV_INDEV_STATE_PRESSED;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

static esp_err_t touch_attach(lv_display_t *disp, esp_lcd_touch_handle_t touch)
{
    const bool has_int = (BOARD_TOUCH_PIN_INT != GPIO_NUM_NC);

    lvgl_port_lock(0);
    s_touch_indev = lv_indev_create();
    if (s_touch_indev) {
        lv_indev_set_type(s_touch_indev, LV_INDEV_TYPE_POINTER);
        // With INT, LVGL only reads when the ISR wakes the task (as the port
        // does); without INT, it polls at its own pace.
        if (has_int) lv_indev_set_mode(s_touch_indev, LV_INDEV_MODE_EVENT);
        lv_indev_set_read_cb(s_touch_indev, touch_read_cb);
        lv_indev_set_disp(s_touch_indev, disp);
        lv_indev_set_driver_data(s_touch_indev, touch);
    }
    lvgl_port_unlock();
    ESP_RETURN_ON_FALSE(s_touch_indev, ESP_ERR_NO_MEM, TAG, "touch indev");

    // The ISR is registered AFTER creating the indev: that way it never wakes
    // the task with a null pointer.
    if (has_int) {
        ESP_RETURN_ON_ERROR(esp_lcd_touch_register_interrupt_callback(touch, touch_isr_cb),
                            TAG, "touch isr");
    }
    return ESP_OK;
}

// QSPI AMOLEDs (CO5300) require flush windows aligned to 2 px; with odd edges
// the panel paints garbage (green lines) at the area's borders. We round every
// invalidated area to an even start / odd end.
static void round_area_cb(lv_event_t *e)
{
    lv_area_t *a = lv_event_get_param(e);
    a->x1 &= ~1;
    a->y1 &= ~1;
    a->x2 |= 1;
    a->y2 |= 1;
}

// The panel's GRAM is larger than the 466 visible px, and areas LVGL never
// paints show garbage. set_gap does not cover every combination with rotation:
// we sweep the whole GRAM to black once (on AMOLED black = pixel off, so it is
// never seen again).
static void panel_clear_gram(esp_lcd_panel_handle_t panel)
{
    const int gram = 480, stripe = 24;
    uint8_t *black = heap_caps_calloc(1, gram * stripe * 2,
                                      MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!black) return;
    for (int y = 0; y < gram; y += stripe) {
        esp_lcd_panel_draw_bitmap(panel, 0, y, gram, y + stripe, black);
    }
    vTaskDelay(pdMS_TO_TICKS(100)); // transfers are queued via DMA
    free(black);
}

static esp_err_t panel_init(esp_lcd_panel_handle_t *out_panel)
{
    const spi_bus_config_t bus_cfg = CO5300_PANEL_BUS_QSPI_CONFIG(
        BOARD_LCD_PIN_PCLK,
        BOARD_LCD_PIN_DATA0, BOARD_LCD_PIN_DATA1,
        BOARD_LCD_PIN_DATA2, BOARD_LCD_PIN_DATA3,
        BOARD_LCD_H_RES * BOARD_LCD_V_RES * 2);
    ESP_RETURN_ON_ERROR(spi_bus_initialize(BOARD_LCD_QSPI_HOST, &bus_cfg, SPI_DMA_CH_AUTO),
                        TAG, "spi bus");

    esp_lcd_panel_io_spi_config_t io_cfg =
        CO5300_PANEL_IO_QSPI_CONFIG(BOARD_LCD_PIN_CS, NULL, NULL);
    io_cfg.pclk_hz = 80 * 1000 * 1000; // the macro sets 40; the panel handles 80
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)BOARD_LCD_QSPI_HOST,
                                                 &io_cfg, &s_panel_io),
                        TAG, "panel io");

    co5300_vendor_config_t vendor_cfg = {
        .flags = { .use_qspi_interface = 1 },
    };
    const esp_lcd_panel_dev_config_t panel_cfg = {
        .reset_gpio_num = BOARD_LCD_PIN_RST,
        .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
        .bits_per_pixel = 16,
        .vendor_config = &vendor_cfg,
    };
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_co5300(s_panel_io, &panel_cfg, out_panel),
                        TAG, "new panel");

    ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(*out_panel), TAG, "reset");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_init(*out_panel), TAG, "init");
    // The rotation (MADCTL) is applied by esp_lvgl_port via disp_cfg.rotation;
    // calling it here is useless, the port overwrites it when adding the
    // display.
    panel_clear_gram(*out_panel);
    ESP_RETURN_ON_ERROR(esp_lcd_panel_set_gap(*out_panel, BOARD_LCD_X_GAP, BOARD_LCD_Y_GAP), TAG, "gap");
    ESP_RETURN_ON_ERROR(esp_lcd_panel_disp_on_off(*out_panel, true), TAG, "disp on");
    return ESP_OK;
}

static esp_err_t touch_init(esp_lcd_touch_handle_t *out_touch)
{
    const i2c_master_bus_config_t i2c_cfg = {
        .i2c_port = BOARD_I2C_PORT,
        .sda_io_num = BOARD_I2C_PIN_SDA,
        .scl_io_num = BOARD_I2C_PIN_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&i2c_cfg, &s_i2c_bus), TAG, "i2c bus");

    esp_lcd_panel_io_handle_t tp_io;
    esp_lcd_panel_io_i2c_config_t tp_io_cfg = ESP_LCD_TOUCH_IO_I2C_CST9217_CONFIG();
    // The macro does not fill in the frequency and the new I2C API requires it
    // (otherwise bootloop). See the board cheat sheet.
    tp_io_cfg.scl_speed_hz = 400000;
    ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i2c(s_i2c_bus, &tp_io_cfg, &tp_io),
                        TAG, "touch io");

    const esp_lcd_touch_config_t tp_cfg = {
        .x_max = BOARD_LCD_H_RES,
        .y_max = BOARD_LCD_V_RES,
        .rst_gpio_num = BOARD_TOUCH_PIN_RST,
        .int_gpio_num = BOARD_TOUCH_PIN_INT, // without INT, reading over I2C can hang ~1 s
        .levels = { .reset = 0, .interrupt = 0 },
        // Same angle table as the display, but on BOARD_TOUCH_ROTATION, which
        // already includes the mounting offset.
        .flags = {
#if BOARD_TOUCH_ROTATION == 90
            .swap_xy = 1, .mirror_y = 1,
#elif BOARD_TOUCH_ROTATION == 180
            .mirror_x = 1, .mirror_y = 1,
#elif BOARD_TOUCH_ROTATION == 270
            .swap_xy = 1, .mirror_x = 1,
#endif
        },
    };
    return esp_lcd_touch_new_i2c_cst9217(tp_io, &tp_cfg, out_touch);
}

esp_err_t display_init(void)
{
    esp_lcd_panel_handle_t panel;
    ESP_RETURN_ON_ERROR(panel_init(&panel), TAG, "panel");

    esp_lcd_touch_handle_t touch;
    ESP_RETURN_ON_ERROR(touch_init(&touch), TAG, "touch");

    const lvgl_port_cfg_t port_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    ESP_RETURN_ON_ERROR(lvgl_port_init(&port_cfg), TAG, "lvgl port");

    bool psram = false;
    esp_lcd_panel_handle_t lvgl_panel = stage_wrap(panel, &psram);

    int rows;
    if (psram) {
        // Full-height buffer in PSRAM: LVGL renders any invalidated area in one
        // pass; the internal cost is only the two staging strips.
        rows = BOARD_LCD_V_RES;
        ESP_LOGI(TAG, "LVGL buffer in PSRAM (%u KB), DMA staging %u KB internal",
                 (unsigned)(rows * BOARD_LCD_H_RES * 2 / 1024),
                 (unsigned)(2 * BOARD_LCD_H_RES * DISPLAY_STAGE_ROWS * 2 / 1024));
    } else {
        // Fallback (upstream behaviour): the flush buffer in internal RAM with
        // DMA. Sized from the largest free block, never a fixed number, which
        // is how upstream once ended up in a bootloop. 56 KB margin: with
        // 144 KB contiguous that gives 96 rows, leaving heap for WiFi station
        // mode, MQTT and OTA.
        const size_t largest =
            heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
        const size_t reserve = 56 * 1024;
        const size_t usable = largest > reserve ? largest - reserve : largest / 2;
        rows = (int)(usable / (BOARD_LCD_H_RES * sizeof(uint16_t)));
        if (rows > 185) rows = 185; // more than this adds nothing
        if (rows < 40) rows = 40;   // below this the refresh visibly stutters
        ESP_LOGI(TAG, "free internal DMA block %u KB -> LVGL buffer of %d rows (%u KB)",
                 (unsigned)(largest / 1024), rows,
                 (unsigned)(rows * BOARD_LCD_H_RES * 2 / 1024));
    }

    const lvgl_port_display_cfg_t disp_cfg = {
        .io_handle = s_panel_io,
        .panel_handle = lvgl_panel,
        .buffer_size = BOARD_LCD_H_RES * rows,
        .double_buffer = false,
        .hres = BOARD_LCD_H_RES,
        .vres = BOARD_LCD_V_RES,
        .color_format = LV_COLOR_FORMAT_RGB565,
        .rotation = {
#if BOARD_LCD_ROTATION == 90
            .swap_xy = true, .mirror_y = true,
#elif BOARD_LCD_ROTATION == 180
            .mirror_x = true, .mirror_y = true,
#elif BOARD_LCD_ROTATION == 270
            .swap_xy = true, .mirror_x = true,
#endif
        },
        .flags = {
            .buff_dma = !psram,
            .buff_spiram = psram,
            .swap_bytes = true, // the QSPI AMOLED expects big-endian RGB565
        },
    };
    s_panel = panel;
    s_disp = lvgl_port_add_disp(&disp_cfg);
    ESP_RETURN_ON_FALSE(s_disp, ESP_FAIL, TAG, "add disp");

    lvgl_port_lock(0);
    lv_display_add_event_cb(s_disp, round_area_cb, LV_EVENT_INVALIDATE_AREA, NULL);
    lvgl_port_unlock();

    ESP_RETURN_ON_ERROR(touch_attach(s_disp, touch), TAG, "add touch");

    ESP_LOGI(TAG, "display %dx%d ready", BOARD_LCD_H_RES, BOARD_LCD_V_RES);
    return ESP_OK;
}

lv_display_t *display_get(void) { return s_disp; }
i2c_master_bus_handle_t display_i2c_bus(void) { return s_i2c_bus; }

// Panel commands share the SPI device with LVGL's flushes, which is not safe
// from two tasks at once (the web server calls this too). The LVGL port lock
// is recursive, so calls from LVGL's own task are fine.
static void panel_cmd(uint8_t cmd, uint8_t param)
{
    lvgl_port_lock(0);
    esp_lcd_panel_io_tx_param(s_panel_io, CO5300_QSPI_CMD(cmd), (uint8_t[]){param}, 1);
    lvgl_port_unlock();
}

void display_set_brightness(uint8_t level)
{
    if (!s_panel_io) return;

    // On this AMOLED brightness 0 is the MINIMUM, not off: the panel still
    // emits and is perfectly visible at night. To really turn it off you have
    // to send the display-off command, which on AMOLED switches the pixels off
    // and is where the saving is. The GRAM is kept, so on wake the same image
    // appears without repainting.
    if (level == 0) {
        if (s_disp_on && s_panel) {
            esp_lcd_panel_disp_on_off(s_panel, false);
            s_disp_on = false;
        }
        return;
    }

    if (!s_disp_on && s_panel) {
        esp_lcd_panel_disp_on_off(s_panel, true);
        s_disp_on = true;
    }
    static bool bctrl_on;
    if (!bctrl_on) {
        // Make sure brightness control is enabled; harmless if the driver's
        // init sequence already did it.
        panel_cmd(LCD_CMD_WRCTRLD, 0x20);
        bctrl_on = true;
    }
    panel_cmd(LCD_CMD_BRIGHTNESS, level);
}
