// UI fonts: LVGL's Montserrat fonts with a chained fallback that provides the
// German glyphs (ÄÖÜäöüß), which the stock ones lack.
//
// lv_font_montserrat_XX cannot be modified directly: they are const and live
// in flash. Instead we make a RAM copy of each with the `fallback` field
// filled in, and the UI uses those copies. About 30 bytes each.
#pragma once

#include "lvgl.h"

extern const lv_font_t font_de_14, font_de_16, font_de_22, font_de_28, font_de_48;

// Copies with fallback. ALWAYS use these in the UI, not LVGL's.
extern lv_font_t ui_font_14, ui_font_16, ui_font_22, ui_font_28, ui_font_48;

// fork.7.1: the clock (digits and ':' only, so no fallback copy needed).
extern const lv_font_t font_clock_36;
// fork.9: clock mode, 130 px digits, ':' and '-' (tools/gen_clock_font.py).
extern const lv_font_t font_clock_big;

void ui_fonts_init(void);
