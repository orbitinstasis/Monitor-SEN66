#!/usr/bin/env bash
# Builds the simulator WITHOUT SDL (no window): the same UI code, rendered in
# memory, for taking --shots captures on a machine with no display or SDL
# (CI, a container, Claude's sandbox). Added in fork.6.
#
#   sim/build_headless.sh [LVGL_DIR]
#   sim/build_headless/sen66_sim --page 2 --scenario bad --shots /tmp/caps 1
#   sim/build_headless/swipe_test      (scripted swipes and edge taps, fork.7)
#
# LVGL_DIR defaults to managed_components/lvgl__lvgl (present after one
# `idf.py build`); any LVGL 9.5 checkout works, e.g.
#   git clone --depth 1 --branch v9.5.0 https://github.com/lvgl/lvgl
# Captures are BMP; with BANNER="..." also top_N.bmp (the alarm banner layer,
# with alpha) to overlay on sen66_N.bmp.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
L="${1:-$ROOT/managed_components/lvgl__lvgl}"
[ -f "$L/lvgl.h" ] || { echo "no LVGL at $L (run idf.py build once, or pass a path)"; exit 1; }
B="$HERE/build_headless"
mkdir -p "$B/obj"
sed 's/#define LV_USE_SDL 1/#define LV_USE_SDL 0/; /LV_SDL_INCLUDE_PATH/d' "$HERE/lv_conf.h" > "$B/lv_conf.h"
sed 's#<SDL2/SDL.h>#"headless_sdl.h"#' "$HERE/main.c" > "$B/sim_main.c"
cp "$HERE/headless_sdl.h" "$B/"
CF="-O1 -w -DLV_CONF_INCLUDE_SIMPLE -DLV_LVGL_H_INCLUDE_SIMPLE -I$B -I$L"
# LVGL core, without the platform drivers (SDL, framebuffer, panels...)
( cd "$L" && find src -name '*.c' | grep -v '^src/drivers/' ) | while read -r f; do
    o="$B/obj/$(echo "$f" | tr / _).o"
    [ -f "$o" ] || echo "$f"
done | CF="$CF" L="$L" B="$B" xargs -r -P "$(nproc)" -n 1 \
    sh -c 'gcc $CF -c "$L/$1" -o "$B/obj/$(echo "$1" | tr / _).o"' _
M="$ROOT/main"
gcc $CF -I"$M" -I"$M/fonts" "$B/sim_main.c" "$M/air.c" "$M/history.c" "$M/ui.c" "$M/i18n.c" \
    "$M/fonts/fonts.c" "$M"/fonts/font_de_*.c "$M/fonts/font_clock_36.c" "$M/fonts/font_clock_big.c" "$B"/obj/*.o -lm -o "$B/sen66_sim"
gcc $CF -I"$M" -I"$M/fonts" "$HERE/swipe_test.c" "$M/air.c" "$M/history.c" "$M/ui.c" "$M/i18n.c" \
    "$M/fonts/fonts.c" "$M"/fonts/font_de_*.c "$M/fonts/font_clock_36.c" "$M/fonts/font_clock_big.c" "$B"/obj/*.o -lm -o "$B/swipe_test"
echo "built $B/sen66_sim and $B/swipe_test"
