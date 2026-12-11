# AirRing: Monitor SEN66

**Printable case on MakerWorld: [AirRing](https://makerworld.com/en/models/3199590-airring-air-quality-monitor-mqtt)**

Air quality monitor for the **Waveshare ESP32-S3-Touch-AMOLED-1.75**
(466×466 round) with a **Sensirion SEN66**, a standalone display and
**Home Assistant** auto-discovery over MQTT.

Inspired by Scoolt96's [PowerDot Air](https://makerworld.com/es/models/3029930-powerdot-air-home-assistant-air-sensor),
which does the same on the Waveshare 1.46" LCD. Its
[firmware is closed](https://github.com/Scoolt96/PowerDot-fw) (the repo only
publishes the `.bin` files), so this is a new implementation from scratch,
adapted to the round AMOLED: CO5300 driver over QSPI, CST9217 touch, an RTC
for the history and a desktop simulator for iterating on the screen.

<p align="center">
  <img src="docs/img/pagina_0.png" width="300" alt="Summary screen">
</p>

## About this fork

This is a personal fork of
[socquique/Monitor-SEN66](https://github.com/socquique/Monitor-SEN66). Changes
from upstream:

- **English throughout**: display default, web panel, sensor status messages,
  Home Assistant entity names, code comments, serial logs and these docs. The
  display can still be switched to Spanish or German in the web panel.
- **Default time zone is the United Kingdom** (`GMT0BST,M3.5.0/1,M10.5.0`).
- **A repeating alarm you can silence**: alerts beep on and off (0.5 s / 0.5 s)
  and silence themselves after 30 s, or earlier from the web panel or by
  touching the screen, which shows an "ALARM - tap to silence" banner. A
  **snooze** box in the web panel (default 60 minutes) keeps all alerts quiet
  while you print on purpose. Timings are constants in `main/alarm_config.h`.
- **VOC and PM2.5 sound alerts**, alongside the original CO₂ alert, using the
  same speaker and volume (see [Sound alerts](#sound-alerts)):
  - VOC above a threshold, with hysteresis (default: alert at 250, re-arm at 150).
  - **VOC jump**: alert when the VOC index rises by a set number of points
    within a few minutes (default: 100 points in 10 minutes). This catches a
    leak, such as 3D printer fumes, before the absolute level gets high.
  - PM2.5 above a threshold, with hysteresis (default: alert at 35, re-arm at 25 µg/m³).
- **History chart and CSV export in the web panel**: pick a metric and a
  period (1 to 24 hours), and download the data as CSV (`/api/history`).

The alarm decision logic lives in `main/alarm.c`, which has no ESP-IDF
dependencies and is unit-tested on a PC. The full list of changes, the reasons
for them and the files touched are in the [Changelog](#changelog) at the end.

## What it does

- Measures **nine quantities** with a single sensor: CO₂, PM1.0 / PM2.5 /
  PM4.0 / PM10, VOC index, NOx index, temperature and humidity. (Upstream's
  tenth, noise from the board's microphones, was removed in fork.10.)
- **Five pages** on a round AMOLED screen, plus an idle view that shows
  everything at a glance.
- **Appears in Home Assistant automatically** via MQTT discovery, and also
  works with **HomeKit** through Homebridge ([guide](docs/HOMEBRIDGE.md)).
- **All local**: no cloud, no account, no telemetry. It keeps working when the
  network is down; the screen is standalone.
- **Web panel** for configuration, history and **updates over WiFi** (OTA).
- **Sound alerts** for CO₂, VOC and PM2.5, with hysteresis.
- Runs **on battery**, with a power-saving profile that kicks in when
  unplugged (~6 h measured with a 1000 mAh cell).
- The display speaks **English, Spanish and German**.

| Summary | CO₂ | Particulates |
|---|---|---|
| ![](docs/img/pagina_0.png) | ![](docs/img/pagina_1.png) | ![](docs/img/pagina_2.png) |
| **Gases** | **Climate** | **Idle** |
| ![](docs/img/pagina_3.png) | ![](docs/img/pagina_4.png) | ![](docs/img/reposo.png) |

*(screenshots from the included simulator, which runs the same UI as the
firmware; they show the Spanish text of the original)*

## Parts

| Part | Notes |
|---|---|
| Waveshare ESP32-S3-Touch-AMOLED-1.75 | SKU 31261 (the -B and -G variants also work). [Waveshare shop](https://www.waveshare.com/esp32-s3-touch-amoled-1.75.htm) |
| Sensirion SEN66 | 3.3 V ±5 %, I2C, JST GH 6-pin connector. From distributors ([Mouser](https://www.mouser.co.uk/c/?q=SEN66), [DigiKey](https://www.digikey.co.uk/en/products/result?keywords=SEN66), The Pi Hut); the bare sensor may ship without a cable |
| 4 wires to the 8-pin header | 3V3, GND, SDA, SCL |
| 3 M2×6 screws | Hold the board to the bezel ring |
| [AirRing case](https://makerworld.com/en/models/3199590-airring-air-quality-monitor-mqtt) | Printable, 0.24 mm layers, 2 walls, 15% infill. PLA or PETG; avoid ABS/ASA, which off-gas the VOCs you are trying to measure |
| USB-C cable | power and flashing (a data cable, not charge-only) |

## Wiring: read before connecting

**The SEN66 answers at I2C address `0x6B`, which is exactly the same as the
QMI8658 IMU soldered on the board.** They cannot share a bus. That is why the
sensor goes on a **second I2C bus** (port 1) on GPIOs from the expansion
header, at 100 kHz (the SEN66's maximum), while the on-board bus (touch, PMU,
RTC, IMU, audio) stays at 400 kHz. Bonus: the sensor does not compete with the
touch panel.

**The full diagram is in [docs/CABLEADO.md](docs/CABLEADO.md).** Summary:

Wire by the **silkscreen label** on the header, not by pin number:

| SEN66 | Wire (Sensirion cable) | → | Board label |
|---|---|---|---|
| 1 VDD | red | → | **3V3** (not VBUS, which is 5 V!) |
| 2 GND | black | → | **GND** |
| 3 SDA | green | → | **IO17** |
| 4 SCL | yellow | → | **IO18** |

The blue and violet wires (sensor pins 5 and 6) are not connected. Third-party
cables may use different colours: go by pin position against the SEN6x
datasheet. Careful: the real header order is `IO18 IO17 IO16 RXD TXD 3V3 GND VBUS`
and does **not** match the 1..8 numbering in the
[official hardware reference](https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.75/blob/main/HARDWARE_REFERENCE.md).

If it is wired differently there is no need to guess: at boot, if the sensor
does not answer on those pins, the firmware **sweeps the candidate pairs** on
the header and reports which one works on the console:

```
W (1234) sen66: no answer at SDA=17 SCL=18, sweeping header
I (1500) sen66: product: 'SEN66'
W (1500) sen66: found at SDA=16 SCL=17 (not the ones in board.h); set those values in BOARD_SEN66_PIN_*
```

Put the working pair in `board.h`, rebuild, done. The check does not stop at
the address ACK: it reads the product name and requires it to start with
`SEN6`, so it cannot be confused with another chip.

The SEN66 has a fan and **Sensirion warns of peaks up to 350 mA**. Waveshare
does not specify how much current the header's 3V3 can supply; in practice the
AXP2101's buck has plenty, but power the board from a USB-C charger of 1 A or
more, not a hub port. If you see brownout reboots, CRC errors or `fan_error`,
that is the cause, and the fix is a separate 3.3 V supply for the sensor with
a common GND. On battery the runtime is hours, not days.

## Building and flashing

Requires **ESP-IDF 5.3 or later** (tested with 5.5.2).

```bash
source ~/esp/esp-idf/export.sh
idf.py set-target esp32s3
idf.py build
idf.py -p /dev/cu.usbmodem1101 flash monitor
```

On Windows, use the ESP-IDF command prompt and a port such as `COM3`.

The component manager downloads LVGL 9, `esp_lvgl_port`, `esp_lcd_co5300`
and `esp_lcd_touch_cst9217` automatically.

The partition table has **two 4 MB app slots**, so OTA updates from the
browser work from the first flash: after one USB flash, later builds can be
installed by uploading `build/monitor_sen66.bin` in the web panel.

## First boot

1. With no network configured, the device opens an open access point called
   **`SEN66-XXXXXX`** (the screen shows it).
2. Connect to it and open **http://192.168.4.1**.
3. Fill in WiFi and, optionally, the MQTT broker (`mqtt://192.168.1.10:1883`),
   then save. The device restarts and connects.
4. From then on the web panel is at the IP address shown on the screen.

If the WiFi password changes and fails 8 times in a row, the portal reopens
by itself without losing the configuration: no reflashing needed.

## Sound alerts

All alerts use the board's speaker and share one volume setting. They are set
up in the web panel's **Sound alert** section: a table with one row per
reading, each with an **On** checkbox, an **Alert at** level and a **Re-arm
at** level, and a **?** button (hover or tap) with a suggested value and the
reasoning behind it.

| Reading | Default | On by default | Basis of the suggestion |
|---|---|---|---|
| CO₂ | 1200 / 1000 ppm | yes | 1000-1500 ppm is where ventilation guidance says to air the room (upstream default) |
| PM2.5 | 35 / 25 µg/m³ | yes | US EPA 24-hour standard (WHO 2021 daily guideline: 15) |
| VOC index | 250 / 150 | yes | Top of this firmware's "moderate" band; 100 is the room's normal |
| PM1.0 | 35 / 25 µg/m³ | no | Follows PM2.5 closely on this sensor |
| PM4.0 | 50 / 40 µg/m³ | no | Between PM2.5 and PM10 |
| PM10 | 50 / 40 µg/m³ | no | UK daily PM10 objective (WHO 2021: 45) |
| NOx index | 150 / 100 | no | "Poor" band here; not a main 3D printing emission |
| Temperature | 28 / 27 °C | no | Comfort, not pollution |
| Humidity | 70 / 65 % | no | Long periods above ~70 % encourage mould |

Plus a **VOC jump** alert (on by default): it triggers when the VOC index
rises a set number of points above its lowest value in a time window (default
100 points within 10 minutes) and re-arms quietly when the rise falls below
half that.

Alerts are on **rising** values only: there is no "too cold" or "too dry"
alert. The defaults and accepted ranges live in one table, `k_limits` in
[`main/alarm.c`](main/alarm.c); the panel reads them from
`GET /api/settings` so its help text cannot drift from the firmware.

When any alert triggers, the **alarm rings**: by default a beep of 0.5 s,
0.5 s of silence, repeated. It stops when:

- you press **Silence alarm** in the web panel's Alarm card, or **touch the
  screen** (a red banner shows while it rings, naming what set it off, e.g.
  "CO2 high: 1250 ppm" or "VOC jump: 312", with "+1" if another rule is also
  active; the screen wakes up if it was dimmed);
- the **auto-silence** time passes (default 30 s), so it never rings
  indefinitely when nobody is home;
- every threshold alarm is back to normal (then the falling "all clear" tone
  plays).

A silenced alarm only rings again after the reading has gone back to normal
and crossed the threshold again. The VOC jump alert re-arms quietly when the
rise settles, with no "all clear" tone, because the air may still be bad.

**Quiet after silencing** (fork.6): one smoke event trips several rules in a
row (VOC jump, VOC, CO₂, PM2.5), and each used to start a new ring. Now,
after you silence the alarm, every alert stays quiet for a set time (setting
"After silencing, stay quiet for", default 15 minutes, 0 = off). Alerts are
still logged and the screen keeps its colours; the "all clear" tone still
plays during the quiet period. Cancel snooze ends it early.

**Snooze**: the Alarm card has a minutes box and Snooze / Cancel snooze
buttons. While snoozed, alerts are still detected and logged but do not ring,
and no "all clear" tone plays. The snooze lives in RAM and is forgotten on
restart. **Test alarm** plays the real alarm so you can hear it and try
silencing it.

**Alarm sound** (same section of the panel): beep length and gap
(50-5000 ms), tone (200-4000 Hz), auto-silence time (5-600 s) and the
default of the snooze box (1-1440 min). The defaults and limits are in
[`main/alarm_config.h`](main/alarm_config.h). The default pattern avoids the
three-beeps-and-pause "temporal-3" cadence of smoke and CO alarms, so it is
not mistaken for one; if you change it, keep it that way.

API: `POST /api/silence`, `POST /api/snooze?min=N` (0 cancels; without
`min`, the saved default), `POST /api/beep?alarm=1` (test); `GET
/api/state` reports `ringing`, `snooze_s`, `quiet_s` and, while ringing,
`alarm_reason`. In `GET/POST /api/settings`
and the backup, each rule is `rule_<key>_en`, `rule_<key>_on`,
`rule_<key>_off` with `<key>` one of `pm1 pm25 pm4 pm10 humidity temperature
voc nox co2`; the rest are `alarm_voc_rise_en`, `alarm_voc_rise`,
`alarm_voc_rise_min`, `alarm_beep_on_ms`, `alarm_beep_off_ms`,
`alarm_beep_hz`, `alarm_ring_s`, `alarm_snooze_min`, `alarm_quiet_min`,
`alarm_volume`. Backups
from upstream (`alarm_enabled`, `alarm_co2_ppm`, `alarm_clear_ppm`) still
restore into the CO₂ rule.

The two numbers of each rule are different on purpose: the gap (hysteresis)
stops it beeping on and off when a value hovers near the limit. If you save a
re-arm level at or above the alert level, the device lowers it (by the
default gap for that reading) and says so in the log.

Notes:
- **The VOC index is relative.** Sensirion's algorithm learns the room's
  normal air and places it at 100. That is why the jump alert is useful: it
  responds to change, not to an absolute number. The index reads 0 for about
  45 s after power-on or a fan clean; the alerts ignore those readings (the
  NOx index does the same and is treated the same way).
- **PM2.5 is a mass measurement** and misses most of the ultrafine particles
  a 3D printer gives off, so for printer fumes treat it as a backup to the
  VOC alerts.

## Fan smart plug (TP-Link Tapo)

The web panel can switch a TP-Link Tapo smart plug, intended for the inline
fan that extracts the 3D printer's fumes. The **Fan plug** card has **Fan
on**, **Fan off** and **Check**; it shows the state the plug reports back.
Nothing switches the plug automatically.

Set-up, in the settings form under "Fan smart plug (TP-Link Tapo)": the
plug's IP address (give it a fixed one in your router), and your TP-Link
account email (case-sensitive, exactly as in the app) and password. In the
Tapo app, turn on **Me > Tapo Lab > Third-Party Compatibility**.

How it works and its limits: the device talks to the plug directly on your
network using **KLAP**, TP-Link's local protocol as implemented by the
open-source python-kasa library. TP-Link does not document it. Newer firmware
on some Tapo models (seen on the P110 from firmware 1.4.0, late 2025) uses a
newer protocol, TPAP, which this firmware does not speak; the panel then says
the plug refused the handshake. To check your plug from a PC first:
`pip install python-kasa` and
`kasa --host PLUG_IP --username EMAIL --password PASSWORD state`. The
password is stored on the device in plain text, like the WiFi password, and is
only included in backups made "with passwords".

API: `POST /api/tapo?do=on|off|status` returns `{"ok":..,"on":..,"msg":".."}`.

## Printer monitoring (Bambu Lab cloud, fork.10)

Off by default. In the web panel, **Printer: settings**: tick **Printer
monitoring**, choose the region, **Save and restart**. Then sign in: email and
password, **Send code**, type the code Bambu emails (or your authenticator
code) and **Sign in**. The password goes only to Bambu over HTTPS and is not
stored; the device keeps the access token. Choose the printer if you have
more than one. **Printer: right now** then shows the live status. Status
only: the monitor never sends the printer a command. Turning the master
switch off closes every connection to Bambu.

## airring.local

From fork.10.1 the web panel is also at **http://airring.local** (mDNS),
and the router lists the device as "airring". Windows 10/11, macOS, iOS and
Linux resolve `.local` names; some Android versions do not (use the IP).

## Sleep

**Sleep** (web Maintenance card or the swipe-down panel) shows only the clock
and the date and switches off the sensor, WiFi, the web page, Home Assistant
and the printer connection; there are no alarms. Touch the screen to wake it.

## History in the web panel

The **History** card shows a chart of any metric over the last 1 to 24 hours,
refreshed every minute, and a **Download CSV** button. The device keeps one
averaged point per minute for the last 24 hours, in RAM, so the history is
lost on restart. For longer history use Home Assistant (below).

The CSV comes from `GET /api/history?span=<minutes>` (5 to 1440; add
`&download=1` for a file download). Columns: local time, Unix epoch, then one
column per metric (`pm1, pm25, pm4, pm10, humidity, temperature, voc, nox,
co2`). Minutes with no data are skipped.

## Home Assistant

You need an MQTT broker: how to set one up and how to check that the device
is publishing is in **[docs/MQTT.md](docs/MQTT.md)**. With that done:

1. In HA, Settings > Devices & services > **Add integration > MQTT**,
   pointing at the broker with its username and password.
2. That's it. **No YAML needed.**

On connect, the firmware publishes retained discovery messages to
`homeassistant/sensor/sen66-xxxxxx/<key>/config` and HA creates **one device
with 11 entities**: the nine from the sensor, the overall air quality level
and the WiFi signal as a diagnostic.

Upstream also published a **noise** entity; this fork removed the sound meter
(fork.10), so it is not sent.

**With a battery connected, 4 more appear**, also as diagnostics: charge in %,
cell voltage in mV, and two binary sensors for *charging* and *USB power*. If
there is no cell they are **not published**, so Home Assistant does not end
up with four entities that never say anything. This is detected when
connecting to the broker, so if you add the battery later, restart the device.

- State: `sen66-xxxxxx/state`, one JSON every 10 s.
- Availability: `sen66-xxxxxx/status` with a *last will*, so if the device
  dies HA marks it unavailable instead of leaving frozen values.

Device classes are set (`carbon_dioxide`, `pm25`, `pm10`, `temperature`,
`humidity`...) so charts and units come out right. The VOC/NOx indices have no
class because HA has none for them: they get an icon instead.

The level entity shows the identifier as-is (`good`, `fair`, `moderate`,
`poor`, `bad`), because that is what travels over MQTT, untranslated, so that
automations do not break when the display language changes. For nicer text on
a dashboard, use a template in `configuration.yaml`:

```yaml
template:
  - sensor:
      - name: "Air quality (text)"
        state: >
          {{ {'good':'Good','fair':'Fair','moderate':'Moderate',
              'poor':'Poor','bad':'Very poor'}.get(
              states('sensor.monitor_sen66_air_quality'), 'Unknown') }}
```

The entity ID depends on the device and entity names; check yours in HA.

For automations, use the numbers or the identifier, not display text:

```yaml
trigger:
  - platform: numeric_state
    entity_id: sensor.monitor_sen66_co2
    above: 1200
```

### History in Home Assistant

An easy misunderstanding here. HA stores **two different things**:

- **Long-term statistics**: one row per hour with minimum, maximum and mean.
  **They are never purged.** They appear for every metric automatically
  because the firmware publishes `state_class: measurement`. You get
  month-long trends without doing anything.
- **Detail**, each sample as it arrived. That does expire, after **10 days**
  by default.

So increasing retention only helps if you want to zoom into a specific day
long ago, not to see the long-term trend.

If you still want it longer, in `configuration.yaml`:

```yaml
recorder:
  purge_keep_days: 30
  commit_interval: 30
  exclude:
    entities:
      - sensor.monitor_sen66_wifi
```

The device publishes every 10 s and its metrics almost always change, so it
alone is about **15,000 rows a day** (measured). With 30 days the database
stays around 80 MB. The WiFi signal is excluded because it is ~1,700 rows a
day of a diagnostic nobody looks at historically; it is still visible live,
just not stored.

## HomeKit (without Home Assistant)

If you want Apple's **Home** app and Siri instead of HA, use Homebridge and
`homebridge-mqttthing`: same broker ([docs/MQTT.md](docs/MQTT.md)), different
listener. Ready-to-paste accessories and the setup pitfalls are in
**[docs/HOMEBRIDGE.md](docs/HOMEBRIDGE.md)**.

In that case leave the **discovery prefix empty** in the device's panel:
only HA understands auto-discovery.

## Languages

The display speaks **English, Spanish and German**, chosen in the web panel
(English by default in this fork).

LVGL's Montserrat fonts only include ASCII, so German needs `ÄÖÜäöüß`.
Instead of regenerating all five fonts, there is a **fallback font** with
just those seven glyphs (`main/fonts/`, ~37 KB in total) chained via
`lv_font_t.fallback`. LVGL's Montserrat fonts are `const` and live in flash,
so the UI uses **RAM copies** of ~30 bytes with the `fallback` field filled in
(`main/fonts/fonts.c`).

Spanish is written **without accents** on purpose: "Particulas", "ug/m3".

The value sent over MQTT is **not translated**: it is a stable English
identifier (`good`, `fair`, `moderate`, `poor`, `bad`). If it changed with
the display language, it would break Home Assistant automations.

## The screen

Six pages, **swiped by finger, no automatic rotation**. After
`screen_timeout_s` without a touch, the screen dims and shows an **idle view
with all the quantities** at once; touching returns exactly to the page you
were on.

| Page | Content |
|---|---|
| Summary | Traffic-light ring with the worst pollutant and which metric is driving it |
| CO₂ | Big value, 400–2400 ppm ring and a chart of the last hour |
| Particulates | PM2.5 large with a ring; PM1.0 / PM4.0 / PM10 below; all four curves behind, tap a value to bring its curve forward (fork.9) |
| Gases | VOC and NOx indices in two rings |
| Climate | Temperature and humidity, with both curves overlaid on their own scales |

On AMOLED black is a pixel turned off, so the black background costs nothing
and dimming on inactivity really saves power.

**Swipe-down panel** (fork.8/9): drag down from the top part of any page; the
panel follows your finger and opens if you let go past about 60 px. Drag it
up to close. It holds brightness and clock brightness sliders, Units, Text
size (large text restarts the device, so it needs a second tap) and Snooze,
a status summary, About and Restart (two taps).

**Clock mode** (fork.9): tap the clock at the top of any page. Big time, the
full date, temperature and humidity large, CO2 / PM2.5 / VOC smaller. Tap
anywhere to go back. On mains it never dims: it stays at the clock
brightness set in the panel or the web page. On battery it shows a small
battery level and goes black after 3 minutes without a touch; a touch brings
the clock back. It can also be the start-up
view (web panel, Display, "Show at start-up").

**Power indicator**: at the bottom of the ring, just below the charts. On
battery: a battery symbol showing the level, and the percentage. Plugged in:
the battery symbol followed by a lightning bolt while charging, or a plug
when full, instead of the percentage. No battery fitted: just a plug. The web
panel shows the power state (with the percentage) in its header and in a
**Power** row of the "Right now" table. It is at the bottom rather than top
right because the corners of a round panel are not visible and the top of the
ring holds the clock and network status.

### Thresholds

Five levels: **GOOD / FAIR / MODERATE / POOR / VERY POOR**.

| Metric | Boundaries |
|---|---|
| CO₂ (ppm) | 800 · 1000 · 1400 · 2000 |
| PM1.0 and PM2.5 (µg/m³) | 10 · 20 · 25 · 50 |
| PM4.0 and PM10 (µg/m³) | 20 · 40 · 50 · 100 |
| VOC index | 150 · 250 · 400 · 450 |
| NOx index | 20 · 150 · 300 · 400 |

Temperature and humidity are not pollution: they are classified by distance
from the comfort range (19–25 °C, 40–60 %RH) and **do not count towards the
overall traffic light**.

The thresholds live in one place, the `k_bands` table in
[`main/air.c`](main/air.c). The sound alert thresholds are separate settings
in the web panel.

## Desktop simulator

Compiles **the same UI and logic** as the firmware against SDL2, with
synthetic data (CO₂ rises, someone airs the room every 15 min, now and then
there is cooking). Iterating on the screen here is much faster than flashing.

```bash
brew install sdl2                      # once (or your OS's SDL2 package)
idf.py build                           # once, so LVGL gets downloaded
cd sim && cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j
./build/sen66_sim
```

Useful options:

```bash
./build/sen66_sim --lang en            # in English
./build/sen66_sim --page 2             # open on a specific page
./build/sen66_sim --scenario bad       # bad air
./build/sen66_sim --warp 60            # time runs 60x
./build/sen66_sim --offset 2400        # move the cycle phase forward
./build/sen66_sim --shots /tmp/caps 5  # 5 BMP captures and exit
```

## Settings (web panel)

Network and MQTT, name in HA, language, time zone and NTP, normal and dimmed
brightness, time until dimming, visible pages, chart time window, temperature
correction, altitude, CO₂ automatic self-calibration, and
the **sound alerts** (a rule per reading, the VOC jump, the volume and the
alarm sound; see [Sound alerts](#sound-alerts)), and the fan smart plug (see
[Fan smart plug](#fan-smart-plug-tp-link-tapo)).

On save, **the device restarts**: it is the clean way to apply network,
MQTT, pages and the sensor's own settings all at once, with nothing
half-applied. Brightness is applied instantly.

There are also buttons to **clean the sensor fan**, **test the speaker**,
**restart**, and **upload a `.bin`** to update over OTA. The fan clean also
runs **automatically once a week**, as Sensirion recommends; the date of the
last one is stored in NVS so restarting does not reset the count.

Settings can be **backed up** to a JSON file (optionally including passwords)
and restored from it.

### Recalibrating CO₂

Under Maintenance there is a button to force a CO₂ calibration against a
known reference. **It only makes sense with a real reference**: outdoor air
is about 420 ppm, so take the device outside, away from people, let it
measure for five minutes and recalibrate to 420. A made-up number ruins the
measurement instead of fixing it, **and it is stored in the sensor's
EEPROM**.

It is not usually needed: automatic self-calibration is enabled and adjusts
by itself if the device sees fresh air now and then.

Internally, the panel only *requests* the recalibration; the sensor task runs
it, because the command requires measurement stopped, and doing the
stop/start from the server thread would clash with the once-a-second reading.
The VOC learning is saved before stopping and restored after, so a
recalibration does not throw away days of learning. The result (the
correction applied, in ppm) appears in the panel.

### About the panel's security

**The web panel has no password, on purpose.** Anyone on your local network
can change the settings, restart it and **upload firmware via `/api/ota`**.
For a home device on a trusted network that is a reasonable compromise, and
it makes updating trivial, but be aware of it: if your WiFi has guests or
untrustworthy devices, this is an open door. Never expose it to the internet.

## Setting up the sensor

- **The VOC and NOx indices need time.** They are adaptive indices: the
  sensor learns the usual air and places it at 100 (VOC) and 1 (NOx). For the
  first hours the values do not mean much. The learned state is saved every
  hour and restored on boot.
- **Temperature may read high**, because the sensor sits in a case next to
  electronics that get warm. Compare with a reference thermometer and enter
  the difference in "Temperature correction": the offset is programmed
  **inside the SEN66**, so it also corrects relative humidity.

  But before applying anything, read [About measuring the
  error](#about-measuring-the-error): it is easy to over-correct.
- **Altitude** affects the CO₂ measurement. Enter your site's height in metres.
- **CO₂ automatic self-calibration (ASC)**: enabled by default. It assumes the
  device regularly sees fresh air (~400 ppm). In a room that is never aired,
  disable it and do a forced recalibration outdoors.

### The sound meter

**Removed in fork.10** (owner: no use for it). The notes below are
upstream's, kept for reference.

The board has **two microphones**, which do not hang off the ES8311 (that one
is output only) but off a separate **ES7210** at `0x40`. Noise comes in as one
more metric, so it inherits history, charts, the web panel and Home Assistant
discovery with nothing special; the only specific parts are the driver and
the conversion to decibels. **It does not count towards the overall traffic
light**: it is not air quality.

**The level is calibrated** (09-09-2026). The microphone gives a level
relative to full scale (dBFS, always negative); converting to dB SPL needs
the mic sensitivity and the codec gain, and that is measured, not derived.
The default offset is **112 dB**, from two anchor points against a phone
sound-meter app held against the device, energy-averaging one window of each:

| | reference | monitor | offset |
|---|---|---|---|
| ambient | 54.6 dB | −57.8 dBFS | 112.4 |
| music | 64.2 dB | −48.1 dBFS | 112.2 |

Two tenths of difference over a 10 dB range: **it is a constant offset, not a
slope**, which is exactly what a single number can correct. Checking that was
the point of using two levels and not one; with CO₂ the error turned out to
be a slope, and there no offset helps.

Two honest caveats. The reference is a phone, not a class 2 sound meter: the
zero may be off by a couple of dB, equally for everyone. And you must average
windows of tens of seconds on both sides at the same time; with music, two
instantaneous readings a few seconds apart gave offsets of 95 and 111. The
"Noise calibration" field in the panel lets you readjust it against a better
reference.

**Another home monitor is no use for calibrating this.** It was tried against
a Qingping and it does not work: over 1,983 paired samples the correlation is
0.583, and in the final test the monitor reached −41.6 dBFS (26 dB above its
floor) while the Qingping stayed stuck at 36 dB despite being alive. CO₂ and
temperature even out across a room; **noise does not**, it depends on where
each device is. An offset of 102 was estimated earlier from that useless
comparison, and it was wrong.

**The number is instantaneous, not an average.** What is published is the RMS
of the last 125 ms as-is, a sound meter's "fast" weighting. It jumps a lot: in
one quiet-room window it goes from −69 to −55 dBFS. It is not comparable with
a home monitor that averages over minutes, which is why this one can read
53 dB while another on the same table reads 37 without either being wrong.

**The device's floor is about 43 dB** (−69.2 dBFS measured with the fan
stopped). Below that it cannot tell anything apart: it reads its own noise.

**And there is no A-weighting.** The calculation is the raw RMS of the
signal; a sound meter, a phone app or the Qingping apply the A curve, which
discards low frequencies because the ear does not hear them either. With
broadband music the difference is small, which is why at 75 dB it matched the
Qingping within 2 dB. In a quiet room what remains is mostly low frequency
(fridge, distant traffic, the power supply), and there the A curve easily
takes off 10-15 dB.

So the excess in silence has **two candidate causes**, the mic floor and the
lack of weighting, and they cannot be separated with this data: a phone app
showed a minimum of 28 dB where the monitor never goes below 43. Whichever
dominates, the practical conclusion is the same: **below ~50 dB the number is
not meaningful**, and from 55 up it is. Adding A-weighting to the filter in
`mic.c` is the next step if the low range ever matters.

**About the SEN66 fan**, which is inside the same case: the reasonable
suspicion was that it set the noise floor. It was measured by stopping
measurement (`/api/fan`) and comparing. **First attempt (Aug 2026), failed**:
with short windows it came out quieter running than stopped, which is
impossible; room variation dominated.

**Second attempt (09-09-2026), with a figure**: eight 45 s windows alternating
ON and OFF, looking at the **minimum**, which is the right statistic for a
floor (the energy mean is driven by room peaks, not the device).

| | minima, dBFS | mean | range |
|---|---|---|---|
| fan ON | −68.0 −68.0 −68.4 −69.1 −69.3 | −68.6 | 1.3 |
| fan OFF | −69.2 −69.6 −69.6 | **−69.5** | **0.4** |

**All three OFF windows fall below all five ON**, and they are also much more
repeatable, which is what you expect if stopping the fan leaves only the
microphone's own noise. Solving for it, the fan alone is about **36 dB SPL**:
fifteen below a normal room.

**Conclusion: real but irrelevant.** Honestly, the difference is 0.9 dB and
the ON windows themselves vary by 1.3 dB, so it is still near the limit of
what the method resolves. What no longer fails is the sign.

### The case and airflow

The SEN66 has **two inlets and one outlet**, all on the same face: the square
opening and the round membrane are the inlets, and the fan is the outlet.
Sensirion asks for two things that "do not cover them" alone does not achieve
([mechanical guide](https://sensirion.com/media/documents/EA641247/6977159F/PS_AN_SEN6x_Mechanical_Design_and_Assembly_Guidelines_D1.pdf)):

- **Separate the outlet from the inlets**, or the sensor ends up measuring the
  air it has just blown out.
- **Isolate all three from the inside of the case**, or the fan pulls air from
  inside the device, warmed by the ESP32 and the screen, instead of room air.

If you add ducts, the minimum areas are **56 mm² per inlet and 148 mm² at the
outlet**. The only orientation to avoid is with the openings **facing up**:
dust falls in and the sensor ages faster.

**The AirRing case meets both, verified by measurement**, which is the only
way to know:

- *It does not draw from inside*: the temperature is **+0.4 °C** from an
  independent thermometer. If the air came from inside it would be several
  degrees.
- *It does not recirculate*: an incense stick is lit nearby and the PM2.5
  decay is timed against a reference sensor. Decay time constant **9.7 min
  versus 8.7** for the other device. If it re-breathed its own outlet, its
  tail would be much longer than the room's.

### About measuring the error

Here are 22 hours of real measurements against a Qingping Air Monitor 2 and
an independent thermometer, all three together on the same table. They serve
as a warning, because every step invited correcting something that did not
need correcting.

**Two devices give you the difference, never who is right.** Twelve hours
against the Qingping gave +1.05 °C and −8.4 % humidity, very constant, and the
obvious conclusion was to enter −1.1 °C. A third thermometer between the two
debunked it: it read 26.1 °C and 56 %, putting the SEN66 at **+0.4 °C** and the
Qingping at −0.4 °C. The humidity mismatch was **the Qingping's** (+8.9 %), not
the SEN66's. Aligning one with the other would only have propagated the error
of whichever was taken as the reference.

**A whole day, not a few hours.** That temperature difference was so stable
only because there was only daytime data. Over the full cycle it ranges from
**+0.20 to +1.30 °C**: overnight it narrows because the other device warms up
and the SEN66 does not. It varies as much as the correction would be worth,
so a fixed offset is right at one time of day and wrong at another.

**Check at several concentrations.** In the afternoon the SEN66 read 44 ppm
less CO₂ than the Qingping and it looked like a clear error. Over a whole
night it turns out not to be an offset but a **slope**:

| CO₂ (Qingping) | SEN66 | difference |
|---|---|---|
| 451 | 407 | −44 |
| 545 | 517 | −28 |
| 645 | 627 | −18 |
| 731 | 752 | +22 |
| 811 | 836 | +24 |

`SEN66 = 1.20 × Qingping − 138`, and **they cross at 675 ppm**. Neither is
"wrong": they have different gains and agree at the crossing point. With data
from a single stretch, either one looks like the faulty one.

**Do not confuse a well-calibrated sensor with a stuck one.** The SEN66 spent
five afternoon hours pinned at 403 ppm, suspiciously the outdoor baseline, and
it looked as though self-calibration had set its zero too low. The night curve
settled it: 403 → 500 → 642 → 720 → **831 at dawn**, the textbook rise of a
closed room with people asleep. The afternoon really was well ventilated and
the sensor followed it.

**Conclusion: no offset is applied on this device.** The +0.4 °C against the
reference is within the SEN66's own tolerance (±0.5 °C), and the difference is
not even constant. Correcting it would be fitting to noise, with the added
problem that an offset gets forgotten and stays there forever.

## Structure

```
main/
  app_main.c      boot order, tasks, clock and sound alerts
  alarm.c         pure alarm logic: rule table, hysteresis, VOC jump detector (fork)
  alarm_config.h  alarm sound defaults and limits (fork)
  board.h         verified board pinout (do not re-derive)
  display.c       CO5300 over QSPI + CST9217 + LVGL port
  sen66.c         sensor I2C driver (own bus, CRC-8, auto-detection)
  air.c           pure logic: metrics, thresholds, levels, colours
  history.c       24 h circular history in PSRAM
  ui.c            the screen pages (LVGL only, no ESP-IDF)
  net.c           WiFi station + portal + SNTP
  ha_mqtt.c       auto-discovery and publishing
  webcfg.c        web server, JSON API, history CSV and OTA
  tapo.c          TP-Link Tapo plug control over the LAN (fork)
  tapo_klap.c     the plug's KLAP encryption (fork)
  settings.c      persistence in NVS
  sound.c         speaker (ES8311)
  bambu.c         Bambu Lab cloud: sign-in, printer list, MQTT status (fork.10)
  bambu_proto.c   Bambu reply/report parsing, no ESP-IDF (fork.10)
  rtc_pcf85063.c  RTC (real time without a network)
sim/              SDL2 simulator that reuses air.c, history.c and ui.c
test/             host tests: test_alarm.c, and host/run.sh (fork)
```

`air.c`, `alarm.c`, `history.c` and `ui.c` include nothing from ESP-IDF:
that is what lets them compile unchanged on a PC.

## Status

Upstream reports a clean build (ESP-IDF 5.5.2, 1.5 MB, no warnings) and the
firmware has been run on real hardware (see CLAUDE.md for what was verified).
This fork's changes have been unit-tested on a PC (alarm logic, history CSV
endpoint, web panel JavaScript) but **not yet built with ESP-IDF or run on the
device**.

### Sources for the help texts

The "?" bubbles in the web panel ("Right now" and the alarm table share one
set of texts, `AB` in `main/webcfg.c`) rely on:

- WHO global air quality guidelines (2021): PM2.5 5 ug/m3 annual and 15
  ug/m3 24-hour; PM10 15 annual and 45 24-hour. Summarised by
  [COMEAP](https://www.gov.uk/government/publications/comeap-statement-response-to-who-air-quality-guidelines-2021).
- UK government CO2 monitoring factsheet (under 800 ppm good, 800-1500
  adequate) and the HSE guidance on
  [using CO2 monitors](https://www.hse.gov.uk/ventilation/using-co2-monitors.htm).
- [WHO Housing and health guidelines (2018)](https://www.ncbi.nlm.nih.gov/books/NBK535294/):
  18 C minimum indoors in the cold season; no demonstrable risk between 18
  and 24 C for healthy sedentary people.
- Sensirion's notes on the VOC index (100 = moving average of the past 24 h)
  and the NOx index (the 24 h offset is mapped to 1).
- Relative humidity 40-60 %: Sterling et al. 1986, "Indirect health effects
  of relative humidity in indoor environments"
  ([PubMed 3709462](https://pubmed.ncbi.nlm.nih.gov/3709462/)).
- ABS emissions (ultrafine particles and VOCs such as styrene): e.g. Azimi,
  Fazli and Stephens, "Predicting concentrations of ultrafine particles and
  volatile organic compounds resulting from desktop 3D printer operation"
  ([CDC stacks](https://stacks.cdc.gov/view/cdc/207601)), and the NIOSH ABS
  chamber study ([PubMed 28440728](https://pubmed.ncbi.nlm.nih.gov/28440728/)).

## Licence

**[PolyForm Noncommercial 1.0.0](LICENSE).** You can use, modify and share it
freely **for any non-commercial purpose**: personal use, research, teaching,
non-profit organisations. You cannot sell it or use it inside a paid product
or service.

To be clear: **this is not free software** in the OSI sense, precisely because
it restricts commercial use. That is a deliberate decision by the original
author.

And no warranty of any kind: it is a home project, **not a certified
measuring instrument**. Do not use it for anything where someone's health
depends on the number it shows.

### What that licence does not cover

- The **fonts** in `main/fonts/` derive from Montserrat and remain under
  [SIL OFL 1.1](main/fonts/NOTICE.md).
- The **dependencies** (ESP-IDF, LVGL, the Espressif and Waveshare
  components) keep their own, permissive licences.
- The **3D model** for printing has its own licence on MakerWorld.

## Acknowledgements

- **[socquique](https://github.com/socquique/Monitor-SEN66)**, the original
  author of this firmware and the AirRing case.
- Scoolt96's **[PowerDot Air](https://makerworld.com/es/models/3029930-powerdot-air-home-assistant-air-sensor)**,
  on the Waveshare 1.46" LCD, where the idea came from. Its firmware is
  closed, so there is not a line of it here: this is an independent
  implementation for a different screen.
- **Sensirion**, for publishing its drivers with real documentation. This
  firmware's SEN66 protocol is verified against
  [raspberry-pi-i2c-sen66](https://github.com/Sensirion/raspberry-pi-i2c-sen66).
- **Espressif**, for ESP-IDF and the
  [es8311](https://components.espressif.com/components/espressif/es8311)
  component, from which the audio codec's register sequence was copied (it
  uses the old I2C API, so here it is rewritten on the new one).
- **Waveshare**, for publishing the board's
  [hardware reference](https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.75).
  Careful: the header pin order it gives does NOT match the silkscreen; the
  copper wins.

## Changelog

All notable changes in this fork are recorded here, newest first. The format
follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).

**Upstream base:** [socquique/Monitor-SEN66](https://github.com/socquique/Monitor-SEN66)
at version **1.7.3** (`main/version.h`), taken as a source snapshot (ZIP, no
git history) in December 2026. To see exactly what this fork changed, diff
against upstream 1.7.3.

### [1.7.3-fork.10.2] - 2026-12-11

From the owner's fork.10.1 test. No screen changes. PC checks only; not
compiled with ESP-IDF. **Before building:** delete `sdkconfig` and
`managed_components/lvgl__lvgl` once (socket setting; LVGL back to 9.5.0).

#### Fixed
- **Out of network sockets** ("httpd_accept_conn: error in accept (23)",
  "Failed to create socket", plug "cannot reach", Refresh list
  "ESP_ERR_HTTP_CONNECT"). The web server's default 7 connections plus 3
  internal took all 10 of the device's sockets; the Bambu, plug and MQTT
  connections then had none. Now 16 sockets (`CONFIG_LWIP_MAX_SOCKETS`) and
  the web server capped at 4 connections (PC + phone is fine; the least
  recently used idle one is closed when full). The page polls state and
  printer one after the other every 5 s instead of in parallel. Files:
  `sdkconfig.defaults`, `main/webcfg.c`.
- **LVGL pinned to 9.5.0** (and `esp_lvgl_port` 2.9.0): adding mDNS let the
  component manager move LVGL to 9.6.0, which caused the deprecation
  warnings. The screen is written and checked against 9.5.0. File:
  `main/idf_component.yml`.

#### Changed
- **Printer status requests**: after the last report the printer sent by
  itself, at 30 s, then 1, 3 and 5 min apart, then every 5 min (was every 3
  min). A request unanswered for 20 s marks the printer **offline** (was 5
  min without reports), and it stays offline until a report arrives.
  **Refresh** button on "Printer: right now" asks at once. Files:
  `main/bambu.c/.h`, `main/webcfg.c`.
- Nozzles shown as L / R (index 0 is the right nozzle). File: `main/webcfg.c`.

#### Added
- **Fan follows the printer** (web settings, off by default; delay default
  15 min, 0-240). The plug goes on when a print starts and off the delay
  after it finishes, fails or is cancelled, only if that print really started
  (seen printing). If contact is lost during a print (cloud connection down,
  or the printer stops answering), the same countdown starts; if the printer
  comes back still printing (a new report is required), it is cancelled. A
  manual press (web Fan on/off or the panel button) wins until the next print
  start or end and cancels a running countdown. The printer card shows the fan
  state, the countdown or what the automation last did. Runs on the device
  (bambu task decides; app_main's plug worker switches). New settings fields
  appended: `fan_follows_printer`, `fan_off_delay_min`. Files: `main/bambu.c/.h`,
  `main/app_main.c`, `main/webcfg.c`, `main/settings.c/.h`.

#### Tests
- Bambu harness: the request schedule (30 s / 1 / 3 / 5 / 5 min, replies do
  not reset it, unprompted reports do), offline after 20 s and staying
  offline, Refresh; fan automation: no action for a print that never started,
  on at start, off after the delay, manual press wins, contact lost and back
  still printing (cancelled), lost and not back (off), printer stops
  answering (off), switched off (nothing).
- Web harness and page test: refresh endpoint, fan settings and clamping,
  manual press reported, fan row and countdown, L / R order, offline card.

#### Not verified here
- ESP-IDF compile; the real socket count in use; whether Bambu printers
  answer `pushall` every time (if one ever does not, the card shows offline
  for a while). If WiFi itself is down when the countdown ends, the plug
  cannot be reached and stays as it is.

### [1.7.3-fork.10.1] - 2026-12-11

Fixes from the owner's fork.10 device test (17 tests: all passed, with these
notes) plus mDNS. PC checks only; not compiled with ESP-IDF. Delete
`sdkconfig` once (new mDNS setting); the first build downloads
`espressif/mdns` and adds it to `dependencies.lock`.

#### Added
- **http://airring.local** (mDNS, managed component `espressif/mdns`) and
  the same name given to the router (DHCP hostname). Why: owner asked for a
  name instead of the IP. Its allocations go to PSRAM; a "memory: mDNS" boot
  line shows the cost. Two devices on one network would clash on the name.
  Files: `main/net.c/.h`, `main/app_main.c`, `main/idf_component.yml`,
  `sdkconfig.defaults`.

#### Changed
- **Sleep view:** the hint reads "Tap to wake" and disappears after 10 s,
  leaving only the time and date; it comes back for 10 s when a tap lights a
  black (battery) screen. Why: owner, test 9. Files: `main/ui.c/.h`,
  `main/i18n.c/.h` (English in every column, owner's rule).
- **Printer list:** with no printer chosen, the first in the list is taken
  (was: only when there was exactly one). After a restart the first view of
  the web page loads the list (it stayed empty until Refresh list). Why:
  owner, test 15 (two printers). File: `main/bambu.c`.

#### Fixed
- **The Printer monitoring box unticked itself** about 2 s after a click:
  the 5 s status refresh rewrote it from the saved setting. Now an unsaved
  change to the box or the region is left alone. Why: owner, test 15. File:
  `main/webcfg.c` (page JavaScript).
- **Stale printer values when the printer is offline:** once no report has
  arrived for 5 minutes, the card shows "Printer offline or silent" and only
  the connection row, not the last temperatures and AMS. Why: owner, test 17.
  File: `main/webcfg.c`.

#### Tests
- `swipe_test` 76 checks (hint visible, gone after 10 s, back after a tap
  from black). Page test: no stale rows offline, an unsaved tick survives
  the refresh. Bambu harness: fake account now has two printers; first one
  picked, list reloaded after a "restart", an existing choice kept.

#### Not verified here
- mDNS: not compiled here (component not available offline); the Kconfig
  name `CONFIG_MDNS_MEMORY_ALLOC_SPIRAM` is from memory (an unknown name is
  only a build warning). `.local` names do not resolve on some Android
  versions; use the IP there.

### [1.7.3-fork.10] - 2026-12-11

Agreed with the owner on 10-12-2026 (CLAUDE.md, Handoff). Built and checked
on a PC only (host tests, headless simulator, `ui.c` against real LVGL 9.5);
**not compiled with ESP-IDF and not flashed.** Delete `sdkconfig` once before
building (new mbedTLS settings).

#### Added
- **Swipe-down panel opens from the top two thirds** of the screen (the drag
  may start anywhere above y = +80 from the centre, was above -60) and
  **closes itself after 20 s** without a touch. A drag that ends up more
  sideways than down is treated as a page swipe (the panel springs back), so
  a wobbly page swipe near the middle does not open it. Opening it silences
  a ringing alarm at once. Why: owner, after the fork.9.1 test.
  Files: `main/ui.c`, `main/ui.h`, `main/app_main.c`.
- **Panel status** adds battery voltage, uptime and the date of the last fan
  clean, in 14 px to fit; **Clean fan** button (same request path as the web
  button: `fanclean_request()`); **Sleep** button. Files: `main/ui.c`,
  `main/app_main.c`, `main/i18n.c/.h` (new strings).
- **Fan plug in the panel**: on every opening a background task (created on
  demand, 6 KB stack, deletes itself; never the LVGL task or the web server)
  asks the plug for its state. Shows "checking...", then on / off with a
  "Turn plug off/on" button, or "no answer" with "Check again". **`tapo_run()`
  is now serialised by a mutex** (the web page and the panel can call it at
  once; before, they would have shared one KLAP session and corrupted it), and
  remembers the last known state (`tapo_last()`, `tapo_busy()`). Call
  `tapo_init()` at boot. The printer automation does not exist yet; when it
  does (phase 1b) the manual button must win until the next print event.
  Files: `main/tapo.c/.h`, `main/app_main.c`, `main/ui.c/.h`.
- **Sleep mode** (web Maintenance card and panel): the screen shows only the
  time, the date and "Sleeping: tap to wake" (clock-mode brightness; on
  battery black after 3 min, the first tap lights it, the next wakes it). The
  SEN66 stops measuring (VOC state saved first; its fan stops), MQTT, the
  printer connection, the web server and WiFi stop, no alarms. Only a touch
  wakes it (agreed: no web wake). On waking, WiFi, the web server, MQTT and
  the printer connection come back and the sensor restarts (VOC/NOx read 0
  for ~45 s, shown as no reading). Everything runs in `sensor_task` (its
  stack 4 KB -> 6 KB for this). `net_stop()/net_resume()` ignore the
  disconnect events while stopped (no retries, no setup portal);
  `webcfg_stop()`; `POST /api/sleep`. Files: `main/app_main.c`, `main/net.c/.h`,
  `main/webcfg.c/.h`, `main/ui.c/.h`, `main/bambu.c`.
- **Web history**: the time axis runs from the first data point to now and
  grows until it reaches the chosen period (a fresh boot is no longer a
  squashed line at the right edge); y-axis numbers with gridlines when every
  ticked reading has the same unit; hover (mouse) or tap (touch) shows every
  ticked reading at that minute, with a marker on each line. File:
  `main/webcfg.c` (page JavaScript).
- **Boot memory report**: a "memory:" log line after each subsystem with the
  change in free internal heap, the largest free block and free PSRAM
  (settings, display, RTC/PMU/sound, sensor, screen, WiFi, web server, MQTT,
  printer monitoring, sensor task), one more 30 s after boot, and on entering
  and leaving sleep. The web "Right now" table shows free internal memory
  (now and lowest since boot). Files: `main/app_main.c`, `main/webcfg.c`.
- **Bambu Lab printer monitoring, phase 1a** (cloud only; web page only; no
  screen page, no fan automation, no chimes yet). Web "Printer: right now"
  card (state, progress ring, file, layer, time left and finish time, nozzle
  temperatures (both nozzles on an X2D/H2D), bed, chamber, speed, every AMS
  unit with its slots and humidity, printer alerts (HMS codes and print
  error), connection and report age) and "Printer: settings" (master switch
  `printer_monitoring`, off by default; region; sign-in with email +
  password, then the emailed code, or a two-factor app code; sign out;
  printer list and choice). Per the approved mockup, without the filament
  percentages. The password goes only to `api.bambulab.com` over HTTPS with
  the certificate checked (ESP-IDF bundle) and is never stored; the access
  token is kept under its own NVS key (`bambu_tok`), the MQTT user name
  (`u_<uid>`, from the token or `/my/preference`) and the chosen printer in
  the settings. A background task keeps a TLS MQTT session to
  `us.mqtt.bambulab.com:8883` (China: `cn.`), subscribes to
  `device/<serial>/report`, asks for a full status (`pushall`) on connecting
  and whenever no report arrived for 3 minutes (so a printer switched on a day
  later is noticed within minutes), reconnects with a back-off of 5 s
  doubling to 5 min, and stops retrying if the broker refuses the token (the
  page then asks to sign in again). Reports are reassembled from MQTT pieces
  in PSRAM and merged as deltas; every cJSON allocation goes to PSRAM
  (`cJSON_InitHooks`). Status only: nothing but `pushall` is ever sent to the
  printer. PrintSphere v1.7.9 was read as a protocol reference only; no code
  copied. New settings fields appended at the end of `settings_t`
  (`printer_monitoring`, `bambu_region`, `bambu_email`, `bambu_user`,
  `bambu_serial`). `sdkconfig.defaults`: mbedTLS allocates in PSRAM, dynamic
  buffers, 16 KB in / 4 KB out records, CA bundle (common CAs). Files: new
  `main/bambu.c/.h`, `main/bambu_proto.c/.h`; `main/webcfg.c`,
  `main/settings.c/.h`, `main/app_main.c`, `main/CMakeLists.txt`,
  `sdkconfig.defaults`.

#### Removed
- **Microphones and the noise feature, fully** (owner: "totally useless"):
  `mic.c/.h` and `fork_features.h` deleted (delete them from the repo too:
  `git rm main/mic.c main/mic.h main/fork_features.h`), the noise page,
  the idle-view noise value, the noise alarm rule, the noise calibration
  field, noise in the history and CSV, the Home Assistant noise sensor, the
  `mic` fields of `/api/state`. The speaker's I2S channel now only runs while
  a sound plays. **Kept for the settings layout:** `AIR_NOISE` in
  `air_metric_t` (new `air_metric_in_use()` skips it), `noise_offset_db` and
  the noise rule in `settings_t`, and bit 5 of `pages_mask` (reserved).
  `UI_PAGE_COUNT` and `SETTINGS_PAGES` 6 -> 5; a saved default page 5 becomes
  the summary. Files: `main/air.h`, `main/ui.c/.h`, `main/app_main.c`,
  `main/webcfg.c`, `main/ha_mqtt.c`, `main/sound.c/.h`, `main/settings.c/.h`,
  `main/i18n.c/.h`, `main/CMakeLists.txt`, `sim/main.c`.

#### Tests
- `test/host/run.sh`: Tapo with two threads at once (fails without the
  mutex, checked); Bambu: the real `bambu.c` and `bambu_proto.c` against
  `fake_bambu.py` (an independent fake of the cloud API) and an esp-mqtt
  recorder: password, emailed-code and two-factor sign-ins, wrong password and
  code, opaque token, printer list, the session (TLS settings, user and
  token, subscribe and pushall, reports in pieces, pushall after 3 min of
  silence, back-off 5 s to 5 min, WiFi loss, sleep, refused token, sign out,
  master switch), a check that the password only ever appears in a password
  sign-in, and a 3000-report parser fuzz under AddressSanitizer/UBSan; web
  page: history axes and readout, printer card and sign-in JavaScript, sleep
  and printer endpoints.
- `sim/build_headless/swipe_test`: 72 checks (34 new: opening zone, sideways
  release, 20 s auto-close and touch reset, plug and clean buttons, sleep
  view, wake, battery black in sleep).

#### Not verified here
- Nothing in this batch has been compiled with ESP-IDF. Most likely spots:
  `bambu.c` (esp-mqtt and esp_http_client config fields, `esp_crt_bundle.h`),
  `app_main.c` (`portMUX_TYPE`, sleep sequence), `net.c` (`esp_wifi_stop`
  and the event handler while stopped).
- The real Bambu cloud: whether it accepts this client's headers
  (User-Agent `MonitorSEN66/<version>`; PrintSphere sends its own name too),
  the exact X2D report fields, the two-factor flow, and whether the CA bundle
  "common" set covers Bambu's certificates (PrintSphere uses the same set).
- Memory with the TLS session up: watch the "memory:" lines.
- Sleep and wake on the device, and the panel layout on the real panel.

### [1.7.3-fork.9.1] - 2026-12-10

Fixes from the fork.9 device test. Checked on the PC (host tests, scripted
touch test now 38 cases, renders, browser run of the web page); not yet
flashed.

**Before building: delete `sdkconfig` again** (not `sdkconfig.defaults`).
The fix below is a new LVGL setting, and an existing sdkconfig does not pick
it up. Until then clock mode uses a smaller font so it cannot freeze, and the
boot log warns.

#### Fixed
- **Tapping the clock froze the screen** (and the web page stopped
  answering). LVGL used its own fixed 64 KB memory pool; drawing the 130 px
  clock digits needs an ~8 KB glyph buffer, the nearly full pool could not
  provide it, and LVGL's failed-allocation assert is an endless loop, so the
  LVGL task spun and the task watchdog fired (owner's log: stuck at
  `lv_draw_label.c:646`, the `LV_ASSERT_MALLOC`). The simulator uses the C
  heap, which is why it never showed there. Now `CONFIG_LV_USE_CLIB_MALLOC=y`:
  LVGL allocates from the normal heap, so blocks of 4 KB and more go to PSRAM
  and the 64 KB static pool in internal RAM is freed. As a safety net, a
  build still on the built-in pool uses the 48 px font for clock mode and
  logs a warning. Files: `sdkconfig.defaults`, `main/ui.c`, `main/app_main.c`.
- **Web clock brightness preview never ended** (it stayed until the screen
  dimmed). The page now asks the device to restore its current brightness 2 s
  after the slider stops (`/api/brightness?restore=1`, which re-applies the
  normal, clock-mode or dimmed level). Files: `main/webcfg.c/.h`
  (`webcfg_set_brightness_restore`), `main/ui.c/.h`
  (`ui_refresh_brightness`), `main/app_main.c`.
- **Panel needed a long drag held at the end**, like the old page swipes:
  the release distance to open or close drops from 60 to 30 px. File:
  `main/ui.c` (`PANEL_COMMIT_PX`).

#### Changed
- **Clock mode on battery** (owner): a small battery level at the bottom (red
  below 20 %), and the screen goes black after 3 minutes without a touch; a
  touch brings the clock back. On mains it still never dims. File:
  `main/ui.c` (`UI_CLOCK_BATTERY_OFF_S`).
- **Web history: a checkbox per reading** instead of the metric dropdown, one
  colour each; only the ticked ones are drawn. Readings with the same unit
  share one scale (the four PM sizes compare honestly); mixed units get one
  scale each, and the legend gives each line's latest value and range. The
  choice is remembered in the browser. Replaces fork.9's "show PM together"
  box. File: `main/webcfg.c`.
- Panel brightness sliders send at most one brightness command every 40 ms
  while dragging (each is a QSPI transfer that held up the slider redraw).
- The clock font now includes "-" (and ".") so "--:--" before the time is set
  draws properly. Files: `tools/gen_clock_font.py`, `main/fonts/font_clock_big.c`.
- Boot log: which LVGL allocator the build uses, and the large text and
  start-up view settings.
- Simulator: `BATTERY=1` / `BATTERY=low`. File: `sim/main.c`.
- `APP_VERSION` is `1.7.3-fork.9.1`.

### [1.7.3-fork.9] - 2026-12-10

Clock mode, a smoother swipe-down panel, the PM chart focus, large text, the
reminder ring, and web panel help and history overlay. Checked on the PC:
host tests (with new reminder-ring cases), scripted touch test (32 cases),
headless renders of every page in both text sizes, clock mode, the panel
with the frozen and the live backdrop, and a browser run of the web page
with mocked data. Not yet flashed.

**Before building:** delete `sdkconfig` once (not `sdkconfig.defaults`). It
is regenerated with `CONFIG_LV_USE_SNAPSHOT=y`, which the frozen panel
background needs. Without that it still builds and works, with the fork.8.1
live blur, and the boot log says so.

#### Added
- **Clock mode.** Tap the clock: full-screen time (130 px tabular digits,
  generated from LVGL's Montserrat by `tools/gen_clock_font.py`, ~37 KB of
  flash), the full date in the screen language, temperature and humidity
  large, CO2 / PM2.5 / VOC smaller. A tap anywhere returns to the page
  underneath; a drag down from the top opens the panel over it. It never
  dims, by the owner's choice, even on battery (the battery lasts less in
  clock mode). Brightness: `clock_brightness` (new setting, default 40),
  from a second slider in the panel or the web page. Files: `main/ui.c`,
  `main/ui.h` (`ui_clock_show`, `ui_set_date`), `main/i18n.c/.h` (day and
  month names, `i18n_format_date`), `main/fonts/font_clock_big.c` (new),
  `tools/gen_clock_font.py` (new), `main/app_main.c`, CMake lists.
- **Reminder ring.** An alert that trips during a snooze or the quiet period
  after a silence stays latched until the reading drops below Re-arm, so
  when the snooze ended with the air still bad nothing rang (owner's fork.8
  test 8). Now it rings once at that moment. Threshold rules only. File:
  `main/app_main.c` (`alarm_check`), tests in `test/host/harness_alarm.c`.
- **PM chart focus.** All four PM curves on one chart with one shared scale;
  the focused one in full colour on top, the rest dimmed. Tap PM1.0, PM4.0,
  PM10 or the big PM2.5 to focus it; tapping the focused one does nothing.
  A coloured dot beside each name shows its curve's hue; the numbers keep
  their traffic-light colours. Resets to PM2.5 on restart. File: `main/ui.c`.
- **Default page** (web panel, Display, "Show at start-up"), including clock
  mode. New setting `default_page`. Files: `main/settings.c/.h`,
  `main/webcfg.c`, `main/app_main.c`.
- **Large text** (web panel checkbox and a panel button): secondary values
  22 -> 28 px, small names and captions 14 -> 16 px (summary and PM minis,
  idle view, gases page). Applied on a restart. New setting `large_text`.
  Files: `main/ui.c` (`val_font`, `name_font`), settings, web panel.
- **Web panel "?" help** beside every reading in Right now, sharing one set
  of texts with the alarm table (what it measures, why it matters, a sourced
  good range). Sources listed in the README. File: `main/webcfg.c`.
- **Web history:** "Show PM1.0, PM2.5, PM4.0 and PM10 together" overlays the
  four curves on one scale in the screen's PM hues; PM4.0 added to the
  dropdown. File: `main/webcfg.c`.

#### Changed
- **Swipe-down panel follows the finger** and opens if released past 60 px,
  otherwise springs back; dragging it up closes it the same way.
- **Frozen panel background:** one blurred picture of the screen (or of clock
  mode) taken when the panel starts to appear, instead of re-blurring every
  frame; about 470 KB of PSRAM, allocated by `app_main`. Falls back to the
  live blur when `LV_USE_SNAPSHOT` is off. Files: `main/ui.c`
  (`backdrop_capture`, `bd_blur`), `main/app_main.c`, `sdkconfig.defaults`.
- Panel layout: a clock brightness slider and a three-button row (Units,
  Text, Snooze). Both sliders preview live and return to the current mode's
  level on release.
- Web panel Display section: clock mode brightness (live preview, not floored
  by Minimum brightness), Show at start-up, Large text. `/api/brightness`
  takes `raw=1` for the clock preview.
- Simulator: `CLOCK=1`, `LARGE=1`, `NOUNITS=1`, `LIVEBLUR=1`; captures with
  `PANEL` or `CLOCK` also save `frame_N.bmp`. File: `sim/main.c`.
- `APP_VERSION` is `1.7.3-fork.9`.

### [1.7.3-fork.8.1] - 2026-12-10

From the fork.8 device test (all 14 checks passed). Checked on the PC (host
tests, scripted touch test, renders of the panel over three pages); not yet
flashed.

#### Changed
- **Swipe-down panel blurs the page behind it** (owner: "like phones")
  instead of covering it in black: LVGL 9.5's backdrop blur, radius 40, with
  ~45 % black on top so the text stays readable. The blur itself is cheap
  (at this radius LVGL filters every 3rd pixel each way); what costs is that
  any change underneath forces a full-screen redraw and blur, so the pages
  stop updating while the panel is open and catch up when it closes.
  `PANEL_BLUR 0` in `main/ui.c` brings back the plain black panel. Files:
  `main/ui.c` (`panel_build`, `ui_update`, `panel_close`).
- **Battery indicator red below 20 %**, whether on battery, charging or
  plugged in (it was red only below 12 % and only on battery). File:
  `main/ui.c` (`ui_set_status`).
- Simulator: with `PANEL=1` captures also save `frame_N.bmp`, the real display
  buffer (the blur only exists there), and the panel opens 1 s in so the pages
  behind have data. File: `sim/main.c`.
- `APP_VERSION` is `1.7.3-fork.8.1`.

### [1.7.3-fork.8] - 2026-12-10

The swipe-down panel, an About screen and web footer, and two follow-ups
from the fork.7.1 device test. Checked on the PC (host tests, headless
renders of the panel and About view, scripted touch test now 22 cases,
browser render of the footer); not yet flashed.

#### Added
- **Swipe-down panel.** Drag down from the top part of any page (the press
  must start above the centre line minus 60 px, travel at least 40 px, and be
  more down than sideways). Swipe up on it to close; it also closes when the
  screen dims. It holds:
  - a **brightness** slider (live, floored at Minimum brightness);
  - **Units: on/off** (applied live, no restart);
  - **Snooze 1 h** for alarms, showing the minutes left; tap again to cancel;
  - status: WiFi network and signal, IP, MQTT, sensor, battery;
  - **About** and **Restart** (restart needs a second tap within 3 s);
  - the firmware version.
  Brightness and units changes are saved to memory 5 s after the last change
  by the sensor task, never from the screen code (an NVS write freezes both
  cores for about a second), and before a panel restart. Not in this batch:
  large text (fork.9, its toggle comes with it) and the fan plug state (comes
  with the printer automation, which will track it). Files: `main/ui.c`,
  `main/ui.h` (`ui_panel_cb_t`, `ui_panel_info_t`, `ui_set_panel_*`),
  `main/app_main.c`, `main/i18n.c/.h` (panel strings in ES/EN/DE).
- **About** on the panel and as a **footer on the web page**: project name and
  version, github.com/orbitinstasis/Monitor-SEN66, credit to socquique's
  Monitor-SEN66, licence (PolyForm Noncommercial 1.0.0), 2026. Files:
  `main/ui.c`, `main/webcfg.c`.
- Simulator: `PANEL=1` or `PANEL=about` opens the panel for captures. File:
  `sim/main.c`.

#### Changed
- **Edge taps animate in 180 ms again** (120 felt too fast on taps); swipes
  keep 120 ms. File: `main/ui.c` (`TAP_ANIM_MS`).
- **Early-released swipes:** threshold 35 -> 25 px, and a swipe also counts
  once the page itself has moved 15 px. At this frame rate the last touch
  points before the finger lifts are often missed, so the measured distance
  came out short. File: `main/ui.c` (`SWIPE_MIN_PX`, `SWIPE_MIN_SHIFT`).
- The units toggle no longer needs a restart: unit labels are kept in a list
  and shown or hidden in place. File: `main/ui.c` (`unit_register`).
- `APP_VERSION` is `1.7.3-fork.8`.

### [1.7.3-fork.7.1] - 2026-12-10

Fixes from the fork.7 device test. Checked on the PC (host tests, headless
renders, scripted swipe test with three new cases); not yet flashed.

#### Fixed
- **Every page sat off-centre** (owner: ~0.5 mm from the left edge, ~2 mm
  from the right). The CO5300's memory is 480 px wide and the visible 466
  start at column 6, but the code set a column offset of 0, so everything was
  drawn 6 px to the left. Now 6, the value in Waveshare's own board package
  for this panel. Files: `main/board.h` (`BOARD_LCD_X_GAP`/`Y_GAP`),
  `main/display.c`.
- **Short swipes sometimes snapped back.** Charts and the plain container
  objects were clickable (LVGL's default), so a press that landed on one never
  reached the page's press handler; the swipe distance was then measured from
  an old point and the "count short swipes" rule did not fire. They are no
  longer clickable. Reproduced in `swipe_test` before the fix. Files:
  `main/ui.c` (`plain()`, `chart_create()`), `sim/swipe_test.c`.

#### Changed
- **Bigger ring:** 448 -> 460 px (3 px from the edge of the glass), now that
  it is centred. File: `main/ui.c` (`RING_D`).
- **Page animation 180 -> 120 ms** for swipes and edge taps. Swipes and taps
  already used the same animation, so the extra time felt on swipes happens
  before it starts; the serial monitor now prints
  `ui: page change: release->anim N ms, anim N ms, total N ms` after each page
  change so the next tweak can be measured (`UI_SWIPE_LOG` in `main/ui.c`).
- **Clock 28 -> 36 px**, at -152. LVGL's Montserrat 36 is copied into
  `main/fonts/font_clock_36.c` (renamed symbol, guard removed) rather than
  enabled in Kconfig, because `sdkconfig` is not in the repo and a new default
  would not reach existing builds. About 57 KB of flash. Files:
  `main/fonts/font_clock_36.c` (new), `main/fonts/fonts.h`,
  `main/CMakeLists.txt`, `sim/CMakeLists.txt`, `sim/build_headless.sh`.
- A clearly sideways drag that LVGL did not turn into a scroll now changes
  page from the CLICKED handler, and vertical drags never change page (kept
  free for the swipe-down panel). In testing LVGL already handled diagonal
  starts, so this is a safety net, not the fix. File: `main/ui.c`.
- `APP_VERSION` is `1.7.3-fork.7.1`.

### [1.7.3-fork.7] - 2026-12-10

Screen layout and feel, plus the findings from the fork.6 device test.
Checked on the PC (host tests, headless screen renders, and a scripted
swipe/tap test on the real UI code); not yet flashed.

#### Fixed

- **No sound after flashing over other firmware.** The speaker codec
  (ES8311) stays powered across a reflash, and its start-up reset only
  resets the digital blocks, not the registers. PrintSphere had left the DAC
  muted (register 0x31), so the alarm was silent until a power cycle (owner
  confirmed). The DAC is now unmuted explicitly at start-up. `main/sound.c`.
- **The Brightness slider's lower limit** only followed "Minimum
  brightness" after Save and restart; it now changes as you type.
  `main/webcfg.c`.

#### Changed

- **Bigger ring, narrower charts**: ring diameter 380 -> 448 px (9 px from
  the glass edge); charts on the ring pages 430 -> 340 px, so they no longer
  poke out past the ends of the arc; the small values on the summary and PM
  pages spread further apart. `main/ui.c`.
- **Faster page changes**: the page animation takes 180 ms (LVGL's default
  is 200-400 ms; it felt like ~0.6 s on the device). **Short swipes count**:
  a swipe of 35 px or more that LVGL would snap back now goes to the next
  page (a slow 60 px swipe used to snap back). Swipes still do not wrap.
  `main/ui.c`.
- **Clock 16 -> 28 px.** The "wifi + mqtt" line is gone from the pages; a red
  "no wifi" or "no mqtt" (only when a broker is configured) appears under
  the clock when something is down. The full status moves to the planned
  swipe-down panel. `main/ui.c/h`, `main/app_main.c`, `main/i18n.c/h`,
  `sim/main.c`.
- **The Climate page keeps its units** with the units toggle off (it has the
  room). `main/ui.c`.
- **VOC jump default 100 -> 150 points** and a longer "?" text: ordinary
  activity, and the first day after the sensor's VOC learning restarts,
  can move the index by 100 or more. Saved settings keep their value; the
  maximum is 400. `main/alarm_config.h`, `main/webcfg.c`.
- `APP_VERSION` is `1.7.3-fork.7`.

#### Added

- **Edge taps**: a tap in the left or right 70 px goes to the previous or
  next page, wrapping round. Not when the tap wakes the screen, leaves the
  idle view, or silences a ringing alarm. `main/ui.c`.
- **"Reset alarm sound to defaults"** button in the web panel (fills in the
  defaults; Save keeps them). `main/webcfg.c`.
- `sim/swipe_test.c`: drives the real UI with a scripted finger (short,
  quick, slow and long swipes, edge taps, wrap, alarm) on the headless build.

#### Not done, on purpose

- Tear-free sync on the panel's TE pin: the tearing only appeared with
  `DISPLAY_PSRAM_BUFFER 0`, and the build is back at 1. Kept in the plan in
  case the internal buffer comes back.

### [1.7.3-fork.6] - 2026-12-10

First batch after the fork's first real build and flash (fork.5 built first
time with ESP-IDF 5.5.6, ran on the device, and the owner worked through the
device checklist). Fixes the failures from that checklist. Built and checked
on the PC only (host tests, and screen renders from a headless build of the
simulator); not yet flashed.

#### Fixed

- **Tapo "request failed (HTTP 403)"** on Fan on/off, now and then. Each
  press did a fresh handshake, and the plug sometimes refused the session;
  the 403 came either on the switch (plug did not switch) or on the read-back
  (plug switched, panel said error). Now the KLAP session is kept between
  presses until its TIMEOUT, a 403 gets one new handshake and one retry (as
  python-kasa does), and when only the read-back fails the panel says "sent,
  not confirmed" instead of an error. `main/tapo.c`, `main/tapo.h`,
  `main/webcfg.c`; test: fake plug that drops sessions, and a check that a
  4-call round now needs 1 handshake instead of 4.
- **Repeated alarms after silencing.** See "Quiet after silencing" in Sound
  alerts: new setting, default 15 min. `main/sound.c/h`, `main/app_main.c`,
  `main/webcfg.c`, `main/settings.c/h`, `main/alarm_config.h`.
- **Idle view: the IP sat on the VOC reading.** IP moved from +126 to +140;
  the battery/USB indicator from +148 to +162 (owner asked for it lower; it
  also sat on the charts' band) and the status message line down with it.
  `main/ui.c`.
- **Restore accepted any JSON file.** Backups now carry
  `"backup_of":"monitor-sen66"` and the firmware version; the panel refuses
  a file that has neither the marker nor the keys of an older backup, and
  asks before restoring. `main/webcfg.c`.
- **The Tapo password looked saved and revealable** after saving: the
  firmware never sends it back, it was the browser's password manager
  filling in the saved login. The two Tapo fields now stay read-only until
  clicked, which stops the autofill. `main/webcfg.c`.
- Two Spanish log lines translated ("connected, IP", "PMU present").
  `main/net.c`, `main/pmu_axp2101.c`.
- `display.c` built with warnings when `DISPLAY_PSRAM_BUFFER` was 0; the
  staging code is now compiled only when used.

#### Added

- **Alarm banner names the cause** ("CO2 high: 1250 ppm", "VOC jump: 312",
  "+N" for other active rules), on two lines with "tap to silence"; the web
  panel's Alarm card shows it too. `main/app_main.c`, `main/ui.c/h`,
  `main/i18n.c/h`, `main/webcfg.c`.
- **Units on/off** ("Show units on the screen", web panel, default on):
  hides every unit on the screen; the web panel keeps its units.
  `main/settings.c/h`, `main/ui.c/h`, `main/webcfg.c`, `sim/main.c`.
- **Minimum brightness** (web panel, default 10 of 255): the Brightness
  slider cannot go below it, and a saved brightness is raised to it. The
  owner's screen looked dead after upstream's brightness of 1 carried over.
  The dimmed brightness is not limited. `main/settings.c/h`, `main/webcfg.c`.
- **NOx diagnostic**: the web panel shows the SEN66's raw VOC and NOx ticks
  (command 0x0405, read every 5 s). NOx stayed at index 1 even next to a
  lighter flame; a working gas pixel's raw ticks wobble constantly, a dead
  one stays flat. `main/sen66.c/h`, `main/app_main.c`, `main/webcfg.c`.
- `sim/headless_sdl.h` and `sim/build_headless.sh`: builds the simulator
  without SDL and saves captures (including the alarm banner layer), so the
  screen layout can be checked on a machine with no display or SDL.

#### Changed

- Temperature's unit on the screen is drawn at 16 px: a 14 px capital "C"
  next to 22 px digits read as a lowercase "c". `main/ui.c`.
- Web panel: "Right now" lists PM1.0, PM2.5, PM4.0, PM10 in size order and
  prints each reading with its decimals (1.0 instead of 1); the "?" help
  buttons are larger and brighter and sit next to the reading's name.
  `main/webcfg.c`.
- `APP_VERSION` is `1.7.3-fork.6`.
- Settings: three fields appended at the end (`brightness_min`,
  `alarm_quiet_min`, `show_units`); older settings load with their defaults.

### [1.7.3-fork.5] - 2026-12-09

Small batch on top of fork.4. Still never built or flashed.

#### Changed

- **Units next to every reading on the screen.** *Why:* the owner noticed the
  idle view and the page minis showed bare numbers ("20" instead of "20 C").
  The ring pages already had the unit under the big number; now the idle
  view's nine values (and its noise value, hidden while the microphones are
  off), the summary's four minis and the PM page's PM1.0/PM4.0/PM10 all show
  the number with a smaller grey unit beside it, e.g. `21.3 C`, `612 ppm`,
  `8.4 ug/m3`, `97 idx`. The summary minis used to carry the unit in the name
  label ("CO2 ppm"); the name is now just the name. Done with one helper,
  `value_unit_create()`: a flex row sized to its content, so the pair stays
  centred as the number changes width. ASCII only, as before (the fonts have
  no degree sign or micro sign). `main/ui.c`.
- **Readings of 100 or more drop their decimal** on screen (`fmt_value`).
  *Why:* PM numbers like `123.4` plus `ug/m3` would collide on the PM page,
  and a tenth is far below the sensor's PM accuracy (+-5 ug/m3 +5 %). MQTT and
  the web panel are unchanged. `main/ui.c`.
- **Web panel:** VOC and NOx show "index" as their unit in "Right now"; the
  History chart labels its top value and the range text with the unit (PM4.0
  was missing from the unit table and would have shown "undefined").
  `main/webcfg.c`.
- **Install guide: new "Simulator" and "Automatic checks" parts** (the
  docx in the delivery zip). *Why:* the owner did not know how to run the
  simulator. On Windows 11 the route is WSL (Ubuntu) with `build-essential`,
  `cmake` and `libsdl2-dev`, building from `/mnt/c/...` after one Windows
  `idf.py build`.
- **`.gitattributes`** (new): `*.sh` and `*.py` keep LF line endings, so
  `test/host/run.sh` and `fake_tapo_plug.py` still run in WSL after a clone
  with Git for Windows' default CRLF conversion.
- `sim/main.c`: the usage text said `--page 0-4`; there are six pages, 0-5.
- `APP_VERSION` is `1.7.3-fork.5`.
- `test/host/lvgl_sig/lvgl.h`: added the LVGL 9 flex and `pad_column`
  signatures so the ui.c type check covers the new helper.

### [1.7.3-fork.4] - 2026-12-09

Fourth batch. Still never built or flashed. The owner has now run UPSTREAM
1.7.3 on the real device (screen, touch, SEN66, fan and speaker all work).

#### Changed

- **Screen buffer moved to PSRAM, sent through small internal DMA strips.**
  LVGL now draws into a full-height buffer in PSRAM (about 424 KB of the 8 MB)
  instead of an internal DMA buffer of up to 144 KB. Because SPI DMA cannot
  read PSRAM (upstream tried it: transmit failure and watchdog), a wrapper
  around the panel's `draw_bitmap` copies each flush to the panel in 16-row
  strips through two internal DMA buffers (about 29 KB in total), copying the
  next strip while the previous one is sent. ESP-IDF's SPI panel I/O waits for
  queued colour transfers before every window command, which is what makes
  reusing the two slots safe. *Why:* frees roughly 60 KB of internal RAM
  (only ~42 KB was left after boot), which the planned Bambu Cloud TLS
  connection will need. Same technique as PrintSphere's driver for this board.
  If the old path is needed, set `DISPLAY_PSRAM_BUFFER` to 0 in
  `main/display.c`; it also falls back automatically if the strips cannot be
  allocated. Risk: drawing into PSRAM is slower than internal RAM; the owner
  will report if the screen feels slower. `main/display.c`.
- **Dynamic CPU frequency scaling** (80-240 MHz, light sleep off) via
  `esp_pm_configure()` and `CONFIG_PM_ENABLE`. Saves power when idle. Little
  effect while the I2S channels are enabled (the microphones and the speaker
  clocks keep the clock at maximum), more once the microphone path is
  switched off. `main/app_main.c`, `sdkconfig.defaults`,
  `main/CMakeLists.txt`.
- **Microphones off** (new build switch `FEATURE_MICROPHONE` in
  `main/fork_features.h`, set to 0). *Why:* the owner has no use for the sound
  meter. With it off: `mic_init()` is not called; the I2S receive channel is
  not created; the transmit channel runs only while a sound plays (upstream's
  behaviour before the sound meter existed), so the CPU clock can scale down
  between alerts; the noise page is hidden (bit 5 of `pages_mask` masked at
  boot, falling back to the summary page if nothing else is enabled); the
  idle view hides its noise value (`ui_config_t.show_idle_noise`); Home
  Assistant gets no noise sensor; the web panel drops noise from "Right now",
  the alarm table, the History metrics, the visible-pages list and the noise
  calibration field. Settings keep the noise fields, so switching it back on
  restores everything. Files: `main/fork_features.h` (new), `main/sound.c`,
  `main/app_main.c`, `main/ui.c`, `main/ui.h`, `main/ha_mqtt.c`,
  `main/webcfg.c`, `test/host/pagetest.js`. The header is not called
  `features.h` because that name shadows glibc's and newlib's own header
  (the host build broke on it, which is how it was found).
- `APP_VERSION` is `1.7.3-fork.4`.
- New host test `test/host/harness_stage.c` (run by `test/host/run.sh`):
  500 random flush areas through the real staging code to a fake panel.

#### Verification status

- Host test passes: every pixel arrives unchanged, strips are at most 16
  rows, 2 px aligned, and consecutive strips use different buffers.
- Not compiled for the device, not run on it. The staging wrapper follows `esp_lcd_panel_t` as
  defined in ESP-IDF 5.5 and the waiting behaviour of
  `esp_lcd_panel_io_spi.c` 5.5, both read from the ESP-IDF source.
- Check on the device: the boot log line "LVGL buffer in PSRAM" and the free
  internal heap in "boot complete" (expect roughly 60 KB more than before);
  no green lines or tearing at strip edges; animations and page swipes as
  smooth as on upstream.

### [1.7.3-fork.3] - 2026-12-08

Third batch, same day, still never built or flashed.

#### Added

- **Fan smart plug control (TP-Link Tapo, e.g. P100) from the web panel.**
  A "Fan plug" card with **Fan on**, **Fan off** and **Check**
  (`POST /api/tapo?do=on|off|status`, JSON reply `{ok, on, msg}`), and a
  "Fan smart plug (TP-Link Tapo)" section in the settings form (plug IP,
  TP-Link account email and password; settings `tapo_host`, `tapo_user`,
  `tapo_pass`, appended to `settings_t`; the password is only in backups made
  "with passwords"). Talks to the plug directly over the local network with
  the KLAP v2 protocol, as implemented by python-kasa: a fresh handshake per
  press, the command, then a read-back of the plug's real state. Nothing
  switches the plug automatically. *Why:* the owner wants to switch the
  printer's inline fan from the same panel. Asked whether it was easy: the
  code is moderate (about 400 lines), but the protocol is reverse-engineered
  and TP-Link has changed it before; newer firmware on some models (P110
  1.4.x, late 2025) moved to "TPAP", which this does not implement, and then
  the panel reports that the plug refused the handshake.
- **Host test for the plug code:** `test/host/fake_tapo_plug.py`, an
  independent Python implementation of a KLAP plug (it also verifies request
  signatures), run against the real `tapo.c` and `tapo_klap.c`; plus a
  POSIX-socket stand-in for `esp_http_client` and an mbedtls stand-in over the
  system's libcrypto. Cases: on/off/status ten times (both signs of sequence
  number), wrong password, plug refusing the handshake, unreachable plug,
  blank-credential fallback.
- **`docs/FORK_TEST_PLAN.md`**: the owner's ordered device checklist, with
  what to send back at each step.

#### Changed

- **Power indicator on screen:** when plugged in, the battery level icon is
  followed by a lightning bolt (charging) or a plug (full or paused) *instead
  of* the percentage; on battery it shows the level icon and the percentage.
  *Why:* the owner's choice, so plugged-in and on-battery are told apart at a
  glance. The web panel still shows the percentage.
- `max_uri_handlers` raised from 16 to 20 (16 routes now in use).
- `main/CMakeLists.txt`: new sources `tapo.c`, `tapo_klap.c`; requires
  `esp_http_client` and `mbedtls`.
- The host test's cJSON stand-in now handles nested objects and booleans.
- `APP_VERSION` is `1.7.3-fork.3`.

#### Fixed

- **Brightness never changed** (upstream bug, reported by the owner on the
  real device running upstream: moving the web slider from 1 to 255 made no
  difference). In QSPI mode the CO5300 panel only accepts commands wrapped as
  `(0x02 << 24) | (cmd << 8)`; `display_set_brightness()` sent a bare `0x51`
  with `esp_lcd_panel_io_tx_param()`, which the panel ignores. Now wrapped
  (as PrintSphere's driver for the same board does), with brightness control
  (`0x53`, BCTRL) enabled once, and the command sent under the LVGL port lock
  because the web server calls it from another task. This also makes the
  dimmed brightness work. `main/display.c`. Not yet tested on the device.
- **Settings save vs weekly fan clean:** `POST /api/settings` publishes a
  copy of the settings taken before parsing; if the weekly fan clean stored a
  new `last_fan_clean` in between, the POST overwrote it and the next clean
  came a week early. It now keeps the live value.

#### Files

- **New:** `main/tapo.c`, `main/tapo.h`, `main/tapo_klap.c`,
  `main/tapo_klap.h`, `docs/FORK_TEST_PLAN.md`,
  `test/host/fake_tapo_plug.py`, `test/host/harness_tapo.c`,
  `test/host/http_client_sock.c`, `test/host/mbedtls_shim.c`,
  `test/host/stubs/esp_http_client.h`, `test/host/stubs/esp_random.h`,
  `test/host/stubs/mbedtls/{aes,sha1,sha256}.h`.
- **Changed:** `main/settings.h`, `main/webcfg.c`, `main/ui.c`,
  `main/display.c`, `main/CMakeLists.txt`, `main/version.h`, `test/host/run.sh`,
  `test/host/harness_web.c`, `test/host/pagetest.js`,
  `test/host/stubs/cJSON.h`, `test/host/stubs/cjson_stub.c`, `README.md`,
  `CLAUDE.md`.

#### Verification status

- **Passed on a PC** (`test/host/run.sh`): all earlier checks plus the Tapo
  cases above, the `/api/tapo` reply's JSON escaping, the panel's Fan plug
  buttons in the mock DOM, and the settings fuzz with the new fields.
- **Not done:** a real plug, a real build (`tapo.c` uses ESP-IDF's
  `esp_http_client` and mbedtls APIs as remembered for ESP-IDF 5.x; the host
  test uses stand-ins written to the same signatures), the device.

### [1.7.3-fork.2] - 2026-12-08

Second batch, made the same day as fork.1 and before fork.1 was ever built or
flashed. Nothing from fork.1 is on a device yet, so its settings layout could
be replaced without a migration.

#### Added

- **Alarm rule table in the web panel.** One row per reading (PM1.0, PM2.5,
  PM4.0, PM10, humidity, temperature, VOC, NOx, CO₂, noise) with an enable
  checkbox, an alert level and a re-arm level, and a **?** button whose hover
  text (and, on tap, a help box under the table) gives the suggested values
  and the reasoning. Defaults: CO₂ 1200/1000 ppm, PM2.5 35/25 µg/m³ and VOC
  250/150 on; the rest off with suggested values (see the README). *Why:* the
  owner wanted to choose which sensors trigger the alarm and at what level,
  with guidance, instead of three hard-wired alarms. The defaults and limits
  live in one table (`k_limits` in `main/alarm.c`) that the panel reads from
  `GET /api/settings` (`rules` array), so the help text cannot drift from the
  firmware.
- **Alarm sound settings in the web panel:** beep length, gap, tone,
  auto-silence time and the snooze box default, stored in the settings and
  applied at boot (`sound_ring_config()`). `alarm_config.h` now holds the
  defaults and the accepted ranges. *Why:* requested; they were compile-time
  constants.
- **VOC jump alert has its own on/off** (`alarm_voc_rise_en`) instead of
  being tied to the VOC threshold alert.
- **USB power indicator.** On screen: a plug symbol when on USB without a
  battery (previously nothing was shown), and a plug next to the battery level
  when on USB but not charging. In the web panel: a power badge in the header
  (battery level, charging bolt, plug) and a **Power** row in "Right now".
  `GET /api/state` now reports `usb` whenever the PMU answers, not only when a
  battery is present. *Why:* requested; a device on USB with no battery showed
  no power state at all.
- **Host check suite** `test/host/run.sh`: compiles the real `webcfg.c`,
  `settings.c`, `alarm.c`, `air.c` and `history.c` against stubs and checks
  settings GET/POST, backup round trip, upstream backup keys, the NVS
  migration and `/api/state`; runs `alarm_check()` (extracted from
  `app_main.c`) through alarm scenarios; runs the panel's JavaScript against a
  mock DOM; and type-checks `ui.c` against hand-written LVGL 9 signatures.
  *Why:* this environment has no ESP-IDF, LVGL or SDL, so these are the
  strongest checks available here, and the next person can rerun them.

#### Changed

- **Settings layout:** fork.1's `alarm_voc_*` and `alarm_pm*` fields are
  replaced by `alarm_rule[AIR_METRIC_COUNT]` (`{enabled, on, off}` per
  metric), `alarm_voc_rise_enabled`, `alarm_voc_rise`, `alarm_voc_rise_min`,
  `alarm_beep_on_ms`, `alarm_beep_off_ms`, `alarm_beep_hz`, `alarm_ring_s`,
  `alarm_snooze_min`, still appended after upstream's last field. **Upstream
  settings migrate:** a saved blob that ends before the rule table gets its
  CO₂ rule from upstream's `alarm_enabled`/`alarm_co2_ppm`/`alarm_clear_ppm`;
  the other rules take their defaults. `settings_save()` writes the CO₂ rule
  back into those legacy fields, so going back to upstream firmware keeps the
  CO₂ alarm as configured. All alarm fields are sanitised on load and before
  saving (`settings_sanitize_alarms()`).
- **`alarm_check()` in `app_main.c` is generic:** it loops over the rule
  table. The NOx index's warm-up zeros are now ignored like the VOC index's,
  so a fan clean cannot clear an active NOx or VOC alarm.
- **Re-arm validation** moved into `alarm_rule_sanitize()` (pure, tested): it
  clamps to the reading's range, rounds to its display precision (0.1 for PM,
  temperature and humidity) and, if re-arm is not below alert, lowers it by
  the default gap for that reading. Previously each alarm had its own ad-hoc
  rule in `webcfg.c`.
- **Screen refresh does less work** (`main/ui.c`). LVGL redraws an object
  every time its text or a style is set, even to the same value, and
  `ui_update()` set every label on every page once a second. New helpers
  (`label_text()`, `text_color()`, `arc_color()`) skip calls that would not
  change anything; the big value is only re-aligned when its text changes;
  and the five charts (60 points each) are rebuilt when the history starts a
  new minute slot or every 10 s, instead of every second. *Why:* the owner
  asked whether redrawing every second was wasteful; it was, mostly for the
  charts, whose data only changes once a minute. Intended to be invisible:
  same values, same layout.
- `GET /api/settings` and the backup are built in a 4 KB heap buffer (they
  outgrew the stack buffers; truncation is detected and reported as an error
  instead of sending broken JSON). `POST /api/settings` accepts bodies up to
  4 KB (was 2 KB).
- `get_num()` in `webcfg.c` uses `strtod` and ignores non-numeric text
  instead of turning it into 0 (`atof`).
- Numeric POST values for the new fields are clamped before converting to
  unsigned types (`num_u16()`); a negative double cast to `uint16_t` is
  undefined behaviour in C.
- `ui_set_status()` takes a new `usb` argument (`main/ui.h`, `app_main.c`,
  `sim/main.c`).
- `APP_VERSION` is `1.7.3-fork.2`.

#### Fixed

- **The backup now includes `page_dwell_s`** (upstream never wrote it, so a
  restore reset it).
- The OTA log line was still half Spanish ("OTA a ...") and printed a
  `size_t` with `%d`; now English with `%u`.
- **`POST /api/settings` no longer writes unvalidated values into the live
  settings.** It used to parse straight into the settings the sensor task
  reads every second, then fix the re-arm levels afterwards, so for a moment
  an alarm could see re-arm above alert (trigger and clear in the same
  second). It now parses into a copy, validates it and publishes it in one go.
  The window was milliseconds and the device restarts right after, so this
  was unlikely to be audible, but it was wrong.
- **Garbage numbers in `POST /api/settings` can no longer cause undefined
  behaviour** (upstream bug, found by the new fuzz test). `NaN`, `inf` or a
  huge value for `brightness`, `screen_timeout_s` or `page_dwell_s` was cast
  straight to an unsigned integer, which is undefined in C. Non-finite numbers
  are now ignored, those two timeouts are clamped to 0-65535, and
  `temp_offset` to ±50 °C (it used to wrap around for absurd values). The
  panel's own form never sends such values; a hand-edited backup or a script
  could.

#### Reviewed and deliberately not changed

- **The battery indicator stays at the bottom of the ring** (y = +148) and
  was not moved to the top right as asked. On a 466 px round panel the
  corners are not visible, and the top of the ring already holds the clock
  (y = -146) and network status (y = -124); the free half-width at the clock's
  height is only about 83 px. Moving it is a layout change that needs the
  simulator to check, which was not available. Open item in `CLAUDE.md`.
- **No large refactor of `ui.c`.** It cannot be compiled or viewed here, so a
  structural rewrite would risk exactly the bugs the owner asked to avoid. Only
  the redraw changes above were made, and they keep every call site's logic.
- The alarm banner still sits at y = -80 over the top of the big number;
  listed as an open item, as requested.

#### Files

- **Code:** `main/alarm.c`, `main/alarm.h` (rule table), `main/alarm_config.h`
  (defaults and limits), `main/settings.c`, `main/settings.h`,
  `main/sound.c`, `main/sound.h` (`sound_ring_config`), `main/app_main.c`,
  `main/webcfg.c`, `main/ui.c`, `main/ui.h`, `sim/main.c`, `main/version.h`.
- **Tests:** `test/test_alarm.c` (rule table cases), new `test/host/`
  (`run.sh`, harnesses, `pagetest.js`, `stubs/`, `lvgl_sig/`).
- **Docs:** `README.md`, `CLAUDE.md`.

#### Verification status

- **Passed on a PC** (`test/host/run.sh`): everything listed under "Host
  check suite" above, plus a fuzz of `POST /api/settings` (1,068 bodies:
  every key with garbage values such as `NaN`, `inf`, `1e9`, text and empty
  strings, plus random mixes) under AddressSanitizer and UndefinedBehaviorSanitizer,
  asserting the stored alarm settings are always valid; and a check that
  sanitising a rule twice changes nothing the second time. In particular the browser-style form POST (all values
  as strings, unticked checkboxes as 0) is accepted and sanitised; a settings
  blob cut off before the rule table migrates the CO₂ alarm; a backup restores
  to identical settings; the panel's tooltips show the firmware's defaults.
  The host suite also caught one real bug before it shipped: the alarm-sound
  `?` button had a different id from the one the script looked up, which
  would have aborted the settings form's loading script and left the form empty; saving that empty form would have blanked the WiFi network name and MQTT broker (those fields are copied even when empty).
- **Not done:** `idf.py build`, the simulator, a real browser, the device.
  `ui.c` was only checked against hand-written LVGL signatures, so a
  mismatch with real LVGL 9.2 (for example in `lv_obj_get_style_text_color`
  or the `lv_color_t` field names used by `same_color()`) would only show up
  in the real build.

### [1.7.3-fork.1] - 2026-12-08

#### Why this fork exists

The device is used to monitor a room with a Bambu Lab X2D 3D printer printing
ABS, vented through a window. The goal is to know whether the fume extraction
works and to be warned when it does not. Upstream only alerts on CO₂, which
does not track printer fumes; the VOC index does. The fork also translates
the project to English for its owner.

#### Added

- **VOC threshold alert with hysteresis** (default: alert at 250, re-arm at
  150). *Why:* VOCs (styrene from ABS) are the main fume signal; the CO₂ alert
  does not see them.
- **VOC jump alert**: triggers when the VOC index rises a set number of points
  above its lowest value within a time window (default: 100 points in 10
  minutes); beeps once and re-arms quietly when the rise falls below half.
  *Why:* the Sensirion VOC index is relative to the room's learned baseline,
  so a sudden change catches a leak earlier and more reliably than an
  absolute threshold; a "cleared" tone would be misleading because the air may
  still be bad when the jump settles.
- **PM2.5 threshold alert with hysteresis** (default: alert at 35, re-arm at
  25 µg/m³). *Why:* backup signal; PM2.5 mass misses most ultrafine printer
  particles, so it is not relied on.
- **Repeating alarm with silence, auto-silence and snooze.** Any trigger
  (CO₂, VOC, VOC jump, PM2.5) starts a ring of 0.5 s beeps with 0.5 s gaps
  that stops when silenced from the web panel (`POST /api/silence`) or by
  touching the screen, after 30 s, or when all threshold alarms are back to
  normal (then the "all clear" tone plays). A red "ALARM - tap to silence"
  banner is shown on LVGL's top layer while ringing (translated in all three
  languages) and the screen is woken. A snooze (`POST /api/snooze?min=N`,
  default 60, max 1440, 0 cancels; RAM only) keeps alerts quiet but logged. A
  "Test alarm" button (`POST /api/beep?alarm=1`). `GET /api/state` adds
  `ringing` and `snooze_s`. *Why:* upstream's single 0.4 s double beep is
  easy to miss even in the room, but an alarm must not ring indefinitely when
  nobody is home, and intentional printing needs a way to keep it quiet. All
  timings are constants in the new `main/alarm_config.h`. The cadence avoids
  the smoke-alarm "temporal-3" pattern.
- Alert behaviour common to all alarms: VOC readings of 0 (Sensirion's
  algorithm warming up for ~45 s after power-on or a fan clean) are treated as
  no reading so they cannot trigger or clear an alarm.
- **New settings** (replaced by the rule table in fork.2; appended at the
  end of `settings_t`, so saved upstream configurations still load and the
  new fields take their defaults):
  `alarm_voc_enabled`, `alarm_voc_on`, `alarm_voc_off`, `alarm_voc_rise`,
  `alarm_voc_rise_min` (1-10), `alarm_pm_enabled`, `alarm_pm25_on`,
  `alarm_pm25_off`. Exposed in the web panel form, `GET/POST /api/settings`
  and the backup JSON, with validation that each re-arm level is below its
  alert level.
- **History chart in the web panel** (any metric, 1-24 h, refreshed every
  minute, drawn on a `<canvas>` with no external libraries because the setup
  portal has no internet) and **CSV export** via
  `GET /api/history?span=<minutes>[&download=1]`, streamed in chunks from the
  existing 24 h in-RAM history. *Why:* to compare print sessions against
  background levels without needing Home Assistant.
- **Host unit test** `test/test_alarm.c` for the alarm logic.

#### Changed

- **Display language defaults to English** (was Spanish). Spanish and German
  remain selectable in the web panel.
- **Default time zone is the United Kingdom** (`GMT0BST,M3.5.0/1,M10.5.0`,
  was Spain).
- **Web panel fully translated to English**: labels, hints, buttons, status
  table, JavaScript messages and server responses.
- **English user-facing strings elsewhere**: sensor status labels
  (`sen66_status_text`), overall level text shown in the web panel
  (`air_level_text`: GOOD/FAIR/MODERATE/POOR/VERY POOR), Home Assistant entity
  names ("Air quality", "Humidity", "Temperature", "Noise", "Battery", "Battery
  voltage", "Charging", "USB power"). HA `unique_id`s are unchanged, so
  existing entities are kept; only their display names change.
- **All code comments and serial log messages translated to English** in
  `main/`, `sim/`, the CMake files, `partitions.csv` and
  `sdkconfig.defaults`. Code identifiers were left as they were (a few remain
  Spanish, e.g. `alerta` in `sound.c`, `VENTANA_MS` in `mic.c`). The comment
  in `rtc_pcf85063.h` now notes that `app_main` stores UTC in the RTC, which
  contradicted the original comment.
- **Docs translated**: `README.md` (rewritten in English with fork sections),
  `docs/CABLEADO.md` (filename kept so existing links work; adds a note on
  third-party cable colours), `docs/MQTT.md`, `docs/HOMEBRIDGE.md`,
  accessory names in `docs/homebridge.json`, and `CLAUDE.md`.
  `docs/MAKERWORLD.md` (the author's Spanish listing draft) only gets a note
  pointing to the existing English `docs/makerworld-en.md`.
- `GET /api/settings` and backup JSON buffers enlarged (900 to 1400/1500
  bytes) to fit the new fields with long SSIDs and broker URIs.
- `APP_VERSION` set to `1.7.3-fork.1` so the web panel, logs and HA device
  info show that the fork is running.
- `.gitignore` ignores `_backup*/` (local working copies).

#### Fixed

- **The settings backup JSON now includes `noise_offset_db`.** Upstream's
  restore accepted it but the backup never wrote it, so a restore silently
  reset the noise calibration.

#### Reviewed and deliberately not changed

- `main/sen66.c` driver: command codes, timings, CRC-8 and value scaling were
  checked against Sensirion's reference driver (raspberry-pi-i2c-sen66) and
  ESPHome's `sen6x` component, and match. Fan clean waits 20 ms after the
  command like Sensirion's driver (ESPHome waits 10 s before reading); the VOC
  algorithm state save/restore (0x6181) is kept because it preserves the
  learned baseline across restarts.
- The Spanish and German columns of `main/i18n.c`, the pinout in `board.h`,
  the no-password web panel (upstream's documented decision) and the decision
  not to cycle the fan on battery.

#### Files

- **New:** `main/alarm.c`, `main/alarm.h`, `main/alarm_config.h`,
  `test/test_alarm.c`.
- **Features (code changes):** `main/app_main.c`, `main/settings.c`,
  `main/settings.h`, `main/webcfg.c`, `main/webcfg.h`, `main/sound.c`,
  `main/sound.h`, `main/ui.c`, `main/ui.h` (alarm banner), `main/i18n.c` and
  `main/i18n.h` (banner text), `main/CMakeLists.txt`, `main/version.h`.
- **User-facing text (string changes):** `main/air.c`, `main/ha_mqtt.c`,
  `main/sen66.c`, `main/i18n.c` (default language only), `main/webcfg.c`.
- **Comments and logs only (no code changes):** every other file in `main/`
  and `sim/`, `main/fonts/fonts.c`, `main/fonts/fonts.h`, `CMakeLists.txt`,
  `partitions.csv`, `sdkconfig.defaults`. Verified by diffing each file
  against the original with comments and string literals stripped: only the
  feature files above differ.
- **Docs:** `README.md`, `CLAUDE.md`, `docs/CABLEADO.md`, `docs/MQTT.md`,
  `docs/HOMEBRIDGE.md`, `docs/homebridge.json`, `docs/MAKERWORLD.md` (note).
- `.gitignore`.

#### Verification status

- **Tested on a PC:** the alarm logic (`test/test_alarm.c`: a jump triggers
  on time, slow drift does not, warm-up zeros are ignored, hysteresis); the
  ring/snooze functions from `sound.c` with a simulated clock (rings for 30 s
  with 30 beeps then turns the amplifier off, stops within one beep of
  silencing, does not ring while snoozed, clamps the snooze); the
  `/api/history` handler and the settings/backup JSON builders compiled with
  stubbed ESP-IDF functions (`-Wformat=2` clean, valid CSV and JSON); the pure
  modules (`air.c`, `alarm.c`, `history.c`, `i18n.c`) with `-Wall -Wextra
  -Werror`; the web panel JavaScript syntax-checked and run against sample
  data in Node.
- **Not yet done:** an `idf.py build` (no ESP-IDF was available), checking
  the alarm banner in the simulator (no SDL/LVGL was available), flashing,
  testing on the device, checking the panel in a real browser, and loading a
  settings blob saved by upstream 1.7.3 (expected to work because the new
  fields are appended).

#### Known limitations and follow-ups

- The web panel history lives in RAM and is lost on restart.
- Merging future upstream changes will be manual: translating the comments
  touched most lines in most files, so git will report many conflicts.
- README screenshots (`docs/img/`) still show the Spanish UI; regenerate with
  the simulator (`--lang en`) if wanted.
- Touch-to-silence works by watching LVGL's inactivity timer, so plugging
  in USB while the alarm rings (which wakes the screen) also silences it.
- The banner sits at y = -80 and partly covers the large number on the
  CO₂/PM/noise pages while ringing; check how it looks on the real panel.
- Ideas discussed but not implemented: controlling the inline fan's smart plug (TP-Link Tapo P100, local
  KLAP protocol) from the device, and Matter support for Alexa.
