// Noise level from the board's microphones.
//
// CAREFUL: the mics do NOT hang off the ES8311 (that one is output only, see
// sound.c). They go to a separate ADC, the ES7210 at 0x40, and come in on
// I2S_DIN. Since both codecs share the same I2S clocks, reception is opened
// on the SAME port as playback, in full duplex: the RX channel is created by
// sound_init() and only used here.
//
// This gives the level relative to full scale (dBFS, always negative). The
// conversion to dB SPL is done by app_main by adding
// settings->noise_offset_db, which is 112 as measured (see README). Three
// limits to keep in mind before trusting the number:
//   - It is INSTANTANEOUS: the RMS of the last 125 ms, not an average. It jumps.
//   - The board's floor is about -69 dBFS (~43 dB SPL). Below that, what is
//     measured is the microphone's own noise.
//   - There is NO A-weighting. With broadband sound it does not matter, but
//     in a quiet room, where only low frequencies remain, this reads 10-15 dB
//     above any meter that does weight.
#pragma once

#include <stdbool.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

// Configures the ES7210 and starts the measurement task. Requires sound_init()
// to have been called first: it creates the receive channel.
esp_err_t mic_init(i2c_master_bus_handle_t bus);
bool mic_available(void);

// RMS level of the last window and its peak, in dBFS. NAN until there has been
// any measurement.
float mic_level_dbfs(void);
float mic_peak_dbfs(void);

// Short text with what happened: "ok", or the reason it is not measuring.
// Without a serial console to hand, this is the only thing that says where it
// fails.
const char *mic_status(void);
