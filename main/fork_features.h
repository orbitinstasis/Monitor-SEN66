// Build-time feature switches (fork). Pure header, no ESP-IDF.
#pragma once

// Microphones (ES7210) and the sound meter: the noise reading, the noise
// page, the idle-view noise value and the Home Assistant noise sensor.
// Off in this fork (owner, 09-12-2026: no use for it). Turning it off also
// lets the speaker's I2S channel stop between sounds, so the CPU clock can
// scale down (dynamic frequency scaling) and the receive DMA buffers are not
// allocated. Set to 1 to restore upstream's sound meter.
#define FEATURE_MICROPHONE 0
