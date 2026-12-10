// Defaults and accepted ranges for the sound alarm's timing. The values in use
// are stored in the settings and can be changed from the web panel; these are
// what a fresh device starts with and the limits the panel accepts.
// Pure header (no ESP-IDF), so the web page text and the firmware share them.
#pragma once

// Repeating alarm pattern: a beep of ALARM_BEEP_ON_MS, then ALARM_BEEP_OFF_MS
// of silence, repeated. 0.5 s on / 0.5 s off is a common intermittent alarm
// cadence. It deliberately avoids the "temporal-3" pattern (three beeps, then a
// pause) that smoke and CO alarms use, so it is not mistaken for one.
#define ALARM_BEEP_ON_MS   500
#define ALARM_BEEP_OFF_MS  500
#define ALARM_BEEP_MS_MIN  50
#define ALARM_BEEP_MS_MAX  5000

// Tone frequency. Small speakers are loudest around 1-3 kHz. The square wave
// is generated at 16 kHz, so the upper limit keeps at least four samples per
// period.
#define ALARM_BEEP_HZ      1000
#define ALARM_BEEP_HZ_MIN  200
#define ALARM_BEEP_HZ_MAX  4000

// The alarm silences itself after this many seconds, so it never rings
// indefinitely when nobody is home. It can be silenced earlier from the web
// panel or by touching the screen.
#define ALARM_RING_MAX_S   30
#define ALARM_RING_S_MIN   5
#define ALARM_RING_S_MAX   600

// Default value of the snooze box in the web panel, in minutes.
#define ALARM_SNOOZE_DEFAULT_MIN 60
// Upper limit accepted for a snooze, in minutes (24 h).
#define ALARM_SNOOZE_MAX_MIN 1440

// VOC jump alert: default size (index points) and window (minutes). The window
// is limited by the detector's buffer (ALARM_RISE_MAX_WINDOW_S in alarm.h).
// fork.7: 100 -> 150. The owner saw 100 trigger with nobody doing anything
// (10-12-2026, the day the sensor's VOC learning was wiped by an erase-flash);
// ordinary activity (cooking, cleaning sprays, people nearby) moves the index
// by 100+ too. ABS fumes typically push it far higher.
#define ALARM_VOC_RISE_DEFAULT      150
#define ALARM_VOC_RISE_MIN_DEFAULT  10
#define ALARM_VOC_RISE_MAX          400
#define ALARM_VOC_RISE_MIN_MAX      10

// fork.6: after the alarm is silenced (touch or web), every alert stays quiet
// for this many minutes. One smoke event trips several rules in a row (VOC
// jump, VOC, CO2, PM2.5), and each used to start a new ring. 0 = off. The
// all-clear tone still plays during this quiet period (not during a snooze).
#define ALARM_QUIET_DEFAULT_MIN 15
#define ALARM_QUIET_MAX_MIN     240
