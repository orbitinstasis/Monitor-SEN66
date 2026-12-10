// Sound alerts through the board's speaker (ES8311 codec + amplifier).
//
// Deliberately basic: synthetic tones, no files or SD. An air monitor only
// needs to get attention, not sound good.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "driver/i2c_master.h"
#include "driver/i2s_std.h"
#include "esp_err.h"

typedef enum {
    SOUND_ALERT,   // two beeps: an alarm has crossed its threshold
    SOUND_CLEAR,   // a falling tone: back to normal
    SOUND_TEST,    // for the web panel's test button
    SOUND_RING,    // internal: the repeating alarm; use sound_ring_start()
} sound_effect_t;

esp_err_t sound_init(i2c_master_bus_handle_t bus);
bool sound_available(void);

// Queues an effect. Does not block: if the queue is full, it is dropped.
void sound_play(sound_effect_t fx);

void sound_set_volume(uint8_t percent); // 0..100

// Repeating alarm (added in this fork): beeps on and off with the pattern set
// by sound_ring_config() (alarm_config.h defaults until then) until
// sound_ring_stop() is called or the auto-silence time passes.
// Calling it while already ringing restarts the timeout. Does nothing while
// snoozed. Non-blocking; safe to call from any task.
void sound_ring_start(void);
void sound_ring_stop(void);
// Beep length, gap, tone and auto-silence time of the repeating alarm. Values
// outside the alarm_config.h limits are clamped. Safe to call at any time;
// a ring in progress picks up the new pattern on its next beep.
void sound_ring_config(uint16_t on_ms, uint16_t off_ms, uint16_t hz, uint16_t max_s);
bool sound_ringing(void);

// Snooze: no alarm rings for `minutes` (0 cancels the snooze). Starting a
// snooze also stops a ring in progress. Kept in RAM only: forgotten on restart.
void sound_snooze(uint32_t minutes);
uint32_t sound_snooze_left_s(void);

// fork.6: silence the ring AND keep every new ring quiet for `quiet_min`
// minutes (0 = just silence, the old behaviour). Unlike a snooze, the caller
// may still play the all-clear tone during the quiet period. Cancelling a
// snooze (sound_snooze(0)) also ends a quiet period. RAM only.
void sound_silence(uint32_t quiet_min);
uint32_t sound_quiet_left_s(void);

// RECEIVE channel of the same I2S port. The microphones share clocks with the
// speaker, so their channel is created here and consumed by mic.c. NULL if
// sound_init() never got to create it.
i2s_chan_handle_t sound_i2s_rx(void);
