# Monitor SEN66: notes for working in this repo

Air quality monitor: Waveshare ESP32-S3-Touch-AMOLED-1.75 (466×466 round,
CO5300 + CST9217) + Sensirion SEN66, with MQTT auto-discovery for Home
Assistant. ESP-IDF 5.5 + LVGL 9. See [README.md](README.md) for usage.

This is a personal fork of socquique/Monitor-SEN66, translated to English and
with extra features (see "Fork changes" below).

The upstream author has an `esp32-desk-gadget` skill with a hardware cheat
sheet for this board and LVGL performance lessons. If it is available,
**consult it before touching display, touch, PMU, RTC or audio**, and add to
it whatever is learned.

## Working with the owner (read first)

Key facts and preferences from the chats that produced this fork (up to
08-12-2026), so a new session does not have to rediscover them:

- **Who:** Ben, an electronics engineer (comfortable soldering, ESP32 work),
  not a full-time embedded developer. UK, Europe/London time zone.
- **How he wants answers:** no em-dashes; treat his statements as hypotheses
  and say so when you disagree; give a best-judgment conclusion with reasons
  and a confidence level; no flattery. Explain jargon the first time (he asked
  what "the simulator" and "rising values only" meant).
- **How he wants changes recorded:** every change goes in the README
  Changelog with the date, the reason ("Why") and the files touched, written
  so a different agent can review it. Bump `APP_VERSION`'s `-fork.N` per
  batch. He said he probably will not send pull requests upstream.
- **Where he builds:** these edits were made from a work machine with no
  ESP-IDF, LVGL, SDL or network. He will create a GitHub fork, put this tree
  in it and build on his personal machine, then ask for a review of the
  build. Expect to fix compile errors on the first real build.
- **Feature intent:** the device exists to tell him whether the printer
  fume extraction works (see "Project context"). Alarms matter more than
  smart home integration. He decided against LAN-only printer access (cloud
  printer status is under evaluation, see Open items) and against Home
  Assistant as a requirement; Alexa/Matter maybe much later. The
  Tapo plug for the fan is controlled from the web panel only, by his choice
  (no automatic switching yet).
  Flashing must stay simple: USB or "upload a .bin" in the web panel, no
  auto-update.
- **"Make sure you didn't add bugs"** is a standing request. Before handing
  back any change: run `test/host/run.sh`, review the diff, and say plainly
  what could not be verified here (anything visual, anything needing the real
  compiler or hardware).

## What "the simulator" is

`sim/` is a desktop program (SDL2 window, macOS/Linux) that compiles the
SAME `ui.c`, `air.c`, `history.c` and `i18n.c` as the firmware and feeds them
synthetic sensor data, so the 466 x 466 round screen can be seen and
screenshotted on a PC without flashing. Build steps are in the README
("Desktop simulator"); it needs `idf.py build` run once first so LVGL is
downloaded. `--shots DIR N` writes BMP screenshots, which is how layout
changes should be compared before and after. It does not run WiFi, the web
panel, the sensor or sound. It has never been run for this fork.

## Alarm semantics in plain words

Each rule has an "Alert at" level and a lower "Re-arm at" level. The alarm
fires when the reading goes UP to the alert level, and can only fire again
after the reading has come back DOWN to the re-arm level. There is no rule of
the form "alert when the reading drops BELOW x" (too cold, too dry); that
would need a direction flag in `alarm_rule_t` (open item).

## Invariants that must not be broken

- **`main/board.h` is the source of truth for the pinout**, verified across
  four projects and against the [official hardware reference](https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.75/blob/main/HARDWARE_REFERENCE.md).
  Do not re-derive pins or "fix" them by eye.
- **Only GPIO16, 17 and 18 are free on the header** (plus UART0 on 43/44).
  GPIO13 is `LCD_TE` and GPIO21 is `QMI_INT2`: they look free and are not.
- **The SEN66 goes on I2C bus 1, never bus 0.** It shares address `0x6B`
  with the board's QMI8658 IMU. And at 100 kHz: that is its maximum.
- **`air.c`, `alarm.c`, `history.c` and `ui.c` must not include anything from
  ESP-IDF.** That is what lets the simulator (and host unit tests) compile the
  same UI and logic. If something in the UI needs the platform (brightness,
  time), it comes in as a callback or a parameter, not via
  `#include "esp_*.h"`.
- **The display is initialised BEFORE bringing up WiFi** (`app_main`). DMA
  buffers need contiguous internal RAM and so does TLS; if WiFi goes first, it
  takes it.
- **ASCII only in UI text.** LVGL's Montserrat fonts have no accents, no `¿`
  and no micro sign. That is why the screen shows "ug/m3" while MQTT uses
  "µg/m³" and "°C" (`air_metric_unit_ui` versus `air_metric_unit_ha`).
- **The Spanish and German columns of `i18n.c` stay in Spanish and German.**
  The fork translated comments, logs and the web panel to English, but the
  display's language tables are translations on purpose.
  **Owner, 11-12-2026: no more translations.** New screen strings are English
  only: put the same English text in all three columns. Do not spend effort
  looking up or writing Spanish/German.
- **No writing to NVS from the UI loop**: it freezes both cores for ~1 s.
  `settings_save()` is only called from the web server.
- **New `settings_t` fields always go at the END** of the struct.
  `settings_load()` accepts shorter saved blobs, so appending keeps existing
  configurations; inserting in the middle breaks them.

## Fork changes

Summary only; the authoritative record of what changed, why, which files, and
what is still unverified is the **Changelog at the end of README.md**. Keep it
updated with every change (newest first, Keep a Changelog format), and bump
the `-fork.N` suffix of `APP_VERSION` in `main/version.h` per batch. Current:
`1.7.3-fork.10`.

- **English**: display defaults to English (`settings.c`, `i18n.c`); web
  panel, server messages, sensor status text, HA entity names, comments, logs
  and docs translated. Default time zone is the UK.
- **Alarm rules, one per metric** (fork.2). `settings_t.alarm_rule[AIR_METRIC_COUNT]`
  (`{enabled, on, off}`), configured in the web panel's rule table. Defaults,
  ranges and the reasoning for each default are in `k_limits` in
  `main/alarm.c`; the panel reads them from `GET /api/settings` (`rules`
  array), so do not copy defaults into the page. `alarm_rule_sanitize()`
  clamps, rounds and enforces re-arm < alert; it runs on load, before save and
  on every POST. Rising values only (no low alerts). The CO2 rule migrates
  from upstream's `alarm_enabled/alarm_co2_ppm/alarm_clear_ppm` on load, and
  `settings_save()` writes it back into them for downgrades.
  **`alarm_rule[]` is sized by `AIR_METRIC_COUNT`: adding a metric to
  `air.h` shifts every field after it and needs a migration.**
- **VOC jump alert**: `alarm_rise_update()` (alert when the index rises N
  points above its minimum over the last M minutes; one point every 10 s,
  window capped at 10 min), own switch `alarm_voc_rise_enabled`.
- `alarm_check()` in `app_main.c` loops over the rules. VOC and NOx readings
  of 0 (algorithm warming up after power-on or a fan clean) are treated as no
  reading.
- **Repeating alarm**: `sound_ring_start/stop`, `sound_snooze`,
  `sound_ring_config` in `sound.c` (ring loop on the sound task,
  deadline-based, stop latency about one beep plus one gap). Beep length, gap,
  tone, auto-silence and snooze default are settings (fork.2);
  `main/alarm_config.h` holds their defaults and limits. Touch-to-silence lives
  in `ui_timer_cb` (`app_main.c`) via LVGL's inactivity timer; the banner is
  `ui_set_alarm()` on `lv_layer_top()` in `ui.c`. Web: Alarm card,
  `/api/silence`, `/api/snooze`, `/api/beep?alarm=1`. URI handlers: 16 in
  use, `max_uri_handlers` raised to 20 in fork.3.
- **History in the web panel**: `GET /api/history?span=<min>[&download=1]`
  streams CSV in chunks from the shared `air_history_t` (read without a lock,
  like the on-screen charts). Drawn on a `<canvas>` with no external libraries
  (the portal has no internet).
- **Power indicator** (fork.2): plug symbol on USB, next to the battery level
  or alone without a battery (`ui_set_status(..., usb)`); web header badge and
  "Power" row; `/api/state` reports `usb` whenever the PMU answers.
- **Tapo smart plug for the fan** (fork.3): `main/tapo_klap.c` (KLAP v2
  crypto, mbedtls, pure enough to test on a PC) and `main/tapo.c`
  (esp_http_client: handshake1, handshake2, request; one fresh session per
  action, then reads `device_on` back). Settings `tapo_host`, `tapo_user`,
  `tapo_pass` (appended); web "Fan plug" card with On/Off/Check calling
  `POST /api/tapo?do=on|off|status` (blocks the server task up to ~3 x 4 s).
  Web panel only, by the owner's choice. Protocol reference: python-kasa's
  `KlapTransportV2`/`KlapEncryptionSession`. TPAP (newer firmware) is not
  implemented.
- **Power indicator on screen** (fork.3): on battery, level icon and %;
  plugged in, level icon plus bolt (charging) or plug (full), no %; no
  battery, plug only.
- **Redraw filter in `ui.c`** (fork.2): `label_text()`, `text_color()`,
  `arc_color()` skip LVGL calls that would set the same value; charts rebuild
  on a new history slot or every 10 s (`CHART_REFRESH_TICKS`). Use these
  helpers in any new update code, not the raw LVGL setters.
- **Correction to an upstream invariant above:** "`settings_save()` is only
  called from the web server" is not true upstream either: `sensor_task` calls
  it after the weekly fan clean to store `last_fan_clean`. It is not the UI
  loop, so the real rule (no NVS writes from the UI loop) still holds.

## Verification and tools

- **Review done on 08-12-2026 after fork.2** (owner asked to make sure no
  bugs were introduced): diffed every changed file against the pre-fork.2
  copy, ran the host suite under AddressSanitizer and UBSan, and fuzzed the
  settings POST. Found and fixed: the POST wrote unvalidated rules into the
  live settings (now parses into a copy), and an upstream undefined-behaviour
  bug with `NaN`/`inf`/huge numbers. Earlier in the same batch the page test
  caught a mismatched button id that would have emptied the settings form.

- **Host checks: `test/host/run.sh`** (gcc, python3, node). Compiles the real
  `webcfg.c`, `settings.c`, `alarm.c`, `air.c`, `history.c` against stubs in
  `test/host/stubs/`, runs `alarm_check()` extracted from `app_main.c`, runs
  the panel's JavaScript against a mock DOM, and type-checks `ui.c` against
  hand-written LVGL 9 signatures in `test/host/lvgl_sig/`. Run it after any
  change to those files. The LVGL signature file is NOT real LVGL: a pass only
  means no typos and consistent types.
- **Never built with ESP-IDF, never run in the simulator, never flashed** as
  of 08-12-2026. Everything in the fork was written in an environment with no
  ESP-IDF, LVGL, SDL or network.

## Open items (TODO)

Status reflects the owner's decisions of 08-12-2026. The ordered device test
checklist, with what to send back at each step, is
[`docs/FORK_TEST_PLAN.md`](docs/FORK_TEST_PLAN.md).

### For the next assistant: explanations the owner asked for

A. **Toolchain walkthrough (given 09-12-2026).** Owner builds on **Windows
   11** (personal PC). Advised: Espressif Installation Manager (EIM), but
   install **ESP-IDF v5.5.x**, not EIM's default latest (v6.x): upstream was
   tested on 5.5.2 (`dependencies.lock`) and 6.x is a major version with
   breaking changes.
   **v6 audit (09-12-2026), checked against the 6.0 migration guides and a
   grep of `main/`.** Would break: (1) `json` and `mqtt` left IDF; add
   `espressif/cjson` and `espressif/mqtt` to `main/idf_component.yml` and drop
   them from PRIV_REQUIRES; (2) Mbed TLS 4 / PSA Crypto removes most legacy
   crypto APIs, so `tapo_klap.c` (mbedtls_sha1/sha256/aes_crypt_cbc) needs a
   PSA rewrite plus `psa_crypto_init()`; (3) GCC 15 and default warnings now
   fail the build, unbuilt fork code may trip it. Probably fine: we already
   use `i2c_master`, `i2s_std`, `esp_app_desc.h`, no legacy driver, no
   removed FreeRTOS/OTA calls. Unknown: esp_lvgl_port 2.9, esp_lcd_co5300
   2.1, cst9217 2.0 declare no upper IDF bound but are untested by us on 6.
   On 6, an I2C NACK returns ESP_ERR_INVALID_RESPONSE not INVALID_STATE, so
   `clock_from_rtc()` would stop mislabelling a dead RTC as "lost time"
   (harmless). No v6 feature this project needs. Decision: stay on 5.5.x;
   revisit only when 5.5 nears end of support or a needed fix is 6-only. Clone the GitHub fork to a short path outside OneDrive
   (e.g. `C:\esp\Monitor-SEN66`), copy in the fork files (sent as
   `Monitor-SEN66-fork.4.zip`), commit, push. Build in the "ESP-IDF
   PowerShell" terminal EIM installs, with `idf.py`. The working folder he
   shared with Claude is on his WORK laptop's OneDrive; do not build there.
   Original note:
   **Toolchain walkthrough.** Ask which OS his personal machine runs, then
   walk him through installing ESP-IDF 5.5 (Espressif installer on Windows,
   `install.sh` on macOS/Linux), git, USB drivers if needed, finding the
   serial port, and the commands `idf.py set-target esp32s3`, `idf.py build`,
   `idf.py -p PORT flash monitor`. He has not used ESP-IDF (or ESPHome) before;
   point out that ESPHome guides do not apply. Do this before test plan step 2.
B. **Simulator walkthrough. DONE 10-12-2026** in the install guide docx
   (Part 4: WSL + Ubuntu, `build-essential cmake libsdl2-dev`, build from
   `/mnt/c/esp/Monitor-SEN66/sim`; Part 5: `test/host/run.sh` in WSL with
   `nodejs python3-cryptography`). Original note: Explain what it is (see "What the simulator
   is"), what it needs (CMake, C compiler, SDL2, one `idf.py build` first),
   and how to build and run it, including `--lang en` and `--shots`. He is not
   yet sure what this entails.
C. **Device test plan**: written, `docs/FORK_TEST_PLAN.md`. Review what he
   sends back step by step. **Tick-list version (09-12-2026):** a Claude
   Sheet "Monitor SEN66 fork test checklist" with 59 ordered tests (ID, area,
   test, Pass/Fail/Skip/Blocked, how, expected, what to send back, notes,
   fork or upstream): https://claude.ai/artifact/RGFLWEaEUWAD7bMf8xM4cN
   (private to the owner's account). Add rows to it for each new batch.
D. **How to roll out the planned features (owner, 09-12-2026):** a few at a
   time, he tests each small batch (new rows in the checklist), then the next
   batch. Do not implement the whole planned list in one go.

### Firmware, in order

1. **Build** (test plan step 2) and fix whatever the real compiler finds. Most
   likely spots: `ui.c` (`same_color()` reads `lv_color_t` fields
   `red/green/blue`; `lv_obj_get_style_text_color()` and
   `lv_obj_get_style_arc_color()` take a part), `webcfg.c` (format warnings
   with ESP-IDF's `-Werror=format`), and `tapo.c` (esp_http_client and
   mbedtls APIs were written from memory of ESP-IDF 5.x; the host test uses
   stand-ins).
2. **Simulator check** (after walkthrough B): every page in English, the
   power indicator, the alarm banner, and that values and charts still update
   after the redraw change.
3. **Device tests**: `docs/FORK_TEST_PLAN.md` steps 3-13.
4. **Tapo plug on real hardware** (test plan step 12). Never tested against a
   real plug. Unknowns: whether the owner's P100 firmware speaks KLAP or the
   newer TPAP (P110 firmware 1.4.x, late 2025, switched to TPAP and broke
   python-kasa/Home Assistant; whether P100 firmware followed is unknown);
   whether the plug needs extra JSON fields (`terminal_uuid`,
   `request_time_milis`) that python-kasa sends and this code does not;
   whether `tapo_host` needs a port. `kasa --host ... state` from his PC
   answers the first question without the monitor.
   **Owner's plug (08-12-2026):** Tapo P100, hardware V2, firmware 1.4.0
   Build 250901 Rel.175625; the app offers 1.4.6 Build 260617, which he has
   NOT installed (advised to hold off). Public reports: Home Assistant saw
   this exact P100 firmware advertise `encrypt_type='TPAP'` (TP-Link forum,
   Jan 2026), but an openHAB user found 1.4.0 Build 250901 reachable again
   after turning on Third-Party Compatibility, and P110 users report local
   control working on 1.4.0 and failing from 1.4.6. So: turn on Third-Party
   Compatibility, run the `kasa` check, and keep automatic updates off. If it
   still reports TPAP, this firmware's KLAP code will not work with it.

### Agreed next features (planned 09-12-2026, NOT implemented yet)

Agreed with the owner from photos of the real device running UPSTREAM
firmware (he flashed upstream first to test the hardware: screen, touch,
SEN66, fan and speaker all work inside the AirRing case). Implement after the
fork's first real build, check layout in the simulator, then record in the
README changelog as the next fork version.

1. **Swipe-down settings panel** (screen, `ui.c` + callbacks from
   `app_main.c`). Swipe down from the top part of the screen opens it, swipe
   up closes it, and it closes by itself after 1 minute without a touch (any
   touch on it restarts the minute). Look as in the mockup he approved: dark
   slate card `#1e293b` sliding over the dimmed page (not pure black), text
   `#e2e8f0`, secondary text `#94a3b8`, blue `#3b82f6` slider indicators on a
   `#334155` track, red restart. Content must stay inside the round visible
   area (narrower near top and bottom). Contents:
   - Brightness slider: changes the panel live while dragging.
   - Dimmed-brightness slider: previews live while the finger is down (never
     below ~5 % during the preview so the screen stays visible; label "Off"
     at 0), back to normal brightness on release.
   - Dim after: left/right arrows stepping Never, 30 s, 45 s, 1 min, 5 min,
     15 min (`screen_timeout_s`).
   - Both sliders open at the current values.
   - **Saving:** values go into the shared settings immediately (so the web
     panel shows them) but are written to NVS once, when the panel closes,
     and only if something changed. The write is done by the sensor task (a
     flag), never by the UI code (NVS writes freeze both cores ~1 s).
   - Snooze 1 h / Cancel snooze, with a one-line alarm status.
   - WiFi: SSID, RSSI, IP.
   - Sensor: status text, last fan clean date, a "Clean fan now" button.
   - Battery: percentage and voltage (if fitted).
   - Fan plug (Tapo) state: shows "checking..." when the panel opens; a
     background task (not the UI, not the web server) calls `tapo_run(
     TAPO_STATUS)` and fills in on/off/"no answer". No on/off buttons here.
   - Firmware version and uptime.
   - Hold-to-restart button (2 s press).
   - Opening it while the alarm rings also silences it (accepted).
   Rejected by the owner: a 7th page for this; adding a WiFi network
   on-device (needs text entry).
2. **Bigger ring, narrower charts.** On upstream the 430 px charts poke out
   past the ends of the 380 px arc into the gap by the bezel (photo of the
   noise and PM pages); the owner finds that ugly. Start with `RING_D` 448
   (9 px from the 466 px glass edge; the case does not cover the screen) and
   chart width 340. Derivation: arc 22 px thick, so outer radius 224; the
   chart band is y +55..+145, and at y = +145 the arc's outer edge is
   sqrt(224^2 - 145^2) = ~170 px from the centre, so a 340 px chart never
   shows outside the ring. Inner free radius becomes 202 (was 168); check
   every page in the simulator. Keep sizes even (2 px alignment rule).
3. **Idle page: move the IP down**; it currently overlaps the VOC value (row
   at the bottom of the grid). Put it between the last row and the page dots.
4. **PM page: all four PM curves on one chart, tap a value to focus it**
   (revised by the owner 10-12-2026; was "tap to switch the single curve").
   Four series, one hue each; the focused one in full colour, the other three
   dimmed (colour mixed ~65 % toward the black background, since lv_chart
   series colours have no alpha and line dash/width styles apply to ALL
   series, not one). Focused curve drawn on top (check LVGL's series draw
   order in the simulator; re-add the series last if needed). One shared
   y-scale covering all four, so heights compare honestly. Tapping PM1.0 /
   PM4.0 / PM10 focuses it and highlights its label in its hue. Tapping the
   value that is already focused does NOTHING (owner, 10-12-2026: no toggle
   back). Tapping the big PM2.5 number in the ring focuses PM2.5 (confirmed by
   the owner 10-12-2026). Resets to PM2.5 on restart.
   **Keep the traffic-light colours** (owner): the PM1.0/4.0/10 numbers are
   already coloured by health level on upstream (photo: green 0.8/1.4/1.6),
   and that must stay. The curve's hue is shown instead by a small filled
   circle beside each PM name (and beside the PM2.5 caption), so the link
   between a number and its curve does not depend on the number's colour.
   The focus highlight is on the name/circle, not the number. The big number stays
   PM2.5. Caveat told to the owner: on the SEN66 the four values are derived
   from one particle count and often sit almost on top of each other in clean
   air, so the dim curves will mostly hide behind the focused one until there
   is smoke or dust. History already stores all metrics; RAM cost is three
   extra 60-point series (negligible).
5. **Web History card:** checkboxes to overlay PM1.0, PM2.5, PM4.0 and PM10
   on one chart in different colours. Also add PM4.0 to the metric dropdown
   (missing upstream and in the fork).
6. **Tap left/right edges to change page** (strips ~60 px wide inside the
   circle; only a tap without movement counts, so swipes still work). Keep
   existing tap meanings first: a tap on a dimmed screen only wakes it; a tap
   while the alarm rings only silences it.
7. **Edge taps wrap round** (past the last page goes to the first and vice
   versa). Swipes do NOT wrap (owner dropped it, 09-12-2026: LVGL's tileview
   cannot wrap swipes cleanly).
8. **Idle view ("sleep menu" / "idle menu" in the owner's words): optional
   noise reading.** A web panel setting to show or hide the noise value on the
   idle view (he does not find it useful). Append-only settings field.
9. **Default page setting** in the web panel: which page the screen shows at
   boot. Suggested scope: boot only; waking from dim still returns to the page
   you were on (ask before changing that).

10. **Units on/off** (owner, 10-12-2026): web panel checkbox "Show units on
    the screen", default on, append-only settings field, passed in
    `ui_config_t`; applies to the screen only (the web panel keeps its
    units). With it off, `value_unit_create()` hides the unit label. Also a
    toggle in the swipe-down panel (item 1), applied LIVE there (it only
    shows/hides the unit labels, no rebuild), saved with the other panel
    values when the panel closes.
11. **Large text option** (owner, 10-12-2026): his "small" is today's sizes.
    A web setting now, and a toggle in the swipe-down panel (item 1) once that
    exists. Large: idle values 22->28, idle names, IP and status time 14/16 ->
    16/22; summary minis and PM minis 22->28; gases page captions 14->16 and
    the hint 14->16. Only Montserrat 14/16/22/28/48 are compiled in; a new
    size (e.g. 32 or 36) costs roughly 30-60 KB of flash each (the app
    partitions are 4 MB, fine) and the German fallback glyph files exist only
    at the current sizes. Fit is the hard part: the idle grid has 112 px
    columns, so large text pairs best with units off and with item 2 (ring
    448, inner free radius 202 instead of 168). Do item 2 first, then this,
    checking every page in the simulator at both sizes. Applying the change
    live from the swipe-down panel means rebuilding the screens (delete and
    re-create the tileview); from the web it can simply apply on the restart
    that saving already does.
    From the owner's photos of upstream (idle view, PM page, noise page): the
    idle grid uses only the middle ~260 px of the glass, rows 64 px apart, and
    the IP overlaps the VOC row (item 3). Values at 28 px fit vertically;
    horizontally "1001 ppm"-type pairs at 28 px with a 14 px unit are ~95 px
    against 112 px columns, so keep the unit at 14 px even in large mode.
12. **Web panel: "?" help beside every reading** (owner, 10-12-2026), in
    "Right now" (and reused by the alarm-rules table, ONE text table for both
    so they cannot drift). Click opens a bubble/popover; hover shows it on a
    PC. Each text: what the sensor measures and how (SEN66: laser particle
    counter; photoacoustic NDIR CO2 (check the SEN6x datasheet before writing it); MOx VOC/NOx with Sensirion's index
    algorithm, 100 = this sensor's own 24 h average for VOC, 1 = baseline for
    NOx, so it is relative, not a concentration), why it matters, a sourced
    good range (WHO 2021, UK objectives, ASHRAE/CIBSE-type comfort bands), and
    what it tends to track (ABS printing: VOC jumps from styrene and other
    organics, PM partly; CO2: people and ventilation; NOx: gas hob, traffic;
    humidity: mould/condensation, 40-60 %; temperature: comfort, and this
    sensor reads ~+0.4 C on upstream measurements). Keep texts short,
    English, and add sources in the README. Cost: a few KB of page text in
    flash, no RAM.

13. **Own web installer** (owner, 10-12-2026; do once the fork builds and
    works on the device). A browser flash page for this fork, like upstream's
    `flash.html` (ESP Web Tools on GitHub Pages, branch `gh-pages`), so the
    device can be flashed from Chrome/Edge over USB without ESP-IDF. Follow
    the "Publishing to the web installer (upstream only)" notes further down: merged image from
    `idf.py merge-bin` (NOT `build/monitor_sen66.bin`, which is app-only and
    does not boot at offset 0), `firmware/manifest.json` with version and
    path, bump `APP_VERSION` first, and English text on the page. Upstream
    has no CI, so publishing is manual unless we add a GitHub Actions
    workflow (optional, decide with the owner). Fork repo:
    https://github.com/orbitinstasis/Monitor-SEN66 (public, pushed
    10-12-2026 with fork.5; verified identical to the delivered files).

**Owner's build machine (10-12-2026):** personal Windows 11 PC. Local clone
of the fork at `D:\Github_Repos\Monitor-SEN66` (cloned with GitHub Desktop;
no spaces, not OneDrive). ESP-IDF v5.5.6 via Espressif's classic OFFLINE
installer (not EIM) at the default `C:\Espressif`; build from its "ESP-IDF 5.5
PowerShell" shortcut. In WSL the clone is `/mnt/d/Github_Repos/Monitor-SEN66`.
The install guide docx still shows the example paths `C:\esp\Monitor-SEN66`
and `/mnt/c/esp/...`: update it to these with the next batch.

**FIRST REAL BUILD: PASSED (10-12-2026).** fork.5 built first time with
ESP-IDF v5.5.6 on the owner's PC: no errors, 1903/1903 steps, app image
0x197c30 bytes (~1.6 MB), 60 % of the 4 MB app partition free, bootloader 33 %
free. Component versions stayed as locked (LVGL 9.5.0, esp_lvgl_port 2.9.0,
esp_lcd_co5300 2.1.0, cst9217 2.0.0); the component manager rewrote only the
idf version in `dependencies.lock`. The registry offers LVGL 9.6, port 2.9.3
and co5300 2.2.0: do NOT update until the fork is verified on the device. The
installer showed two "exit code 127" errors in `git submodule foreach` steps
(fileMode, newlines); `git submodule status` was clean and `idf.py --version`
reports `v5.5.6-dirty` as a result, harmless.

**FIRST FLASH (10-12-2026): boots and works.** Log clean (no E lines):
settings migrated from upstream NVS ("504 of 808 bytes", CO2 rule migrated,
WiFi kept and reconnected, WPA3); display buffer in PSRAM (424 KB) with 29 KB
internal staging; SEN66 found (serial 4C515B574DA27B86, firmware 4.0);
**free internal heap after boot 82 KB** (upstream left ~42 KB, so the PSRAM
move freed ~40 KB); web panel shows 1.7.3-fork.5; test alarm works. Screen
first looked dead: his upstream brightness setting of 1 carried over (works
as designed, but see the clamp item below). Owner: redraw is a bit slower
than upstream but "totally acceptable".
Small fixes found, for the next batch:
- Two Spanish log strings left: `net.c:85` "conectado, IP" and
  `pmu_axp2101.c:62` "PMU presente".
- Minimum brightness (owner, 10-12-2026): a normal brightness of 1 makes the
  AMOLED look off. New web setting "Minimum brightness" (append-only field,
  default ~10 of 255): the normal-brightness slider (web, and the swipe-down
  panel later) cannot go below it, and sanitising raises a stored normal
  brightness to it. The dimmed brightness is NOT limited by it (may stay at
  0 = off). The owner can still set the minimum to 0 deliberately.
- **NOx index stuck at 1 (owner, 10-12-2026).** Burning paper near the
  sensor sent VOC and CO2 high and triggered the alarm, but NOx stayed at 1
  (1 h chart flat). Checked: parsing in `sen66.c` matches the SEN66 layout
  for 0x0300 (NOx = int16 / 10, same as VOC, which works) and is upstream
  code; the panel shows Sensor OK, so the status register has no VOC/NOx gas
  error. Most likely NOT a fault: 1 is the index floor and the clean-air
  baseline; paper burns cool with little fuel nitrogen, so little NOx, and
  the strong reducing VOCs in smoke act against the oxidising NOx signal on a
  MOx pixel. Next checks: a gas hob or a butane lighter flame held near it
  for ~30 s. **Done by the owner the same day: a butane lighter flame for
  ~30 s also left NOx at 1** (it set off other alarms). Suspicion of the NOx
  pixel is now ~50/50; the raw-signal diagnostic decides it, so do it FIRST in
  batch (a): read the raw VOC/NOx ticks
  (SEN66 "read raw values", check the command code and word order in the
  SEN6x datasheet before coding) and show them in the web panel, so a dead
  NOx pixel (raw ticks flat) can be told from a quiet one.
- **Device checklist on fork.5 (owner, 10-12-2026): 45 pass, 8 fail,
  7 skip, 2 not needed (W2, W3).** Failures and findings, all for batch (a):
  - D5 smoothness: no tearing, but swipes feel unresponsive; each page swipe
    starts, pauses very briefly part-way, then resumes; ~half of quick/short
    swipes snap back to the same page. Plan: detect the swipe with LVGL's
    gesture event (short fast flicks count) and animate the tile change
    ourselves with a short ease-out, retargeting if another swipe arrives;
    find what blocks mid-animation (suspects: the 1 Hz `ui_update()` holding
    the LVGL lock, chart redraws when a page comes into view, the PSRAM
    buffer). Quick A/B for the owner: one build with `DISPLAY_PSRAM_BUFFER 0`.
    **Scope cut by the owner (10-12-2026):** the brief pause "isn't so bad";
    priority is a faster page animation, then short swipes registering. Do
    not spend effort hunting the pause unless it falls out of that work.
  - D6 power icon: wants it slightly lower (it sits on the PM chart line).
  - D8 idle IP still overlaps the VOC row (= item 3).
  - P2 web "Right now" order should be PM1.0, PM2.5, PM4.0, PM10 (today
    PM2.5, PM10, PM1.0, PM4.0: order of the `M` map in the page JS).
  - P4 "no ? in the alarm table": rendered the real page in headless Chrome
    and the nine "?" buttons ARE there (last column, dim #334155 pills). He
    uses Firefox. His full-page screenshot (Chrome and Firefox) shows them
    too, at the far right of every row: he had not noticed them. Resolved as
    "too subtle": make the "?" buttons more visible (brighter, larger, maybe
    next to the reading name instead of a separate last column).
  - H1 History shows one metric at a time: extend item 5 to choosing several
    metrics (same-unit ones share an axis; others as stacked small charts).
  - H2 CSV time column shows ##### in Excel: column too narrow for a date
    (Excel issue, data fine; epoch shows 1.8E+09). Optional: nothing to fix in
    firmware; told him to widen the column.
  - B2 restore accepts any JSON: add a marker to backups (e.g.
    "backup_of":"monitor-sen66" + version) and have the page refuse files
    without it; the server already ignores unknown keys and sanitises.
  - T3 Tapo: intermittent "request failed (HTTP 403)" on Fan on/off;
    sometimes the plug still switched (the 403 hit the read-back
    get_device_info), once it did not (403 on set_device_info). Plan, as
    python-kasa does: on 403 redo the handshake once and retry that request;
    keep the KLAP session between actions until its TIMEOUT (fewer
    handshakes); say clearly whether the switch happened but could not be
    confirmed. Plug firmware 1.4.6 does speak KLAP (Check works).
  - T4 the Tapo password field shows a filled, revealable password after
    saving: the firmware never sends it back (GET has no tapo_pass; only the
    with-secrets backup does), so it is the browser's password manager
    autofilling the email+password pair. Make the page stop the autofill
    (readonly until focus or similar) so it shows "(unchanged)" like WiFi.
  - NOx stays 1 even with a lighter flame (see the NOx item).
  - **PSRAM A/B done by the owner (10-12-2026):** built with
    `DISPLAY_PSRAM_BUFFER 0`: swiping noticeably smoother and faster, the
    short pause near the start of each swipe still there but shorter (so it
    is partly the animation/gesture handling, not only PSRAM). Owner's
    message read "there is now screen tearing", probably a typo for "no";
    asked him to confirm: he confirmed REAL tearing (horizontal jagged edges
    while swiping) with the internal buffer, and **free internal heap 32 KB**
    at boot (upstream left ~42 KB; the fork's own additions use the rest).
    32 KB is below what upstream already called tight (26 KB failed, 42 KB
    ok) for WiFi + web + MQTT + OTA + Tapo, so advised going back to
    `DISPLAY_PSRAM_BUFFER 1` for daily use. Diffed against upstream: with
    PSRAM off the fork's display path is the same as upstream (runtime row
    count, no TE sync). Tearing comes from flushing a partial buffer in
    several chunks per frame with no sync to the panel scan; fewer rows (less
    free RAM) = more chunks = more visible. Plan for batch (a): keep the
    full-frame PSRAM buffer and add tear-free sync on the panel's TE pin
    (GPIO13 = LCD_TE in `board.h`): wait for the TE edge before sending a
    frame; a full 466x466 frame over QSPI at 80 MHz takes ~11 ms, under the
    ~16.7 ms scan, so it can stay ahead of the scan. Plus the swipe rework
    and a shorter page animation (owner: still a tad slow even without
    PSRAM). That build warned `stage_draw_bitmap` and
    `s_stage_panel` defined but not used: wrap the staging code in
    `#if DISPLAY_PSRAM_BUFFER` so either setting builds clean. Advised: keep
    the internal buffer for now (nothing needs the memory yet), read the
    "free internal heap" figure from that build's boot log, and revisit when
    the Bambu TLS connection lands; a middle option then is an internal
    buffer with fewer rows instead of PSRAM.
  - **Fan plug x printer (owner, 10-12-2026):** once printer monitoring is
    proven, link the Tapo fan to printer events (e.g. fan on when a print
    starts, off N minutes after it ends). This is the "automation rules"
    section planned for the Bambu work (greyed out until monitoring works).
    Fan control itself works well on the owner's plug (firmware 1.4.6).
- **Silencing should quiet ALL alerts for a while** (owner, 10-12-2026). Seen:
  burning paper rang the alarm, he silenced it, and it rang again once or
  twice almost at once. Cause (from `alarm_check()` in `app_main.c`): silence
  only stops the current ring; every rule triggers on its own, so one smoke
  event fires several in a row (VOC jump, VOC > 250, CO2 > 1200, PM2.5 > 35),
  each starting a new ring. Fix agreed: silencing (touch or web) starts a
  quiet period using the existing snooze mechanism; new length setting
  "After silencing, stay quiet for (minutes)", default 15, 0 = off (old
  behaviour), max e.g. 240, append-only settings field. Alerts keep being
  logged and the screen keeps its colours during it; "Cancel snooze" ends it;
  the web panel's snooze line shows the time left. Trade-off told to the
  owner: a genuinely new problem inside the quiet period does not ring.
- **Alarm banner names the sensor** (owner, 10-12-2026). Today the banner
  (`ui_set_alarm()`, top layer, y = -80) only says "tap to silence". Show
  which rule fired and its value, e.g. "VOC high: 312", or "VOC jump" for the
  rise alert; if several are active, the latest plus "+1". Pass the metric
  and value from `alarm_check()` to the UI (ui.c must stay ESP-IDF free). The
  web panel's alarm card should list the active rules too.
- **Swipe feel** (owner, 10-12-2026): the page-change animation takes ~0.6 s
  and a second swipe during it is ignored (stays on the same page). Shorten
  the tileview snap animation and make a swipe that arrives mid-animation
  continue to the following page. Check LVGL 9.5's tileview/scroll snap code
  for where the duration comes from before changing it. The PSRAM buffer
  lowers the frame rate, which makes it look slower/choppier; compare with
  `DISPLAY_PSRAM_BUFFER 0` if in doubt.
- **All-clear chime vs quiet period:** today the two-tone "all clear"
  (880 -> 660 Hz) plays when every active rule has cleared, but NOT while
  snoozed. Once silencing starts a quiet period it would be suppressed after
  a silence. Proposed to the owner: still play the all-clear during the
  post-silence quiet period (it is short and is good news), keep it muted
  during a manual snooze. Confirm with him.
- Before the owner flashes PrintSphere onto this same board (10-12-2026):
  advised a web-panel backup WITH passwords first; afterwards
  `idf.py -p COM7 erase-flash` then flash ours, set WiFi via the
  SEN66-D0DD58 setup network (192.168.4.1), then restore the backup.
- Order agreed 10-12-2026: the owner first runs the device checklist on
  fork.5; every failure he reports goes into batch (a) together with the
  items above.
- Web "Right now" prints JS numbers raw, so 1.0 shows as "1" and 22.0 as
  "22": format with the metric's decimals.
- **PSRAM render buffer: revisit at the end** (owner, 10-12-2026). Once the
  planned features (Bambu TLS, swipe panel) are in, check the free internal
  heap; if there is enough headroom, move LVGL's buffer back to internal RAM
  (`DISPLAY_PSRAM_BUFFER 0` in `display.c`) for faster redraws.
Photos of fork.5 on the device (10-12-2026): units render well on the
summary page and the idle grid (fit inside the glass, bottoms aligned). Two
findings: (1) on the PM page the right-hand mini ("1.5 ug/m3") already ends
almost on the arc's inner edge, so two-digit PM values WILL touch the ring
until item 2 (ring 448) lands; then widen the PM minis from +-95 to ~+-110 and
re-check with `--scenario bad`. (2) The temperature unit is a capital "C" in
14 px next to 22 px digits and reads like a lowercase "c". Options: draw it
at 16 px, or add a degree sign: regenerate the `main/fonts/font_de_*.c`
fallback fonts with lv_font_conv adding glyph 0xB0 (needs npm/network; Claude's
sandbox had none) and use "\xC2\xB0C" for the screen unit only.
The owner's on-device list (ring not at the edge, charts reaching the edge,
edge taps, swipe-down panel, IP over VOC, PM taps) is all the PLANNED items
1-7 above, not yet implemented; told him so.

**GitHub account separation (owner, 10-12-2026).** The owner does not want
this personal project mixed with his WORK GitHub account. The fork is public,
so read it ANONYMOUSLY only (plain `git clone` of the public URL; `add_repo`
with read access, which attaches no credentials). Never call `add_repo` with
`access: "push"`, never use GitHub API/MCP tools on it, never push: any push
from a work-linked Claude session would go through whatever GitHub account
that session is linked to. Changes go to the owner as files or a zip, and he
commits from his personal GitHub account.

**fork.6 device test (owner, 10-12-2026)**, after `erase-flash`, setup AP and
restoring his fork.5 backup: 1, 2, 5 (likely), 6, 8, 9, 11, 12, 13 pass;
7 partly; **3 FAILS: no sound at all** (banner shows, alarm can be
silenced, Test alarm silent, volume 84). **CONFIRMED by the owner: a 10 s
USB power cycle brought the sound back.** Hypothesis was (~65 %): he ran
PrintSphere on the board just before; the ES8311 codec stays powered across
a flash (USB), and `codec_init()` only pulses the digital reset bits of reg
0x00, which do NOT restore registers. PrintSphere (esp_codec_dev) mutes the
DAC through reg 0x31 when idle; our init never writes 0x31, so the DAC stays
muted. Asked him to unplug power ~10 s (full codec power cycle) as the test.
Fix for fork.7 regardless: write 0x31 = 0x00 (unmute) in codec_init (and
consider re-asserting it before each sound). Other findings:
- 7: the Brightness slider's lower limit only updates after Save + restart
  (set from brightness_min on page load); the screen does respect the floor
  live (server clamp). Fix: update the slider's min as the Minimum field is
  typed. Dimmed brightness stays unlimited (agreed).
- 10: **NOx pixel works**: raw NOx ticks ~15,480 (+-50 noise) rose to ~17,700
  with a lighter; index went 1 -> 2 -> 4. So NOx = 1 in normal air is
  correct; issue closed. The raw row can stay as a diagnostic.
- 6: owner suggests the Climate page should ignore the units toggle (lots of
  room), or show temperature/humidity small under the battery icon on every
  page and drop the Climate page. Recommended: exempt the Climate page from
  the toggle and keep it (it has the only on-device temp/humidity chart).
  Owner: revisit the temp/humidity line on every page "at the end if there's
  space".
- 11: "?" in Right now = fork.9 help bubbles (planned, not missing).
- Swipe speed/short swipes = fork.7 (planned, not in fork.6).
- New requests: "Reset to defaults" button for the alarm sound settings
  (fork.7); WiFi network scan + pick in the setup page like PrintSphere
  (put with the setup-AP batch: an AP+STA scan can briefly upset the phone's
  connection to the setup AP, needs care, not trivial); no more docx/xlsx in
  the fork zips (owner, 10-12-2026).
- Clock and network line (owner, 10-12-2026): the 16 px clock is "so small
  it's basically useless"; make it larger (22-28 px; with the 448 ring the
  free width at y = -140 is ample) in fork.7. The "wifi / no wifi / mqtt"
  line moves to the swipe-down panel (fork.8); on the pages show only a
  small warning, in RED, while WiFi (or MQTT, if configured) is down
  (owner agreed 10-12-2026). Done in fork.7 for the pages.
- Printer pages (later): use OUR ring style for print progress 0-100 % (the
  270-degree arc like the gauges), not PrintSphere's full circle; take its
  elements, not its layout. Show the owner mockups of the printer pages and
  the web monitoring section BEFORE coding them. Note: PrintSphere kept
  "printing 100 %" for ~5 min after the print ended (printer finishing); the
  fan-off delay should count from the printer's FINISH state.

**Checking the screen without SDL (fork.6):** `sim/build_headless.sh
[LVGL_DIR]` builds the simulator with no window (fake clock, in-memory
display) and `--shots` saves BMPs; `BANNER="CO2 high: 1250 ppm"` also shows
the alarm banner and saves the top layer as `top_N.bmp` (ARGB, overlay it on
`sen66_N.bmp`). In Claude's sandbox: `git clone --depth 1 --branch v9.5.0
https://github.com/lvgl/lvgl` (GitHub is reachable; SDL2 is not installed),
then build and convert with PIL. Use it to check every layout change before
sending it. LVGL's `lv_snapshot` of the screen never includes the top layer.

**Overall build order (agreed 10-12-2026, supersedes the list below):**
- **fork.6 = DONE 10-12-2026 (host tests + headless renders only; not yet
  flashed):** everything listed on the next lines, see the README changelog.
  Not done in it, by choice: nothing; the "?" help bubbles in Right now
  stay in fork.9. Tapo note for later: `tapo_run()` keeps a static KLAP
  session and is NOT thread-safe; add a mutex before the printer automation
  calls it from another task.
- fork.6 = quick fixes from the checklist: Tapo 403 retry + session reuse,
  restore marker, Right-now order, "?" style, web decimals, Spanish logs,
  minimum brightness setting, silence quiet period (+ all-clear during it),
  alarm banner names the sensor, units toggle, NOx raw-signal diagnostic,
  display.c warnings, idle IP lower, power icon lower, temperature unit size.
- **fork.7 = DONE 10-12-2026 (PC checks only; not yet flashed):** ring 448,
  340 px charts, wider minis, 180 ms page animation, short swipes count
  (>= 35 px), edge taps with wrap, clock 28 px, red "no wifi"/"no mqtt"
  only, Climate keeps units, codec unmute (reg 0x31), live brightness floor,
  alarm sound reset button, VOC jump default 150. TE sync NOT done: tearing
  only happened with the internal buffer; revisit only if that comes back.
  `sim/build_headless/swipe_test` checks the swipe/tap logic headlessly.
- fork.7 = screen layout and feel: ring 448 + 340 px charts + wider PM minis,
  faster page animation + short swipes count, TE sync (tearing), edge taps.
- fork.7.1 (done, 10-12-2026) = fork.7 test fixes: 6 px panel column offset
  (pages were off-centre), ring 460, clickable charts/containers swallowed
  presses (short swipes snapped back), 120 ms page animation + serial timing
  log, 36 px clock.
- fork.8 (done, 10-12-2026, not yet flashed) = swipe-down panel. Open:
  drag down from above y=-60, >=40 px. Brightness (live, saved 5 s after the
  last change by sensor_task via `panel_save_request()`), Units toggle
  (live via `unit_register`), Snooze 1 h, status, About, Restart (2 taps),
  version. Web footer with the same About text. Tap anim 180 / swipe 120,
  SWIPE_MIN_PX 25 + SWIPE_MIN_SHIFT 15. Deferred from the plan: large-text
  toggle (fork.9), Tapo state (needs tracked state, comes with printer
  automation).
- fork.8 device test (10-12-2026): all 14 passed. fork.8.1 = panel backdrop
  blur (LVGL 9.5 `blur_backdrop`, radius 40, bg ~45 % black; pages pause
  while open since anything changing underneath re-blurs the whole screen;
  `PANEL_BLUR 0` to revert) and battery red below 20 % in every power state.
  Owner noticed (test 8) that an alert crossing during a snooze stays silent
  after the snooze ends while the reading is still high (the rule is latched
  until it drops below Re-arm). Owner said that is fine; I suggested a
  reminder ring when a snooze/quiet period ends with a rule still active, as
  an option. Not implemented.
- fork.8.1 device test (10-12-2026): passed (battery test skipped, no
  battery fitted). Owner: slide is choppier with blur but acceptable; asked
  whether the blur is live or a frozen image (it is LIVE: every frame while
  the panel moves or its content changes). Phone-style finger tracking of the
  panel: "over engineered" unless easy.
- **Requested for the next major fork (fork.9), owner 10-12-2026:**
  (a) the snooze/quiet-end reminder ring (ring once when a snooze or quiet
  period ends and a threshold rule is still active);
  (b) **clock mode**: tapping the clock opens a full-screen clock, the time
  almost the full screen width, a smaller full-date subtitle, temperature and
  humidity in a big font, and CO2, PM2.5 and VOC smaller on a lower line;
  tapping anywhere returns to the previous page. Only Montserrat <= 48 px is
  compiled in, so the big digits need a generated digits-only font (PIL with
  FreeType + LVGL's scripts/built_in_font/Montserrat-Medium.ttf is available
  in the sandbox; lv_font_conv is not, no network).
  Owner asked to see the plan for fork.9 and the remaining feature list
  BEFORE it is built. Plan shown 10-12-2026; owner's answers: frozen blur +
  finger tracking yes (he deletes sdkconfig once); no idle-noise setting
  ("we don't deal with noise at all anymore"); large text, help bubbles and
  web PM overlay go INTO fork.9 (no fork.10 split); clock mode never dims,
  with its own clock brightness slider in the panel and web page.
- **fork.9 (done 10-12-2026, not yet flashed):** clock mode, reminder ring,
  frozen panel backdrop + finger tracking, PM chart focus, default page
  (incl. clock), large text (restart to apply), web "?" help (`AB` table,
  shared with the alarm table) and web PM history overlay. See the README
  changelog. Key facts for the next person:
  - `ui_backdrop_bytes()` ~470 KB, PSRAM buffer from app_main; needs
    `LV_USE_SNAPSHOT` (sdkconfig.defaults has it; old sdkconfigs do not, so
    the owner must delete sdkconfig once). Boot log line "panel backdrop:".
  - Clock font: `tools/gen_clock_font.py` (Pillow + FreeType, LVGL's
    Montserrat-Medium.ttf). Tabular digits, tight line box (98 px).
  - PM series slot 0 is drawn on top (lv_chart draws last-to-first).
  - All page children stay non-clickable; taps are hit-tested in
    `on_tile_clicked` (clock label, PM values, edges) in that order.
  - **fork.9 device test (10-12-2026):** tapping the clock FROZE the device:
    LVGL's built-in 64 KB pool could not give the ~8 KB glyph buffer for the
    130 px digits and `LV_ASSERT_MALLOC` loops forever (task WDT on IDLE0,
    LVGL task in lv_draw_label.c:646). fork.9.1 switches to
    `CONFIG_LV_USE_CLIB_MALLOC` (owner must delete sdkconfig again) with a
    48 px fallback font when built on the old pool. LESSON: the simulator
    uses the C heap, so LVGL memory exhaustion never shows there; anything
    that allocates big LVGL buffers must be thought through for the device.
    Watch the "free internal heap" boot line after this change.
    Other results: panel drag needed a long held drag (commit 60 -> 30 px);
    web clock preview never ended (restore=1 after 2 s); reminder ring OK;
    large text "no change" after the panel double tap: NOT reproduced on the
    PC (the code path saves and restarts); asked the owner to check the
    boot log line "large text: on/off" and what changes (secondary values
    only). Owner asked: clock mode on battery shows a small battery level
    and goes black after 3 min (done in fork.9.1); web history checkbox per
    reading (done).
  - **fork.9.1 device test (10-12-2026): passed** (battery test skipped, no
    battery yet). Boot log: "LVGL memory: C heap", "large text: on" (owner
    now sees the difference). Still need the "boot complete (free internal
    heap ...)" line to compare with the 82 KB before the allocator change.
    Owner requests for the next fork:
    (a) web history: auto-ranging time axis (the x axis spans from the first
        data point to now, growing until it reaches the selected period, so
        a fresh boot is not a squashed line at the right edge), y-axis
        numbers, and hover / tap readout of the values at that time;
    (b) asked whether the panel can open from a swipe down that starts lower
        (near the middle). Proposed: open from anywhere in the top two
        thirds of the screen (start above y = +80) instead of above y = -60;
        closing already works by dragging up anywhere on the panel's
        background. Waiting for his answer.
    Confirmed: the clock-mode battery level shows only on battery (battery
    present and no USB), never when plugged in.
  - **Bambu requirement (owner, 10-12-2026):** the device must notice a
    printer that is switched on later (e.g. a day after boot) and connect by
    itself: keep the cloud MQTT session up with reconnect backoff, and poll
    at a modest interval (e.g. request a full status / check the device's
    online flag every 1-5 minutes) rather than giving up after boot.
  - **Decisions 10-12-2026 (owner), after the printer mockups** (design canvas
    "AirRing printer monitoring mockups" in his claude.ai artifacts):
    fork.10 = panel opens from the top two-thirds, auto-closes after 20 s,
    opening it silences the alarm, status adds battery voltage, uptime and
    last fan clean, Clean fan button, fan plug state checked in the
    background on open with a "Turn plug on/off" button that ALWAYS
    overrides the automation, web history auto-range x axis + y numbers +
    hover/tap readout. Dim after stays web-only.
    Later: a simple SLEEP button (web page and panel) = clock and date only,
    no sensor, no connections. NO temperature/humidity line on every page.
    Bambu: mockups approved (print status page in three states, AMS page,
    web Printer section) EXCEPT drop the filament % values (not tracked).
    Jump to the print page when a print starts. Print page shows "idle" or
    "offline" when nothing prints. If the screen dims while on the print
    page during a print, show a second idle view with the printer values
    plus CO2, PM and VOC; from any other page, the normal idle view.
    Fan-off countdown after a failed or cancelled print only if the print
    actually started. Manual plug button overrides the automation.
    Owner is worried about token use: keep Bambu work in small, testable
    forks.
  - Still open from the original panel spec (fork.8 built a reduced panel):
    dimmed-brightness slider, Dim-after stepper, 1-min auto-close, last fan
    clean + Clean fan now, battery voltage, uptime, Tapo state (background
    check), opening the panel silences a ringing alarm.
- Original fork.8 plan: swipe-down panel (brightness, units/large-text toggles, snooze,
  WiFi/sensor/battery/Tapo, restart) **plus an About button** (owner,
  10-12-2026): project name, fork URL github.com/orbitinstasis/Monitor-SEN66,
  upstream credit (socquique/Monitor-SEN66), year, version, and the licence
  (PolyForm Noncommercial 1.0.0, whose "Required Notice" lines must be kept).
  The same About text as a footer at the bottom of the web page.
  fork.7.1 device test (10-12-2026): all passed. Serial log: release->anim
  0-10 ms, anim 135-190 ms for a 120 ms setting, so the slowness is frame
  rate (each frame is a full 466x466 redraw through the PSRAM buffer, ~30-60
  ms), not timing; owner sees it as "chunks". Do not tune timings further;
  revisit with the PSRAM vs internal buffer review. For fork.8, two small
  items: (1) edge taps back to 180 ms (120 felt too fast on taps; keep 120
  for swipes); (2) a swipe released early sometimes snaps back while holding
  at the end always completes: likely the last touch points before lift are
  missed at low frame rate, so the measured dx is short. Cheap fix: also
  count the swipe if the page has already moved >= ~15 px in that
  direction, and/or SWIPE_MIN_PX 35 -> 25. Owner: "we're over engineering
  it", keep it small.
- fork.9 = PM chart focus, large text, help bubbles, default page, web
  history multi-metric.
- then the setup screen + WPA2 setup AP; then Bambu phases 1-3.
Rationale given to the owner: fixes first because they affect daily use and
are small; layout before Bambu because the printer pages should be built on
the settled ring/page geometry, and the swipe-down panel will carry the Tapo
and printer state.

Build order agreed 10-12-2026: nothing from this list until the owner has
compiled and flashed fork.5. Then small batches with the simulator checked
before each reaches him: (a) units toggle + item 3 IP move + item 2 bigger
ring; (b) item 4 PM chart; (c) item 11 large text; (d) item 12 help texts;
then the swipe-down panel (item 1) carrying the units and large-text toggles.

Answered, no work needed: the idle-page timeout is already adjustable (Dim
after / `screen_timeout_s`, web panel; upstream's Spanish label "Atenuar
tras"); on battery the screen turns off instead of showing the idle view.

### Planned: sleep mode and a weekly schedule (09-12-2026)

- **Sleep button in the swipe-down panel:** screen off, SEN66 measurement
  stopped (sensor idle, so its fan stops: silence), CPU slowed if possible.
  A touch wakes it. WiFi stays up, so the web panel keeps working and can wake
  it too. Not ESP32 deep sleep (that drops WiFi and complicates wake).
- **7-day schedule** in the web panel: per weekday, an optional sleep window
  (start and end time, may cross midnight), plus "sleep until <date>" for
  being away. A touch during a scheduled window wakes it for a while (e.g. the
  dim timeout or 5 minutes), then it goes back to sleep.
- Consequences to show in the UI: no readings and **no alarms while asleep**
  (warn if a print is running, once printer monitoring exists); on wake the
  VOC/NOx indices read 0 for ~45 s and CO2 needs a few seconds (the VOC
  algorithm state is saved, so the baseline survives); the history shows a gap.

### Ideas from PrintSphere's hardware code (reviewed 09-12-2026)

- **DONE in fork.5 (untested):** units beside every on-screen reading via
  `value_unit_create()` in `ui.c` (flex row, number + grey 14 px unit). Width
  estimates (widest "999 ug/m3" ~86 px on the idle grid's 112 px columns;
  "100 ug/m3" ~100 px on the PM page's 95 px spacing, the tight one) were
  NOT checked in the simulator. If anything overlaps, run
  `./build/sen66_sim --scenario bad` first. Readings >= 100 now show no
  decimal on screen only.
- **DONE in fork.4 (untested):** PSRAM display buffer with internal DMA
  staging, and dynamic frequency scaling. **If the owner says the screen is
  slow or laggy, suspect the PSRAM buffer first**: try `DISPLAY_PSRAM_BUFFER 0`
  in `main/display.c` to compare, then more `DISPLAY_STAGE_ROWS`, or ESP-IDF
  5.5's `psram_dma_direct` flag on the panel I/O (DMA straight from PSRAM, no
  copy; upstream's earlier PSRAM failure predates it, untested here).
- **Display buffers in PSRAM with small internal DMA staging chunks**
  (`components/esp32_s3_touch_amoled_1_75/`, `bsp_dma_staging.h`). This fork
  keeps the LVGL buffer in internal DMA RAM (up to 144 KB), which is why only
  ~42 KB internal heap is left. Moving to PSRAM buffers + internal staging is
  the biggest memory win available and probably what makes the Bambu TLS
  connection fit. Do it before adding the cloud client; measure FPS after.
- **Tear avoidance with the panel's TE pin** (GPIO13, `LCD_TE` in `board.h`):
  optional, sync flushes to the panel refresh. Nice-to-have.
- **Dynamic frequency scaling** (`esp_pm_configure`, 80-240 MHz, light sleep
  off): small power saving, useful for sleep mode and battery.
- **Event melodies**: PrintSphere plays short melodies on print started,
  finished, error, printer alert (HMS), paused, filament change, reconnect and
  touch click, each switchable, optionally replaced by uploaded WAVs. Only
  relevant here once printer monitoring exists.
- Not better than ours / not needed: its PMU uses the XPowersLib library
  (ours is a small own driver; fine), display rotation support, two-board
  support.

### Under evaluation: printer status via Bambu Cloud (09-12-2026)

The owner found PrintSphere (github.com/cptkirki/PrintSphere, MakerWorld
2517189), a status display for Bambu printers on this same Waveshare board,
and will flash it on its own to test with his X2D. Reviewed at commit
b01e1d3 (v1.7.9, 18-11-2026):
- **No LAN-only or Developer Mode needed in "Cloud only" mode.** It logs in
  to Bambu Cloud's REST API (`api.bambulab.com`, email code / 2FA supported),
  stores the access token, connects to Bambu's MQTT broker
  (`us.mqtt.bambulab.com:8883`, TLS), subscribes to `device/<serial>/report`
  and sends `pushall` to `device/<serial>/request`. Its README says the X2D
  and H2 family need Developer Mode only for LOCAL status. This corrects the
  earlier note that printer status needs LAN-only mode.
- C++, about 23,600 lines in `main/src` (cloud client alone ~5,400). Not a
  drop-in merge into this C codebase.
- Its sdkconfig is tuned for TLS on this board (`SPIRAM_XIP_FROM_PSRAM`,
  `SPIRAM_MALLOC_RESERVE_INTERNAL=98304`, `MBEDTLS_DYNAMIC_BUFFER`). This fork
  has ~42 KB internal heap free after boot, so adding a cloud TLS MQTT
  connection here will need similar memory changes and testing.
- Licence: Federation Non-Commercial License 1.1 (non-commercial; sharing
  needs the licence text, the copyright notice and a note of changes).
  Compatible in spirit with this repo's PolyForm Noncommercial, but copied
  code would carry both licences. Preferred route if the test is positive:
  write a small C client for the few fields needed (state, progress,
  remaining time, layer, nozzle/bed/chamber temps), using PrintSphere only
  as a protocol reference.
- Why it is so big: two boards, cloud + local + hybrid modes, multi-printer
  profiles, AMS, HMS error descriptions (a 712 KB lookup table), JPEG camera
  snapshots, cover previews, a ~5,000-line web portal, WAV sounds, PIN
  security, USB provisioning, OTA. None of that is needed here.
- It does not use GPIO17/18 (checked), so the owner can test it with the
  SEN66 still wired. It stores the Bambu email, password and token in NVS in
  plain text (no NVS or flash encryption), like this fork stores the WiFi and
  Tapo passwords.
- **Owner's decisions if his test is positive (09-12-2026):**
  - Status only ("gets, not sets"): no printer commands.
  - Own small C client (REST sign-in incl. email code/2FA, token storage,
    cloud MQTT subscribe, parse a few fields), PrintSphere as protocol
    reference only. Licence is a non-issue for him: personal, non-commercial.
  - **One master switch** `printer_monitoring` (web panel setting, default
    off): when off, no Bambu API or MQTT connection at all, no printer page on
    the screen, and the web monitoring section is greyed out. Purpose: turn
    everything off in one place if Bambu ever blocks third-party access.
  - Screen: a printer page (state, progress, time left, layer, temps, plus
    the fan plug state). Tapo state also in the swipe-down panel, not its own
    page.
  - Web: a monitoring section with printer status, the fan plug controls,
    and automation rules (e.g. fan plug on when a print starts, off N minutes
    after it ends, on when the VOC alarm fires). The whole section is greyed
    out when monitoring is off or not working.
  - **Memory:** owner allows disabling peripherals to free memory (e.g. the
    microphones / sound meter); be memory-conscious throughout. Prefer making
    such features switchable (setting or Kconfig) over removing them, and
    measure the free internal heap in the boot log before and after.

- **TEST RESULT (owner, 10-12-2026): POSITIVE.** PrintSphere v1.7.9 in
  Cloud-only mode works with his X2D: status page (state, %, layer, nozzle /
  bed / chamber temps, time left, HMS code), AMS page (filament, AMS HT
  humidity/temp), model render, chimes. Its local mode never worked (as
  expected without Developer Mode): drop everything local (printer IP,
  hostname, serial-for-local, camera). It showed only the AMS HT, not his
  second unit (AMS 2): ours should loop over every AMS unit in the report
  ("show both; if hard, neither"). Its swipe is also a bit slow on this board.
  **Owner wants the port** "if not too many tokens / not complicated":
  primarily automatic fan (Tapo on at print start, off 15 min after the print
  ends; the 15 min adjustable), plus extra screen pages when a printer is
  connected (print status, AMS, model render) and a printer selection for
  more than one printer. Agreed phasing (after batch (a)):
  1. Cloud sign-in in the web panel incl. the email verification-code box
     (and 2FA), token storage, device list, cloud MQTT (TLS, verified),
     parse status fields, master switch, fan automation with the off delay,
     one printer status page. This is the value; do it first.
  2. AMS page (all units), printer selection.
  3. Print chimes, only these (owner, 10-12-2026): print started, print
     finished, print error, print paused, HMS alert, filament change. Not
     PrintSphere's "click" or "reconnect" sounds.
  **Model render: DROPPED entirely (owner, 10-12-2026).**
  Also (owner, 10-12-2026): the printer-driven fan control has its own web
  toggle ("Fan follows the printer", separate from the master monitoring
  switch, so monitoring can run without touching the fan); and the print
  status also appears in the web panel, with more detail than the screen
  where the report has it (e.g. file name, layer, speeds, temps, AMS slots,
  HMS codes).
  Own C implementation using PrintSphere only as a protocol reference
  (licence: Federation Non-Commercial 1.1; no code copied). Prefer storing
  the access/refresh token and NOT keeping the Bambu password after sign-in,
  if the token refresh flow allows it (smaller exposure). Put mbedTLS buffers
  in PSRAM (`MBEDTLS_EXTERNAL_MEM_ALLOC` / dynamic buffers) and measure the
  heap. Not wanted: PrintSphere's portal PIN ("hold for PIN"), swipe up/down
  brightness (our swipe-down opens the settings panel; brightness lives
  there).
- **Setup access point (owner, 10-12-2026, from PrintSphere):** (1) a
  dedicated setup screen on the OLED while the setup AP is up, showing the AP
  name, its password and http://192.168.4.1; (2) the setup AP must be WPA2
  with a password, not open. PrintSphere uses a fixed published password;
  better: a random 8+ character password generated once per device, stored in
  NVS and shown only on the screen (so joining needs physical access).
  Keep it ASCII and avoid look-alike characters (0/O, 1/l).

### Decided by the owner

- **Brightness bug (fixed in code, untested):** upstream's brightness never
  changed the panel (raw 0x51 without the CO5300 QSPI command wrapper). See
  fork.3 changelog. Verify in test plan step 5.
- **Peripherals not wanted (09-12-2026):** the microphones (sound meter /
  noise page) and the QMI8658 motion sensor are "totally unnecessary" to the
  owner. **Done in fork.4:** `FEATURE_MICROPHONE 0` in `main/fork_features.h`
  removes the sound meter everywhere (see the changelog). The planned
  "show noise on idle view" web option is therefore moot unless the switch is
  turned back on. The IMU is not
  initialised by this firmware anyway (only its I2C address matters: SEN66
  stays on bus 1).
- **Speaker:** the board has an ES8311 codec and amplifier driving a real
  speaker (not a buzzer; PrintSphere plays WAV files on the same board).
  Nicer notification sounds are possible: lowest priority.
- **Network sniffing (owner asked 09-12-2026):** rules for any new code: the
  Bambu login and MQTT must use TLS with server certificate verification
  (ESP-IDF certificate bundle), never plain HTTP or `skip_cert_common_name`.
  Known exposures to state honestly: the web panel is plain HTTP, so
  passwords typed into it (WiFi, MQTT, Tapo, Bambu) cross the LAN unencrypted
  once, and the setup access point is open; KLAP sends only hashes, but a
  sniffer could try an offline dictionary attack on a weak Tapo password;
  MQTT to Home Assistant is plain unless the broker URI is mqtts://. The
  owner's LAN is WPA2-protected and trusted, so accepted for now. **The owner
  thinks encrypting the panel is sensible; keep it in mind.** Drawbacks to
  explain when it comes up: a self-signed certificate makes every browser
  show a security warning (or a home-made CA has to be installed on each
  device); a TLS server connection costs tens of KB of RAM per connection
  (more feasible after the PSRAM display change); pages load a little
  slower; the first-setup access point portal has to stay plain HTTP.
  Cheaper partial fix: once Improv-over-USB setup exists, the WiFi password
  never crosses the network at all.
  **Decision (09-12-2026): the owner accepts the browser warning, so HTTPS
  with a self-signed certificate is planned** (after the device tests; check
  free internal heap first). Shape: generate the key and certificate on the
  device on first boot and keep them in NVS so the certificate never changes
  (a changing certificate would re-trigger warnings and train him to click
  through); serve the panel with `esp_https_server`; redirect plain HTTP to
  HTTPS on the home network; the setup access point stays plain HTTP.
  Explained to him: with a self-signed certificate the traffic IS encrypted,
  so passive sniffing on the LAN is defeated, but the browser cannot verify
  it is talking to the real device, so an active attacker on the LAN could
  impersonate it if he clicks through a warning for a different certificate.
  Keeping the certificate stable is what makes a new warning meaningful.
- **Chimes:** printer-event melodies (as PrintSphere) are low priority, only
  for events we can actually detect, each switchable in the web panel later.
- **TE-pin tear avoidance:** agreed as sensible (not a memory saver); after
  the device tests.
- **Credentials: invariant.** The owner accepts the Bambu password being
  stored on the device, on one condition: **no code may send any credential
  anywhere except its own service** (Bambu password only to
  `api.bambulab.com` over HTTPS; Tapo password never leaves the device at all,
  KLAP sends hashes; WiFi password only to the access point). Keep it that way
  and say so in reviews. PrintSphere itself only contacts Bambu domains and
  GitHub (for its OTA URL), checked 09-12-2026.
- **No web panel PIN** (owner, 09-12-2026): too much complexity for a home
  network. Note for honesty: the panel does have write actions (settings,
  OTA upload), so this relies on a trusted LAN.
- **Wanted: WiFi setup over USB** from a web installer page, like
  PrintSphere. It uses the standard "Improv Wi-Fi" serial protocol
  (`main/src/serial_provisioner.cpp` there), which ESP Web Tools installers
  speak. Plan: Improv over USB Serial/JTAG, keep the AP portal as fallback.
- **Later, if flash allows:** custom WAV notification sounds.
- **Credentials at rest:** owner asked about encrypting stored passwords.
  Advised: NVS encryption on the ESP32-S3 can use an HMAC key burned into an
  eFuse (permanent, one-time), protects only against reading a flash dump;
  without secure boot anyone with USB can flash firmware that decrypts it;
  enabling it wipes existing settings. Owner decided: leave it out. He is
  fine with the password stored (see the invariant above), so storing only
  the token is optional.

- **Alarm banner covering the big number**: owner will tune it once the final
  hardware and a compiled build exist (banner is at `LV_ALIGN_CENTER, 0, -80`,
  ~42 px tall; options noted in the fork.2 changelog).
- **Upstream web panel is Spanish-only**: noted while testing upstream; the
  fork's panel is English. No action.
- **Battery indicator**: stays at the bottom of the ring. When plugged in it
  shows the level icon plus a bolt (charging) or plug (full) instead of the
  percentage (done in fork.3). Not moved to the top.
- **`ui.c` refactor**: owner may decide later. If done, only with the
  simulator, comparing `--shots` screenshots before and after.
- **Won't do (owner doesn't care):** low-value alerts (too cold, too dry),
  regenerating the Spanish README screenshots, the touch-silence false trigger
  when USB is plugged in while ringing.
- **Won't do (not trivial):** keeping the web history across restarts. RAM is
  lost on reboot; NVS writes freeze both cores for ~1 s and a minute-by-minute
  log would wear the flash; a proper fix needs a dedicated flash partition
  with wear levelling. Use Home Assistant if long history is ever needed.
- **Printer status:** the LAN-only route is dropped (owner won't change his
  X2D). The Bambu Cloud route is under evaluation, see above.
- **Later, maybe:** Alexa/Matter. Agreed earlier that it is convoluted for
  this device (Matter on ESP-IDF is a large addition; Alexa local control
  usually needs a bridge such as Home Assistant or Matterbridge).
- **Settings migration from upstream** (test plan "optional"): only matters
  if the board ever ran upstream firmware with saved settings. Steps: flash
  upstream 1.7.3, save a CO2 alarm of 1500/1300 off, flash the fork, check
  the CO2 row shows 1500/1300 unticked; flash upstream back and check its CO2
  settings match what the fork saved.

### Fixed

- fork.3: the settings-POST vs weekly-fan-clean race (`last_fan_clean` is now
  preserved when the POST publishes its copy).

## Handoff: next steps for whoever picks this up (updated 11-12-2026)

**fork.10.2 (11-12-2026, not yet built):** socket fix (16 sockets, web
server max 4), LVGL pinned 9.5.0 (mDNS had pulled 9.6), printer status
request schedule 30 s/1/3/5 min + offline after 20 s unanswered + Refresh,
nozzles L / R, "Fan follows the printer" with off-delay (web only). The
fork.10.1 test: all passed; with printer monitoring ON, 65 KB internal free
at 30 s (TLS session ~30 KB). **Next: fork.11 = screen only:** print page in
three states, printer idle view while printing, jump to the print page at
print start, printer/fan items in the panel. Later: chimes, setup screen +
WPA2 AP + WiFi scan, Improv, web installer, HTTPS, TE sync, display buffer
review, install guide paths. Owner is watching token cost: say what you will
change before coding.

**Where things stand (11-12-2026):** fork.10 was built, flashed and tested
by the owner: all 17 tests passed (boot memory: 88 KB internal free after
the sensor task, 90 KB at 30 s, with printer monitoring OFF at that boot;
WiFi costs 72 KB, display 50, screen 48, web 12). fork.10.1 (`1.7.3-fork.10.1`)
= his notes from that test + mDNS (airring.local), delivered the same day,
not yet built. Still wanted from him: the "30 s after boot" memory line with
printer monitoring ON (TLS session up). Everything is in the README Changelog. Next: the owner builds
(delete `sdkconfig` first: new mbedTLS settings; `git rm main/mic.c
main/mic.h main/fork_features.h`), fix compile errors, then his device test,
then Bambu phase 1b. fork.9.1 was the last version tested on the device.

**fork.10 facts for the next person:**
- Sleep runs entirely in `sensor_task` (`s_sleep_req`, `sleep_enter/leave`);
  the UI only shows the view (`ui_sleep_show`) and calls back.
- `tapo_run()` has a mutex now; `tapo_last()/tapo_busy()` feed the panel.
  The panel's plug worker is an on-demand task in `app_main.c`.
- Bambu: `bambu.c` (ESP-IDF glue: HTTPS sign-in from the web server task,
  MQTT session driven by `bambu_tick()` in a 4 KB task) and `bambu_proto.c`
  (pure parsing, host-tested). Never call esp-mqtt while holding `s_mx`
  (esp-mqtt holds its own lock while dispatching events: deadlock).
  `/api/printer` GET/POST. Settings fields appended: `printer_monitoring`,
  `bambu_region`, `bambu_email`, `bambu_user`, `bambu_serial`; token under
  NVS key `bambu_tok`. No refresh-token handling: when the token expires
  (~90 days) the page says sign in again.
- Host tests: `test/host/fake_bambu.py`, `harness_bambu.c`; `swipe_test`
  has 72 checks.

**How the owner works (keep it):**
- He keeps the repo in a folder on his work laptop
  (`Monitor-SEN66-Fork` under OneDrive, `Documents\Ben's Stuff\Personal`)
  and shares that folder with the chat. That folder holds the extracted
  repo (it IS the source of truth now; the old chat's git history is gone),
  this CLAUDE.md, the latest fork zip, and old zips in
  `_backup_2026-12-09\old-zips`. The previous chat wrote the zip and the
  extracted files straight into that folder through the desktop app's
  folder link; he also downloads the zip from the chat. Either is fine.
- He builds on his PERSONAL Windows PC: repo at `D:\Github_Repos\Monitor-SEN66`
  (his public fork, github.com/orbitinstasis/Monitor-SEN66), ESP-IDF 5.5.6 at
  `C:\Espressif`, "ESP-IDF 5.5 PowerShell", board on COM7. He copies the zip
  contents over the repo, commits from his personal GitHub account (NEVER
  push or use GitHub write tools; read the fork anonymously only; keep it
  away from his work GitHub), then `idf.py build` and
  `idf.py -p COM7 flash monitor`.
- When a build setting changes in `sdkconfig.defaults`, tell him to DELETE
  `sdkconfig` once before building (it is not in git, and an existing one
  does not pick up new defaults). Done for fork.9 (LV_USE_SNAPSHOT) and
  fork.9.1 (LV_USE_CLIB_MALLOC).
- Each fork: version bump, README Changelog entry (date, why, files),
  CLAUDE.md notes, `test/host/run.sh` passing, zip WITHOUT the docx/xlsx
  and without `dependencies.lock`, and a SHORT test table in the chat (not
  Excel). Show mockups before any new screens or web sections. He watches
  token cost: keep batches testable and replies short.

**Checking work in the sandbox (no ESP-IDF there):**
- `test/host/run.sh`: alarm logic, web page (incl. its JavaScript),
  settings, Tapo against a fake plug, fuzzing, ui.c type check.
- The headless simulator needs LVGL **v9.5.0** source: the old chat ran
  `git clone --depth 1 --branch v9.5.0 https://github.com/lvgl/lvgl` into
  /home/claude/lvgl. **If that download fails or is blocked, STOP and ask
  the owner** (owner's instruction, 10-12-2026): do not rebuild LVGL some
  other way, do not start anything from scratch and do not carry on
  without it where renders or the real-LVGL compile are needed. Ask him to
  copy the folder `D:\Github_Repos\Monitor-SEN66\managed_components\lvgl__lvgl`
  (created by his first `idf.py build`) into the shared folder, then use
  that copy. Then `sim/build_headless.sh <lvgl dir>` builds `sen66_sim` (renders:
  `--page N --shots DIR 1`, env `PANEL=1`, `CLOCK=1`, `LARGE=1`,
  `BATTERY=low`, `LIVEBLUR=1`; PANEL/CLOCK captures write `frame_N.bmp`) and
  `swipe_test` (scripted touch, 38 checks, all must say what they expect).
- Compile `main/ui.c` with `-Wall -Wextra -Werror` against real LVGL in
  both LV_USE_SNAPSHOT 0/1 and builtin/clib malloc configs (see fork.9.1).
- LESSON: the simulator uses the C heap, so LVGL memory exhaustion never
  shows there (fork.9 freeze). Think through big LVGL allocations.

**fork.10 contents (agreed 10-12-2026; DONE 11-12-2026, see the README):**
1. Panel opens from a downward drag starting anywhere in the top two
   thirds (start above y = +80 from the centre); auto-closes after 20 s
   untouched; opening it silences a ringing alarm.
2. Panel status adds battery voltage, uptime and last fan-clean date, plus
   a Clean fan button (reuse the web's fan-clean request path).
3. Fan plug in the panel: on open, a BACKGROUND task (never LVGL or the web
   thread) calls `tapo_run(TAPO_STATUS)`; show "Fan plug: checking...",
   then "on"/"off" with a "Turn plug off/on" button, or "no answer" with
   "Check again". Add the planned MUTEX to tapo_run first (web and panel can
   call it at once). The manual button always wins over the printer
   automation until the next print event.
4. Web history: auto-ranging time axis (first data point to now, growing to
   the chosen period), y-axis numbers when units match, hover/tap readout
   of every ticked reading at that time.
5. SLEEP button in the web page and the panel: screen shows only clock and
   date (clock-mode brightness; on battery black after 3 min like clock
   mode); SEN66 measurement stopped (its fan stops), WiFi off, MQTT/Tapo/web
   off, no alarms. Wake only by touch (agreed: no web wake). On wake,
   restart measurement and WiFi; VOC/NOx read 0 for ~45 s.
6. Remove the microphone and noise feature FULLY (owner: "totally useless").
   It is already off at run time (`FEATURE_MICROPHONE 0`): remove `mic.c`
   from the build, the noise page and idle-view noise row, the noise alarm
   rule from the web table, the noise calibration field, noise in history
   checkboxes and MQTT discovery. KEEP `AIR_NOISE` in the `air_metric_t`
   enum and the settings blob layout (alarm_rule[] is sized by
   AIR_METRIC_COUNT and settings fields after it would move: owners would
   lose their settings). `pages_mask` bit 5 stays reserved. The ES8311
   speaker (alarms) stays.
7. Boot memory report: log free internal heap before/after each subsystem
   (display, WiFi, web server, sensor, sound, Bambu) so the owner can see
   what costs what. Last measured: 94 KB free internal at boot (fork.9.1).
8. **Bambu phase 1a** (cloud only, no screen, no fan automation yet):
   web "Printer" section per the approved mockup (design canvas "AirRing
   printer monitoring mockups" in his claude.ai artifacts) minus filament
   %: master "Printer monitoring" switch, sign-in with email + password +
   emailed code (password goes only to api.bambulab.com over HTTPS with
   certificate check, and is NOT stored; store the token), printer list
   and choice, cloud MQTT over TLS, a live status card (state, %, file,
   layer, time left, temps, AMS slots, alerts, connection, last update).
   It must notice a printer switched on later: keep the session with
   reconnect backoff and request status / check online every 1-5 min.
   Put mbedTLS buffers in PSRAM (`CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC=y`,
   needs the sdkconfig delete) and parse the large status JSON in PSRAM.
   PrintSphere (v1.7.9, FNCL licence) is a PROTOCOL REFERENCE only: own C
   implementation. Test against a fake server in test/host (the sandbox
   cannot reach Bambu). Expect on-device fix rounds.
Then: 1b (print page in three states, second idle view while printing,
jump to the print page at print start, idle/offline text, fan follows
the printer with off-delay, countdown only if the print really started),
phase 2 (AMS page, printer selection), phase 3 (six chimes), setup screen
+ WPA2 setup AP + WiFi scan, own web installer, display-memory review.
Dropped: temperature/humidity line on every page, model render, local
mode, camera, PIN.

## Project context: why this device exists (the window fume extraction project)

Written so another assistant can pick up the whole project, not just the
firmware. Everything here is the owner's own setup as he described it on
08-12-2026 and the days before; nothing below has been measured unless it
says so.

**The setup.** Top-floor (4th floor) rented flat in a Regency building in
Hove/Brighton, near the coast, with sash windows. A Bambu Lab X2D printer
prints ABS (among other materials). Fumes are extracted out of the bottom
sash of a window:

- A decoupled "fume hood" adapter on the printer's rear exhaust
  (MakerWorld model 3196522): two openings, one open to the room, one to the
  duct, so the inline fan does not pull on the heated chamber and upset its
  temperature. The only thing creating negative pressure in the chamber is the
  printer's own exhaust fan at 100 %.
- A centrifugal inline fan and 4" duct to the window.
- A printed window slat (heavily modified from MakerWorld model 3526675)
  that sits in the sill with the bottom sash open about 30 mm: four blocks
  joined with TPU gaskets, one thin slot opening that adapts to the 4" duct, a
  slot on top of that opening for a TPU seal (duct in use) or a TPU blast gate
  (duct not in use; both deliberately very tight), and an 8 cm outlet nozzle
  angled about 20° down from its midpoint, press-fitted and superglued. All TPU
  is 90A.

**Advice given and adopted (owner's decisions):**

- Meeting-rail gap (where the raised bottom sash leaves a gap between the
  sashes): soft foam pipe lagging pushed in, not a towel (damp near the sea).
- Slat-to-sill gaps: single-sided closed-cell EPDM/neoprene sponge strip,
  10 x 3 mm, on the printed part (not on the old, possibly lead-painted sill;
  rental deposit), cleaned with isopropyl alcohol. With the TPU side gaskets
  only the top and bottom edges need it. Avoid open-cell PU foam tape.
- Outlet: mostly horizontal with a modest downward angle (the owner chose
  about 20°), not steeply down towards the flat below; must clear the brick
  reveal.
- Insect mesh: the 200 µm nylon filter and a PC fan mesh (about 36 % open)
  were judged too restrictive. Recommended a printed grid: MakerWorld mesh
  customizer "Example 5" settings (grid, 40 %, 0.8 mm high, rectangle) with
  the 0.4 mm nozzle (about 1.8 mm holes, about 64 % open), in PETG or ASA,
  placed where the cross-section is largest. Skipping the mesh is also
  reasonable (fan outflow keeps insects out; the gate closes the duct when
  off).

**Status of the window project (last update from the owner, 08-12-2026):**
printed: TPU duct seal, TPU blast gate, TPU gaskets between the window blocks,
the 8 cm nozzle. Still to do:

1. **Most important: tissue test at the X2D's rear exhaust during an ABS
   print.** In heating mode the X2D has no real intake slot and one forum user
   reported little airflow from the rear fan. If the printer barely pushes air,
   the decoupled hood catches little and fumes leak from the chamber seams,
   whatever the window does.
2. Incense (or tissue strip, or HVAC smoke pen) test around the chamber, hot,
   with fans at print settings: smoke escaping from a seam means a leak there;
   seams that draw smoke in are fine.
3. Finish the two TPU side gaskets that touch the window frame.
4. Buy and fit: foam pipe lagging (meeting rail, including the short vertical
   slots at each end) and the 10 x 3 mm closed-cell sponge strip (top and
   bottom edges of the slat); isopropyl alcohol; cheap joss sticks.
5. Smoke or tissue test at the window with everything running, to check that
   exhaust does not blow back in through the meeting rail.
6. Check the X2D's rear fan housing is fully clipped in at the bottom (a
   known gap).
7. Make sure the duct falls towards the window (condensation, rain).
8. Leave an internal door open while printing (make-up air for the fan).
9. Run the inline fan 10 to 15 minutes after a print before opening the
   printer door (VOCs clear slowly).
10. Optional mesh, as above.

**Why the monitor.** Smell and tissue tests cannot show whether extraction
really works, and cheap PM2.5 sensors miss most printer particles (they are
10-100 nm, below the ~0.3 µm a PM sensor counts), so the VOC index is the
useful signal for ABS (styrene). Bought: a Sensirion SEN66 (PM, RH/T, VOC,
NOx, CO2; The Pi Hut, SKU 106524) with a JST cable, and the Waveshare
ESP32-S3-Touch-AMOLED-1.75 to build the AirRing design (MakerWorld; case
printed in PETG, with a possible USB-C side-port remix). SEN68 (adds
formaldehyde) was considered and rejected on price. The owner is an
electronics engineer and is comfortable soldering. The CO2 sensor's
automatic self-calibration needs the room to see fresh air now and then.

**Firmware decisions.** Kept the AirRing/Monitor-SEN66 firmware (ESP-IDF,
not ESPHome) because its SEN66 driver matches Sensirion's reference and it
keeps the round UI; added the VOC/PM alarms, the repeating alarm, snooze, web
history and now configurable rules. Alexa and Home Assistant are not needed:
a sound alarm on the device and the web panel are enough. Flashing stays
"upload a .bin" (OTA from the panel) or USB; no auto-update server.

**Where things stand (08-12-2026):** parts ordered or arriving, the firmware
fork written and host-tested but never built. The owner will make a GitHub
fork of upstream, put this tree in it, build on his personal machine (this
was done on a work machine) and continue with another Claude account using
this file and the README changelog.

## Round-panel lessons already paid for

- Flush windows must be **aligned to 2 px** or the AMOLED paints green lines
  at the edges (`round_area_cb` in `display.c`).
- **Column offset 6** (`BOARD_LCD_X_GAP`, fork.7.1): with 0, every page sat
  6 px left of centre. Measured by the owner as ~0.5 mm vs ~2 mm margins.
- **Children of a tile must not be clickable** unless they handle taps: a
  press on a clickable child never reaches the tile's PRESSED/CLICKED
  handlers (fork.7.1, short swipes snapping back).
- At boot you must **sweep the full 480×480 GRAM to black**: the panel memory
  is larger than the 466 visible pixels and `set_gap` does not cover every case.
- **Usable radius**: `RING_D` is 380, and the time and network status go
  INSIDE the ring (`LV_ALIGN_CENTER, -146` and `-124`). The ring used to be 322
  precisely because at a larger diameter the arc passed where the status line
  was and the text became unreadable over the colour; putting the chrome inside
  is what lets the arc reach almost to the edge.
- **The free space inside the ring is `RING_INNER_R` = 168**, not 190:
  `RING_D/2` is the outer edge and you have to subtract the arc's 22 px
  thickness. All page coordinates derive from it.
- **Charts are full-bleed and underneath everything**: 430 px wide (wider than
  the ring itself), created BEFORE everything else so they sit at the back.
  The line passes behind the arc's arms and is clipped by the glass, which is
  the PowerDot effect. Careful: crossing through the centre it covers the
  number; it has to be a lower band (y≈+100), tested.
- **That lower band eats any text inside it.** With 90 px of height centred
  at +100, the chart covers +55 to +145. Two pages have text there: gases (the
  "100 = typical air" notice, at +118) and particulates (the PM1.0/PM4.0/PM10
  figures, from +57 to +97). On both the curve struck them through edge to
  edge. Fix: an opaque background in the screen colour behind the text, which
  is what the ring already does on CO2; the line passes behind and peeks
  through the gaps. Before putting a chart on a page, check what lives between
  +55 and +145.
- **The two kinds of ring are not the same thing.** The summary one is a
  traffic light painted fully, with an indicator as thick as the track; the
  measurement ones have an indicator 8 px thinner, because at the same
  thickness a small value draws a loose blob that looks like a render bug.
- `lv_chart` works with integers. For metrics with decimals (temperature, PM)
  you must **scale ×10** before adding them or the curve comes out stepped
  (`chart_refresh`).

## Workflow

Iterate on the UI in the simulator, not by flashing:

```bash
cd sim && cmake --build build -j && ./build/sen66_sim --scenario bad
./build/sen66_sim --shots /tmp/caps 5   # captures to review without eyes
```

The simulator needs `idf.py build` to have been run once first, so the
component manager places LVGL in `managed_components/`.

Firmware:

```bash
source ~/esp/esp-idf/export.sh && idf.py build
idf.py -p /dev/cu.usbmodem1101 flash monitor
```

After the first USB flash, later builds can be installed by uploading
`build/monitor_sen66.bin` in the web panel (OTA).

### Publishing to the web installer (upstream only)

Upstream's `flash.html` on GitHub Pages is what installs the firmware for
people who do not compile. **There is no CI**: the repo has no
`.github/workflows`, so nothing publishes itself. Everything lives on the
`gh-pages` branch and is pushed by hand:

1. Merge to `main` and **bump `APP_VERSION` in `main/version.h`**. The
   installer serves whatever version `firmware/manifest.json` says; if it is
   not touched, the site offers different bytes under the same number.
2. **The installer binary is NOT the OTA binary.** The manifest declares a
   single part at `"offset": 0`, i.e. a merged image (bootloader + partition
   table + app). `build/monitor_sen66.bin` is the app only: published at
   offset 0 it gives a device that does not boot. You need `idf.py merge-bin`.
3. Commit on `gh-pages`: the new `.bin` in `firmware/` and `manifest.json`
   with `version` and `path` updated.
4. **The screenshots in `img/` also go stale.** They are the UI pages, and
   `index.html` states by hand how many there are ("Five pages", "nine
   quantities"). Regenerate them with the simulator, which produces them at
   the panel's size:

   ```bash
   ./build/sen66_sim --page N --warp 1 --offset 900 --scenario good --shots DIR 1
   ```

   Without `--page` and with 4 captures, the third already lands on the idle
   view.

## Already verified on hardware (20-08-2026, upstream)

First real boot: display, touch, RTC and SEN66 (serial 0123456789ABCDEF,
firmware 4.1) working on GPIO17/18. What was learned:

- **The LVGL buffer cannot be a fixed number of rows.** On this board the
  largest contiguous internal DMA block is **144 KB**, not Hamlet's ~192 KB,
  so the inherited 185 rows do not fit and `lvgl_port_add_disp()` fails in a
  bootloop. `display.c` now computes it at runtime, reserving 56 KB for the
  rest of the system. Do not hard-code it again.
- **Watch the free internal heap that `app_main` prints at the end.** With
  the buffer at maximum, 26 KB remained, very tight for WiFi station mode +
  MQTT + OTA. With 96 rows, 42 KB remain. If something has to be cut, cut it
  from the display: 96 and 114 rows flush in the same 5 chunks per frame.
- **The header silkscreen beats the documentation.** See `board.h`.
- **Recover the I2C bus before opening it** (`bus_recover()` in `sen66.c`).
  An ESP32 reset in mid-transaction leaves the SEN66 holding SDA low and the
  sensor shows as "not detected" until the next power cycle. It happens on
  every `idf.py flash`. Manual SCL pulses + STOP.
- **An optimistic log is not a check.** Twice in the same session: `net.c`
  announced "portal open" with the radio off and `webcfg.c` announced
  192.168.4.1 while on the home network. Log what has been verified, not what
  was intended.

## Decisions made

- **The web panel has no password, on purpose.** Trusted home network, and in
  return OTA updates are trivial. Noted in the README so it is a decision and
  not an oversight.
- **The fan is NOT cycled on battery.** It would be the biggest saving, but
  stopped, nothing is measured (see the comment in `app_main.c`). Measured
  runtime with everything running: ~5 h with a 1000 mAh cell.

## Pending (upstream)

1. Wiring photos on the MakerWorld page. The text is already there
   (22-08-2026); a photo of the wired header is missing, which settles the
   doubt that the text does not fully settle.

## Done, for reference

- **Fan clean and touch reading (1.7.3)**, PRs 3 and 4 by sellwanger. `0x5607`
  **requires the sensor stopped** (SEN6x datasheet 1.0, 4.8.23): while
  measuring it returns ACK and does not spin, so up to 1.7.2 neither the
  button nor the weekly clean did anything. It goes through `fan_clean_run()`,
  about 12.5 s without readings. And touch no longer uses
  `lvgl_port_add_touch()`, which aborts on a single failed read: do not go back
  to it without checking whether Espressif removed that `ESP_ERROR_CHECK`.
  **Measured on the board (03-12-2026)**: noise rises from -70 to -59 dBFS for
  10 s, the first reading returns at 14 s and CO2 at 19. VOC and NOx read
  **0 for about 45 s**, and then VOC settled at 37 when it had read 81 before,
  seven minutes later. That is not the 100 of a freshly wiped algorithm, but
  it is unclear whether it is the sensor cooling down or the air: check the
  history.
- **Sound meter (1.4.0)**. The mics go to an **ES7210 at 0x40**, not the
  ES8311. Hand-written driver (the official one uses the old I2C API). Three
  traps, one OTA each: probing with a made-up ID register gives NACK (use
  `i2c_master_probe`); the I2S channel is enabled BEFORE configuring the
  codec; and above all **in full duplex the clocks are generated by the
  TRANSMIT channel**, which `sound.c` only turned on while an alert was
  playing; without MCLK the ES7210 delivers nothing. Now it stays enabled and
  the amplifier is still turned off between alerts.
- **Noise is calibrated with a 112 dB offset** (09-09-2026), measured with a
  phone sound-meter app held against the device and two anchors 10 dB apart:
  ambient 54.6 dB against −57.8 dBFS, music 64.2 against −48.1. That gives
  112.4 and 112.2, i.e. **a constant offset and not a slope**, which is the
  only thing a constant can correct. The factory 120 came from a comparison
  against a Qingping that **is not valid**: 1,983 samples give a correlation of
  0.583, and in the final test the monitor rose 26 dB above its floor while the
  Qingping stayed at its 36 dB despite being alive. **Noise does not even out
  across a room** like CO2 or temperature, so two devices in different places
  cannot be compared. You have to energy-average windows of tens of seconds on
  both sides at once: two instantaneous readings with music gave 95 and 111
  depending on the second chosen.
- **The SEN66 fan adds 0.9 dB to the noise floor** (09-09-2026), i.e. the fan
  alone is about **36 dB SPL**: real but fifteen dB below a normal room. Eight
  45 s windows alternating, looking at the **minimum**: ON −68.0 −68.0 −68.4
  −69.1 −69.3 (mean −68.6) against OFF −69.2 −69.6 −69.6 (mean −69.5). All three
  OFF below all five ON and with a quarter of their spread. **This corrects
  the August attempt**, which with short windows gave +5.2 dB and then −5.6 dB
  (impossible) and was closed as "not measurable": the method failed, not the
  fan. Recipes that unlocked it: 45 s windows, the minimum or 5th percentile as
  the statistic, and **alternating A/B/A/B instead of measuring A once and B
  once**.
- **The published level is instantaneous** (125 ms RMS), not an average,
  **the device floor is at 43 dB** and **there is no A-weighting**: the
  calculation is the raw RMS. Together these explain why it reads 53 dB where a
  home meter reads 37 without either being wrong. The A curve mainly removes
  low frequencies, which is all that remains in a quiet room, so the difference
  is large at the bottom and small with music; that is why at 75 dB it matches
  the Qingping within 2 dB. **It is not possible to tell how much is floor and
  how much is weighting** with the data available: a phone app gives a 28 dB
  minimum where the monitor never goes below 43. In practice: below ~50 dB the
  number is not meaningful. If the low range ever matters, the step is
  A-weighting in `mic.c`.
- **The AirRing case airflow is verified** (22-08-2026), not assumed. The
  SEN66 has two inlets (square opening and membrane) and one outlet (the fan),
  and Sensirion asks for them to be separated from each other and isolated
  from the inside of the device. Both checked by measuring: +0.4 °C against an
  independent thermometer rules out drawing from inside the case, and an
  incense test gives a PM2.5 decay time constant of **9.7 min against 8.7**
  for the reference sensor, which rules out re-breathing its own outlet. Data
  on upstream's DietPi, `/root/prueba-humo-20260822.csv`.
- **NO offset is applied, neither temperature nor CO2, and it is a measured
  decision** (22-08-2026): 22 h of logging against a Qingping Air Monitor 2
  plus an independent thermometer, all three on the same table. The full
  reasoning is in the README, under "About measuring the error", and the raw
  data on upstream's DietPi, `/root/comparacion-20260821.csv`. In short:
  - Against the reference the SEN66 is at **+0.4 °C**, within its own
    tolerance (±0.5 °C). The humidity error we saw was **the Qingping's**
    (+8.9 %), not the SEN66's.
  - The temperature difference **is not constant**: it ranges from +0.20 to
    +1.30 °C depending on the time of day. A fixed offset is right at one time
    and wrong at another.
  - In CO2 the discrepancy is one of **slope, not zero**:
    `SEN66 = 1.20 × Qingping − 138`, crossing at 675 ppm. Below that the SEN66
    reads lower and above it higher.
  - CO2 ASC **is fine**: the 403 ppm of one afternoon looked like a pinned
    zero, but the night curve (403 → 831 at dawn) shows the afternoon really
    was ventilated.
- **Three lessons of method, all paid for in that session**: comparing two
  devices gives the difference and never who is right; you have to measure a
  24 h cycle because a "constant" difference is often only constant during the
  day; and you have to check at several concentrations, because a single
  stretch turns a slope difference into a false zero error.
- **CO2 alarm and forced recalibration** came to the web panel in 1.2.0. The
  recalibration does not run in the server thread: the command requires
  measurement stopped, so the panel queues it and `sensor_task` runs it. Two
  details from Sensirion's documentation that cannot be inferred from the code:
  the returned correction carries a **0x8000 offset**, and you must wait
  **600 ms between stopping and recalibrating**.
- **The recalibration path is not tested on hardware**: triggering it writes
  to the sensor's EEPROM and only makes sense outdoors at 420 ppm. Validation,
  queuing and rejection of impossible references are tested.
- **Never edit the mqttthing accessories from the Homebridge form**: it wipes
  the whole `topics` block, because it cannot represent the `apply` functions.
  It happened, and left all four accessories reading nothing. See
  `docs/HOMEBRIDGE.md`.
- **The level sent over MQTT is an English token** (`good`...`bad`), not the
  translated string. Changing it broke the Homebridge mapping and the README
  was left describing the old behaviour.
