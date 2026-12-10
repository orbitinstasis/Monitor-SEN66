# Fork test plan (owner's checklist)

Ordered steps to take this fork from "written and host-tested" to "verified
on the device". Each step says what to do and **what to send back** to the
assistant reviewing it. Do them in order: a later step is not worth doing if
an earlier one fails.

**Tools, in one paragraph.** This firmware is built with **ESP-IDF**,
Espressif's own C toolkit for ESP32 chips. It is *not* ESPHome (a different,
YAML-based system), so ESPHome tutorials do not apply. To build you need
ESP-IDF 5.5 (it brings its own compiler, Python environment and the
`idf.py` command), git, and a USB-C **data** cable (some cables are
charge-only). The simulator additionally needs CMake, a C compiler and SDL2.
A step-by-step install walkthrough for your operating system is an open item
in `CLAUDE.md`: ask for it before step 2, saying which OS your personal
machine runs.

How to copy a log: everything `idf.py` prints is text in the terminal; select
and copy it, or add `| tee log.txt` to the command to save it to a file.
Leave the serial monitor with **Ctrl+]**.

---

### 1. Host checks (PC only, 1 minute)

Do: on Linux, macOS or WSL, from the repo folder: `test/host/run.sh`
(needs gcc, python3 with the `cryptography` package, and node).

Send back: the last 10 lines. Expected: `ALL HOST CHECKS PASSED`.

### 2. Build

Do: `idf.py set-target esp32s3` (once), then `idf.py build`.

Send back: if it fails, everything from the first line containing `error:`
down to about 30 lines after it. If it works, the line that starts with
`Project build complete` and the size summary above it. Expect fixes here:
this code has never been compiled by the real toolchain.

### 3. Flash and boot log

Do: plug the board in by USB, find its port (`/dev/cu.usbmodem...` on macOS,
`/dev/ttyACM0` on Linux, `COM3` or similar on Windows), then
`idf.py -p PORT flash monitor`.

Send back: the log from power-on up to the line `boot complete (free internal
heap: ... KB ...)`, especially that number, and any line starting `E ` (error)
or containing `abort` or `Guru Meditation`.

### 4. First setup

Do: the screen shows a WiFi network `SEN66-XXXXXX`. Join it from your phone,
open http://192.168.4.1, enter your WiFi, save.

Send back: whether it joined your WiFi and the IP address the screen shows.

### 5. Screen check

Do: swipe through every page. Look at the bottom of the ring for the power
icon: on USB with no battery a plug; with a battery fitted, the battery level
plus a bolt (charging) or plug (full) while plugged in, or the percentage when
unplugged.

Send back: a photo of each page, and anything clipped, overlapping, frozen
(a value that never changes) or in Spanish.

Also: in the web panel move the Brightness slider from low to high. The
screen should change brightness as you drag (upstream never did; fixed in
fork.3). Send back whether it does.

### 6. Sensor sanity (after 10-15 minutes)

Do: compare with what you know: temperature against a room thermometer; CO2
around 420 ppm with the window open for a few minutes; light an incense stick
nearby and watch PM2.5 rise; VOC should drift towards about 100 over the
first hours (it learns the room).

Send back: the numbers you saw and what you compared them with.

### 7. Web panel

Do: open http://IP-FROM-STEP-4 in a browser. Check the "Sound alert" table
has ten rows and the `?` buttons show help. Change one value (say, the CO2
alert to 1300), press Save, wait for the restart, reload: is it still 1300?
Then set it back.

Send back: a screenshot of the panel, and whether the value stuck.

### 8. Alarm

Do: in the Alarm card press **Test alarm**. Press **Silence alarm**. Test
again and **touch the screen** to silence. Test again and do nothing: it
should stop by itself after 30 s. Try **Snooze**, then Test alarm (should stay
quiet), then Cancel snooze. Change beep length/gap/tone in "Alarm sound",
save, Test alarm again.

Send back: which of these worked, and whether the tone is loud enough.

### 9. A real trigger

Do: temporarily set the CO2 alert to 500 and re-arm to 450, save. Breathe
near the sensor or wait: it should ring and show the red banner. Then put
the values back.

Send back: a photo of the screen while the banner shows (needed for the
"banner covers the number" item), and the serial log lines containing
`alert`.

### 10. History and CSV (after an hour or more)

Do: in the History card pick a metric and period; press Download CSV.

Send back: a screenshot of the chart and the CSV file.

### 11. Backup and restore

Do: Backup > Download. Change something harmless (brightness), save. Restore
from the file.

Send back: whether the change was undone.

### 12. Fan smart plug (Tapo)

First check the plug speaks the protocol this firmware uses, from your PC
(no monitor needed): `pip install python-kasa`, then
`kasa --host PLUG_IP --username YOUR_TAPO_EMAIL --password YOUR_TAPO_PASSWORD state`.
In the Tapo app: note the plug's **firmware version** (device settings > Device
info), turn on **Me > Tapo Lab > Third-Party Compatibility**, and consider
turning off automatic firmware updates for this plug. Give the plug a fixed
IP in your router.

Then in the panel: fill in "Fan smart plug (TP-Link Tapo)" (IP, email exactly
as in the app, password), Save, and use **Check**, **Fan on**, **Fan off** in
the Fan plug card.

Send back: the plug model and firmware version; the output of the `kasa`
command (or its error); the message the panel shows for each button; and the
serial log lines containing `tapo`. If kasa says the device uses `TPAP`, this
firmware cannot control it (see the README).

### 13. Battery (only if one is fitted)

Do: unplug USB, then plug it back.

Send back: photos of the power icon in both states.

### 14. Units on every reading (fork.5)

Do: look at the summary page, the PM page and the idle view (leave it alone
until it appears).

Send back: a photo of each. Check that every number has its unit beside it
(C, %, ppm, ug/m3, idx), that nothing overlaps or touches the ring, and on
the PM page that the chart line still passes behind the three small values.
If you can, also photo the PM page while printing ABS (bigger numbers are the
tight case).

### Optional: settings migration from upstream firmware

Only relevant if you ever ran the original (upstream) firmware on this board
and want its saved settings kept. Not needed for a board that has only ever
run this fork. Steps are in `CLAUDE.md` (open item "Settings migration").
