// UI text in several languages.
//
// Pure logic, no ESP-IDF or LVGL: shared by the firmware and the simulator.
//
// CAREFUL with what is written here: LVGL's Montserrat fonts only include
// ASCII (0x20-0x7F) plus the degree sign. German needs ÄÖÜäöüß, which come
// from a separate fallback font (see fonts/). Spanish is deliberately written
// WITHOUT accents: "Particulas", not "Partículas".
#pragma once

#include "air.h"

typedef enum { LANG_ES = 0, LANG_EN, LANG_DE, LANG_COUNT } lang_t;

typedef enum {
    STR_PAGE_GASES,        // "Gases"
    STR_PAGE_CLIMATE,      // "Climate"
    STR_ALL_OK,            // "all clear"
    STR_DRIVEN_BY,         // "driven by %s"  (contains a %s)
    STR_WAITING,           // "waiting for data"
    STR_GAS_HINT,          // "100 = typical air"
    STR_NO_SENSOR,         // "no sensor - check I2C"
    STR_WARMING,           // "sensor warming up"
    STR_NOT_RESPONDING,    // "sensor not responding"
    STR_SETUP_AT,          // "set up at %s"  (contains a %s)
    STR_NO_WIFI,           // "no wifi"
    STR_LBL_TEMP,          // short temperature label
    STR_LBL_HUM,           // short humidity label
    STR_ALARM_TAP,         // "ALARM - tap to silence" (fork)
    STR_ALARM_HIGH,        // "%s high" (fork.6, contains a %s)
    STR_ALARM_JUMP,        // "VOC jump" (fork.6)
    STR_TAP_SILENCE,       // "tap to silence" (fork.6, banner second line)
    STR_NO_MQTT,           // "no mqtt" (fork.7, status line)
    // fork.8: swipe-down panel
    STR_P_BRIGHTNESS,      // "Brightness"
    STR_P_UNITS_ON,        // "Units: on"
    STR_P_UNITS_OFF,       // "Units: off"
    STR_P_SNOOZE,          // "Snooze 1 h"
    STR_P_SNOOZED,         // "Snoozed %u min" (contains a %u)
    STR_P_ABOUT,           // "About"
    STR_P_RESTART,         // "Restart"
    STR_P_RESTART_SURE,    // "Tap again"
    STR_P_BACK,            // "Back"
    STR_P_CLOSE_HINT,      // "swipe up to close"
    STR_P_WIFI,            // "WiFi"
    STR_P_NOT_CONNECTED,   // "not connected"
    STR_P_CONNECTED,       // "connected"
    STR_P_NOT_SET,         // "not set"
    STR_P_SENSOR,          // "Sensor"
    STR_P_OK,              // "OK"
    STR_P_BATTERY,         // "Battery"
    STR_P_CHARGING,        // "charging"
    STR_P_PLUGGED,         // "plugged in"
    STR_P_NO_BATTERY,      // "none (USB)"
    STR_P_BASED_ON,        // "Based on Monitor-SEN66 by socquique"
    STR_P_LICENCE,         // "Licence"
    // fork.9
    STR_P_CLOCK_BRIGHT,    // "Clock brightness"
    STR_P_TEXT_NORMAL,     // "Text: normal"
    STR_P_TEXT_LARGE,      // "Text: large"
    STR_P_TEXT_RESTART,    // "Restart to apply"
    // fork.10
    STR_P_UPTIME,          // "Up"
    STR_P_FAN_CLEANED,     // "Fan cleaned"
    STR_P_NEVER,           // "never"
    STR_P_CLEAN_FAN,       // "Clean fan"
    STR_P_CLEANING,        // "Cleaning..."
    STR_P_SLEEP,           // "Sleep"
    STR_P_PLUG,            // "Fan plug"
    STR_P_PLUG_CHECKING,   // "checking..."
    STR_P_PLUG_ON,         // "on"
    STR_P_PLUG_OFF,        // "off"
    STR_P_PLUG_NO_ANSWER,  // "no answer"
    STR_P_PLUG_TURN_ON,    // "Turn plug on"
    STR_P_PLUG_TURN_OFF,   // "Turn plug off"
    STR_P_PLUG_RETRY,      // "Check again"
    STR_SLEEP_HINT,        // "Sleeping - tap to wake"
    STR_COUNT,
} str_id_t;

void i18n_set_lang(lang_t lang);
lang_t i18n_get_lang(void);
const char *i18n_lang_code(lang_t lang);   // "es", "en", "de"
lang_t i18n_lang_from_code(const char *code);

// Text in the active language.
const char *T(str_id_t id);

// Name of the air quality level in the active language.
const char *i18n_level(air_level_t lvl);

// Name of a quantity. The particulate ones are not translated (PM2.5 is PM2.5
// everywhere); the rest are.
const char *i18n_metric(air_metric_t m);

// fork.9: the full date for clock mode, e.g. "Thursday 10 December 2026",
// "Jueves 10 de diciembre de 2026", "Donnerstag, 10. Dezember 2026".
// wday 0 = Sunday (struct tm), mon 0 = January. Writes "" if out of range.
void i18n_format_date(char *buf, unsigned len, int wday, int mday, int mon, int year);
