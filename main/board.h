// Pin map: Waveshare ESP32-S3-Touch-AMOLED-1.75 (SKU 31261)
//
// The board's pins are VERIFIED across four previous projects
// (Hamlet, TamaPoke, CapsuleRadar-AIS, PlaneRadar2.0). Do not re-derive them.
// Sources: https://devices.esphome.io/devices/waveshare-esp32-s3-touch-amoled-175/
//          https://www.waveshare.com/wiki/ESP32-S3-Touch-AMOLED-1.75
#pragma once

// ----------------------------------------------------------------- display
// AMOLED CO5300, QSPI, 466x466 round
#define BOARD_LCD_H_RES        466
#define BOARD_LCD_V_RES        466
// fork.7.1: the CO5300's memory is 480 px wide and the visible 466 start at
// column 6. With a gap of 0 every page sat 6 px to the left (owner measured
// ~0.5 mm left, ~2 mm right). 6 is the column offset in Waveshare's own board
// package for this panel. Only checked at BOARD_LCD_ROTATION 0: with a
// mirrored rotation the offset would land on the other side (480-466-6 = 8).
#define BOARD_LCD_X_GAP        6
#define BOARD_LCD_Y_GAP        0
#define BOARD_LCD_QSPI_HOST    SPI2_HOST
#define BOARD_LCD_PIN_PCLK     38
#define BOARD_LCD_PIN_DATA0    4
#define BOARD_LCD_PIN_DATA1    5
#define BOARD_LCD_PIN_DATA2    6
#define BOARD_LCD_PIN_DATA3    7
#define BOARD_LCD_PIN_CS       12
#define BOARD_LCD_PIN_RST      39

// Hardware rotation (MADCTL): 0, 90, 180 or 270. Set according to where the
// USB-C ends up when the case is assembled. CAREFUL: the macro rotates
// ANTICLOCKWISE, so to straighten the image you subtract, not add.
#define BOARD_LCD_ROTATION     0

// The touch panel does NOT share an origin with the display: on this board it
// is mounted 180 degrees from it. Worked out from the board itself (with the
// display at 0 the image is upright but gestures are reversed), and it matches
// what the firmware did for 90 and 270, which were tested.
//
// Previously the two #if blocks in display.c were hand-written and applied
// this offset only at 90 and 270, not at 0 or 180: that is why changing the
// rotation reversed the gestures. Deriving it avoids getting it out of line
// again.
#define BOARD_TOUCH_ROTATION   (((BOARD_LCD_ROTATION) + 180) % 360)

// ------------------------------------------------------------------- touch
// CST9217 (I2C 0x5A): shares the bus with IMU/RTC/PMU/audio
#define BOARD_TOUCH_PIN_INT    11
#define BOARD_TOUCH_PIN_RST    40

// -------------------------------------------------------- on-board I2C bus
// CST9217 0x5A · QMI8658 0x6B · PCF85063 0x51 · AXP2101 0x34 · ES8311 0x18
#define BOARD_I2C_PORT         0
#define BOARD_I2C_PIN_SDA      15
#define BOARD_I2C_PIN_SCL      14

// -------------------------------------------------------- SEN66 I2C bus
// CAREFUL: the SEN66 answers at 0x6B, the SAME address as the board's
// QMI8658 IMU. They cannot share the on-board bus: the SEN66 goes on its
// own I2C bus (port 1) on GPIOs from the 8-pin header, and at 100 kHz,
// which is the maximum the sensor supports.
//
// 8-pin expansion header. ALWAYS wire by the silkscreen label, not by pin
// number: the board's silkscreen reads, left to right, seen from the back
// with the USB-C on the right,
//
//   IO18 · IO17 · IO16 · RXD · TXD · 3V3 · GND · VBUS
//
// which does NOT match the 1..8 order in the official HARDWARE_REFERENCE.md
// (there 1=VBUS ... 6=GPIO17, 7=GPIO18, 8=GPIO16). The copper wins.
// 3.3V logic and NOT 5V tolerant; VBUS is the USB's 5 V.
#define BOARD_SEN66_I2C_PORT   1
#define BOARD_SEN66_PIN_SDA    17  // label IO17
#define BOARD_SEN66_PIN_SCL    18  // label IO18

// Pairs the auto-detector tries if the sensor does not answer on the ones
// above (in case it is wired differently). Only GPIOs that are really free on
// the header: 16, 17, 18 and UART0 (43/44). CAREFUL with what looks free and
// is not: GPIO13 is LCD_TE and GPIO21 is QMI_INT2.
#define BOARD_SEN66_CANDIDATES { {17, 18}, {16, 17}, {18, 16}, {43, 44}, {16, 18} }

// Tearing-effect signal from the CO5300. Unused for now, but it exists:
// syncing the flush to it is the way to kill tearing.
#define BOARD_LCD_PIN_TE       13

// ------------------------------------------------------------------- audio
// I2S ES8311 (unused in v1, here for reference)
#define BOARD_I2S_PIN_MCLK     42
#define BOARD_I2S_PIN_BCLK     9
#define BOARD_I2S_PIN_LRCLK    45
#define BOARD_I2S_PIN_DOUT     8
#define BOARD_I2S_PIN_DIN      10
#define BOARD_I2S_PIN_PA_EN    46
