// Circular history of the metrics, in RAM. Pure logic (no ESP-IDF or LVGL):
// used by the firmware and the simulator.
//
// One slot per minute and 1440 slots = exactly 24 h. Each slot stores the
// AVERAGE of that minute's samples, as scaled int16 (~26 KB in total, which go
// to PSRAM in the firmware).
//
// Slots are indexed by absolute time (epoch / seconds_per_slot), so a clock
// cut or a jump after NTP sync does not misplace the chart: gaps show as gaps.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#include "air.h"

#define AIR_HIST_SLOTS 1440

typedef struct {
    int16_t v[AIR_METRIC_COUNT][AIR_HIST_SLOTS];
    float acc[AIR_METRIC_COUNT];
    uint16_t nacc[AIR_METRIC_COUNT];
    uint32_t slot_seconds;
    int64_t cur_slot;   // current absolute slot; -1 = no data yet
    uint16_t head;      // position of cur_slot within the ring
    uint32_t filled;    // slots written since boot (capped at SLOTS)
} air_history_t;

void air_history_init(air_history_t *h, uint32_t slot_seconds);

// Accumulates a sample. Closes and averages any slots that have expired.
void air_history_push(air_history_t *h, const air_sample_t *s, time_t now);

// Fills `out` with `out_len` points covering the last `span_seconds`, oldest
// to newest. Stretches without data come out as NAN. Returns how many points
// have data.
int air_history_series(const air_history_t *h, air_metric_t m,
                       uint32_t span_seconds, float *out, int out_len);

// Minimum and maximum with data in the window. Returns false if it is empty.
bool air_history_range(const air_history_t *h, air_metric_t m,
                       uint32_t span_seconds, float *out_min, float *out_max);
