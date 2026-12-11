#include "webcfg.h"
#include "bambu.h"
#include "display.h"
#include "ha_mqtt.h"
#include "net.h"
#include "pmu_axp2101.h"
#include "sound.h"
#include "tapo.h"
#include "ui.h"
#include "sen66.h"
#include "settings.h"
#include "version.h"
#include "alarm.h"
#include "alarm_config.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "webcfg";

// Turns a numeric #define into a string literal, so alarm_config.h values can
// be pasted into the page.
#define WEB_STR_(x) #x
#define WEB_STR(x) WEB_STR_(x)

static httpd_handle_t s_server;
static webcfg_sample_fn s_get_sample;
static webcfg_recal_fn s_recal_request;
static webcfg_recal_status_fn s_recal_status;
static webcfg_fan_fn s_fan;
static webcfg_fanclean_fn s_fanclean;
static webcfg_history_fn s_get_history;
static webcfg_reason_fn s_alarm_reason;   // fork.6
static void (*s_bright_restore)(void);    // fork.9.1
static webcfg_gas_raw_fn s_gas_raw;       // fork.6
static bool (*s_sleep)(void);            // fork.10

void webcfg_set_fan(webcfg_fan_fn fn) { s_fan = fn; }
void webcfg_set_fan_clean(webcfg_fanclean_fn fn) { s_fanclean = fn; }
void webcfg_set_history(webcfg_history_fn fn) { s_get_history = fn; }
void webcfg_set_brightness_restore(void (*restore)(void)) { s_bright_restore = restore; }
void webcfg_set_sleep(bool (*request)(void)) { s_sleep = request; }

void webcfg_set_diag(webcfg_reason_fn reason, webcfg_gas_raw_fn gas_raw)
{
    s_alarm_reason = reason;
    s_gas_raw = gas_raw;
}

void webcfg_set_co2_recal(webcfg_recal_fn request, webcfg_recal_status_fn status)
{
    s_recal_request = request;
    s_recal_status = status;
}

// ------------------------------------------------------------------- page
// A single page, no external dependencies (there is no internet in the portal).
static const char k_page[] =
"<!doctype html><html lang=en><meta charset=utf-8>\n"
"<meta name=viewport content='width=device-width,initial-scale=1'>\n"
"<title>Monitor SEN66</title><style>\n"
"*{box-sizing:border-box}\n"
"body{margin:0;padding:16px;font:15px/1.55 system-ui,sans-serif;background:#0f172a;color:#e2e8f0;max-width:720px;margin-inline:auto}\n"
"h1{font-size:21px;margin:0 0 2px}\n"
"h2{font-size:13px;margin:24px 0 8px;color:#94a3b8;text-transform:uppercase;letter-spacing:.07em}\n"
".card{background:#1e293b;border-radius:14px;padding:16px;margin-bottom:12px}\n"
"label{display:block;margin:12px 0 4px;color:#cbd5e1;font-size:14px}\n"
"label:first-child{margin-top:0}\n"
".hint{color:#64748b;font-size:12.5px;margin-top:4px}\n"
"input,select{width:100%;padding:9px 10px;border-radius:9px;border:1px solid #334155;background:#0f172a;color:#e2e8f0;font-size:15px}\n"
"input[type=range]{padding:0;border:0;background:0;height:26px}\n"
"input[type=checkbox]{width:auto;margin:0 8px 0 0;transform:scale(1.25)}\n"
"button{margin-top:14px;padding:11px 18px;border:0;border-radius:9px;background:#2563eb;color:#fff;font-weight:600;font-size:15px;cursor:pointer}\n"
"button.alt{background:#334155}\n"
"button:hover{filter:brightness(1.12)}\n"
".grid{display:grid;grid-template-columns:1fr 1fr;gap:12px}\n"
"@media(max-width:540px){.grid{grid-template-columns:1fr}}\n"
"table{width:100%;border-collapse:collapse}\n"
"td{padding:6px 0;border-bottom:1px solid #334155}\n"
"td:last-child{text-align:right;font-variant-numeric:tabular-nums;font-weight:600}\n"
"tr:last-child td{border-bottom:0}\n"
".ok{color:#22c55e}.warn{color:#facc15}\n"
"#msg{margin-top:10px;color:#facc15}\n"
".pg{display:flex;align-items:center;margin:6px 0;color:#e2e8f0;font-size:14.5px}\n"
".val{float:right;color:#94a3b8;font-variant-numeric:tabular-nums}\n"
".row{display:flex;gap:10px;flex-wrap:wrap}\n"
".row button{margin-top:0}\n"
".pw{float:right;font-size:15px;font-weight:600;color:#94a3b8;margin-top:4px}\n"
".rules th{text-align:left;font-size:12px;color:#94a3b8;font-weight:600;padding:4px}\n"
".rules td{padding:4px;font-weight:400}\n"
".rules input[type=number]{padding:6px 7px;font-size:14px}\n"
".rules .u{color:#64748b;font-size:12px}\n"
"button.q{margin:0 0 0 6px;padding:0 7px;min-width:22px;height:22px;line-height:22px;border-radius:11px;background:#64748b;color:#fff;font-size:13px;font-weight:700;vertical-align:middle}\n"
".hk{display:inline-flex;align-items:center;margin:4px 14px 4px 0;font-size:14px;color:#cbd5e1;cursor:pointer}\n"
".help{background:#0f172a;border:1px solid #334155;border-radius:9px;padding:10px;margin-top:8px;font-size:13px;color:#cbd5e1}\n"
"</style>\n"
"<h1>Monitor SEN66<span id=pw class=pw></span></h1><div id=sub class=hint></div>\n"
"\n"
"<h2>Right now</h2><div class=card><table id=st></table><div id=nhelp class=help hidden></div></div>\n"
"\n"
"<h2>Alarm</h2><div class=card>\n"
"<div id=alst style='font-weight:600'>--</div>\n"
"<div id=alwhy class=hint></div>\n"
"<div class=row style='margin-top:12px'>\n"
"<button type=button onclick=silence()>Silence alarm</button>\n"
"<button type=button class=alt onclick=\"post('/api/beep?alarm=1')\">Test alarm</button>\n"
"</div>\n"
"<div class=grid style='margin-top:12px'>\n"
"<div><label>Snooze all alerts for (minutes)</label><input id=snz type=number min=1 max=" WEB_STR(ALARM_SNOOZE_MAX_MIN) " value=" WEB_STR(ALARM_SNOOZE_DEFAULT_MIN) "></div>\n"
"<div class=row style='align-items:flex-end'>\n"
"<button type=button class=alt onclick=snooze(document.getElementById('snz').value)>Snooze</button>\n"
"<button type=button class=alt onclick=snooze(0)>Cancel snooze</button></div>\n"
"</div>\n"
"<div class=hint>An alarm beeps on and off and silences itself after <span id=rs>" WEB_STR(ALARM_RING_MAX_S) "</span> s. You can also silence it by touching the screen. After you silence it, every alert stays quiet for <span id=qm>" WEB_STR(ALARM_QUIET_DEFAULT_MIN) "</span> min (set below, under Sound alert); the all-clear tone still plays. Snooze keeps every alert quiet for that long, all-clear included (they are still logged); Cancel snooze also ends the quiet period. Both are forgotten on restart.</div></div>\n"
"\n"
"<h2>Fan plug</h2><div class=card>\n"
"<div id=tpst style='font-weight:600'>Not checked yet</div>\n"
"<div class=row style='margin-top:12px'>\n"
"<button type=button onclick=\"tapo('on')\">Fan on</button>\n"
"<button type=button class=alt onclick=\"tapo('off')\">Fan off</button>\n"
"<button type=button class=alt onclick=\"tapo('status')\">Check</button>\n"
"</div>\n"
"<div class=hint>Switches the TP-Link Tapo smart plug that powers the inline fan. Set the plug up below (Fan smart plug). Nothing switches it automatically. Each press takes a second or two; up to about 10 s if the plug does not answer.</div></div>\n"
"\n"
/* fork.10: Bambu printer monitoring, phase 1a (approved mockup minus the
   filament percentages, the fan automation and the chimes) */
"<h2>Printer: right now</h2><div class=card>\n"
"<button type=button class=alt style='float:right;margin:0 0 0 8px' onclick=prRefreshNow()>Refresh</button>\n"
"<div style='display:flex;align-items:center;gap:14px;flex-wrap:wrap'>\n"
"<div id=prring style='width:64px;height:64px;border-radius:32px;background:#334155;display:none;align-items:center;justify-content:center'><div id=prpct style='width:48px;height:48px;border-radius:24px;background:#1e293b;display:flex;align-items:center;justify-content:center;font-weight:700;font-size:14px'></div></div>\n"
"<div style='flex:1 1 260px;min-width:0'><div id=prst style='font-weight:600;font-size:17px'>--</div><div id=prsub class=hint></div></div></div>\n"
"<table id=prtab style='margin-top:12px'></table></div>\n"
"\n"
"<h2>Printer: settings</h2><div class=card>\n"
"<div class=pg><input type=checkbox id=prm onchange=prDirty()><span>Printer monitoring</span></div>\n"
"<div class=hint>The master switch. Off: no connection to Bambu at all. Takes effect after Save and restart.</div>\n"
"<label>Bambu Lab account region</label><select id=prreg onchange=prDirty()><option value=0>Global (bambulab.com)</option><option value=1>China (bambulab.cn)</option></select>\n"
"<div class=pg style='margin-top:14px'><input type=checkbox id=prff onchange=prDirty()><span>Fan follows the printer</span></div>\n"
"<label>Turn the fan off this long after the print ends (minutes)</label><input id=prfd type=number min=0 max=" WEB_STR(SETTINGS_FAN_DELAY_MAX) " oninput=prDirty()>\n"
"<div class=hint>Needs the fan plug set up. The plug goes on when a print starts and off this long after it finishes, fails or is cancelled (only if the print really started). If the monitor loses contact with the printer during a print, the same countdown starts; if the printer comes back still printing, it is cancelled. Pressing Fan on/off (here or on the screen) wins until the next print starts or ends.</div>\n"
"<button type=button class=alt onclick=prSave()>Save and restart</button>\n"
"<label style='margin-top:18px'>Bambu Lab account</label>\n"
"<div id=pracct class=row style='align-items:center'></div>\n"
"<div id=prsignin>\n"
"<div class=grid><div><label>Email</label><input id=prem type=email autocomplete=off></div>\n"
"<div><label>Password</label><input id=prpw type=password autocomplete=new-password></div></div>\n"
"<div class=row style='align-items:flex-end;margin-top:10px'>\n"
"<button type=button onclick=prLogin()>Send code</button>\n"
"<div style='flex:1 1 160px'><label>Code from the email</label><input id=prcd inputmode=numeric placeholder='6 digits' autocomplete=one-time-code></div>\n"
"<button type=button onclick=prCode()>Sign in</button></div>\n"
"<div class=hint>Send code signs in with the password; Bambu then usually emails a code to finish. The password goes only to api.bambulab.com over HTTPS with the certificate checked, and is not kept: the monitor stores the access token Bambu returns. If the token expires, this card asks you to sign in again.</div></div>\n"
"<div id=prmsg class=hint style='color:#facc15'></div>\n"
"<label style='margin-top:16px'>Printer</label>\n"
"<div class=row style='align-items:center'><select id=prsel style='flex:1 1 240px;width:auto' onchange=prSelect(this.value)></select>\n"
"<button type=button class=alt onclick=prList()>Refresh list</button></div>\n"
"<div class=hint>Status only: the monitor never sends the printer a command. The fan plug does not follow the printer yet (next version).</div></div>\n"
"\n"
"<h2>Network</h2><div class=card><form id=f>\n"
"<div class=grid>\n"
"<div><label>WiFi network</label><input name=wifi_ssid autocomplete=off></div>\n"
"<div><label>WiFi password</label><input name=wifi_pass type=password placeholder='(unchanged)' autocomplete=new-password></div>\n"
"</div>\n"
"<div class=grid>\n"
"<div><label>Time zone</label><select name=tz>\n"
"<option value='CET-1CEST,M3.5.0,M10.5.0/3'>Spain (mainland and Balearics)</option>\n"
"<option value='WET0WEST,M3.5.0/1,M10.5.0'>Canary Islands</option>\n"
"<option value='CET-1CEST,M3.5.0,M10.5.0/3'>Central Europe</option>\n"
"<option value='GMT0BST,M3.5.0/1,M10.5.0'>United Kingdom</option>\n"
"<option value='EST5EDT,M3.2.0,M11.1.0'>New York</option>\n"
"<option value='UTC0'>UTC</option>\n"
"</select></div>\n"
"<div><label>Time server (NTP)</label><input name=ntp></div>\n"
"</div>\n"
"<div class=hint>If your zone is not listed, the field accepts any POSIX TZ string when restoring a backup.</div>\n"
"\n"
"<h2 style='margin-top:22px'>Home Assistant and HomeKit</h2>\n"
"<label>MQTT broker</label><input name=mqtt_uri placeholder='mqtt://192.168.1.10:1883'>\n"
"<div class=hint>Leave empty if you do not want smart home integration: the device works on its own either way.</div>\n"
"<div class=grid>\n"
"<div><label>Username</label><input name=mqtt_user autocomplete=off></div>\n"
"<div><label>Password</label><input name=mqtt_pass type=password placeholder='(unchanged)' autocomplete=new-password></div>\n"
"</div>\n"
"<div class=grid>\n"
"<div><label>Device name</label><input name=device_name></div>\n"
"<div><label>Discovery prefix</label><input name=mqtt_prefix placeholder=homeassistant></div>\n"
"</div>\n"
"<div class=hint>The prefix lets Home Assistant create the device automatically. With Homebridge, leave it <b>empty</b>.</div>\n"
"\n"
"<h2 style='margin-top:22px'>Fan smart plug (TP-Link Tapo)</h2>\n"
"<label>Plug IP address</label><input name=tapo_host placeholder='192.168.1.50' autocomplete=off>\n"
"<div class=grid>\n"
"<div><label>TP-Link account email</label><input name=tapo_user autocomplete=off readonly onfocus=\"this.removeAttribute('readonly')\"></div>\n"
"<div><label>TP-Link account password</label><input name=tapo_pass type=password placeholder='(unchanged)' autocomplete=new-password readonly onfocus=\"this.removeAttribute('readonly')\"></div>\n"
"</div>\n"
"<div class=hint>The same email and password as the Tapo app; the email is case-sensitive. In the Tapo app, turn on Me &gt; Tapo Lab &gt; Third-Party Compatibility, and give the plug a fixed IP address in your router. Leave the IP empty to disable. The password is stored on this device in plain text, like the WiFi password. Some newer plug firmware uses a protocol this device does not speak; the Check button will say so.</div>\n"
"\n"
"<h2 style='margin-top:22px'>Display</h2>\n"
"<label>Language</label><select name=lang>\n"
"<option value=es>Espanol (Spanish)</option><option value=en>English</option><option value=de>Deutsch</option>\n"
"</select>\n"
"<label>Brightness <span class=val id=bv></span></label>\n"
"<input name=brightness type=range min=1 max=255 oninput=vivo(this)>\n"
"<label>Dimmed brightness <span class=val id=nv></span></label>\n"
"<input name=night_brightness type=range min=0 max=255 oninput=vivo(this)>\n"
"<div class=hint>Applied instantly so you can see them; saved when you press Save.</div>\n"
"<div class=grid>\n"
"<div><label>Minimum brightness</label><input name=brightness_min type=number min=0 max=128 oninput=bmin(this)></div>\n"
"<div class=pg style='margin-top:36px'><input type=checkbox name=show_units id=su><span>Show units on the screen</span></div>\n"
"</div>\n"
"<label>Clock mode brightness <span class=val id=cbv></span></label>\n"
"<input name=clock_brightness type=range min=1 max=255 oninput=vivo(this)>\n"
"<div class=hint>Clock mode (tap the clock on the screen) never dims: it stays at this brightness until you tap it again. Also adjustable from the swipe-down panel.</div>\n"
"<div class=grid>\n"
"<div><label>Show at start-up</label><select name=default_page>\n"
"<option value=0>Summary</option><option value=1>CO2</option><option value=2>Particles</option>\n"
"<option value=3>Gases</option><option value=4>Climate</option>\n"
"<option value=6>Clock mode</option></select></div>\n"
"<div class=pg style='margin-top:36px'><input type=checkbox name=large_text id=lt><span>Large text on the screen</span></div>\n"
"</div>\n"
"<div class=hint>The Brightness slider cannot go below the minimum (a very low setting makes the screen look switched off). The dimmed brightness is not limited by it.</div>\n"
"<div class=grid>\n"
"<div><label>Dim after</label><select name=screen_timeout_s>\n"
"<option value=0>Never</option><option value=30>30 seconds</option>\n"
"<option value=45>45 seconds</option><option value=60>1 minute</option>\n"
"<option value=300>5 minutes</option><option value=900>15 minutes</option>\n"
"</select></div>\n"
"<div><label>Chart time window</label><select name=chart_span_min>\n"
"<option value=30>30 minutes</option><option value=60>1 hour</option>\n"
"<option value=180>3 hours</option><option value=360>6 hours</option>\n"
"<option value=720>12 hours</option><option value=1440>24 hours</option>\n"
"</select></div>\n"
"</div>\n"
"<label>Visible pages</label>\n"
"<div class=pg><input type=checkbox id=pg0><span>Summary</span></div>\n"
"<div class=pg><input type=checkbox id=pg1><span>CO2</span></div>\n"
"<div class=pg><input type=checkbox id=pg2><span>Particulates</span></div>\n"
"<div class=pg><input type=checkbox id=pg3><span>Gases (VOC and NOx)</span></div>\n"
"<div class=pg><input type=checkbox id=pg4><span>Climate</span></div>\n"

"\n"
"<h2 style='margin-top:22px'>Sensor</h2>\n"
"<div class=grid>\n"
"<div><label>Temperature correction</label><input name=temp_offset type=number step=0.1></div>\n"
"<div><label>Altitude (m)</label><input name=altitude_m type=number min=0 max=3000></div>\n"
"</div>\n"
"<div class=hint>The correction is ADDED to the reading: if it reads high, use a negative value. Before changing it, compare against a thermometer that is not another air monitor.</div>\n"
"<label>CO2 automatic self-calibration</label><select name=co2_asc>\n"
"<option value=1>Enabled (recommended)</option><option value=0>Disabled</option>\n"
"</select>\n"
"<div class=hint>Assumes the device sees fresh air now and then. In a room that is never aired, disable it.</div>\n"

"\n"
"<h2 style='margin-top:22px'>Sound alert</h2>\n"
"<div class=hint>Tick the readings that should sound the alarm. It rings when a reading reaches <b>Alert at</b>, and can ring again only after the reading has dropped to <b>Re-arm at</b>, so a value hovering near the limit does not beep on and off. Press <b>?</b> (or hover over it) for suggested values.</div>\n"
"<table class=rules><thead><tr><th>On</th><th>Reading</th><th>Alert at</th><th>Re-arm at</th></tr></thead><tbody id=rules></tbody></table>\n"
"<div id=rhelp class=help hidden></div>\n"
"<div class=pg style='margin-top:14px'><input type=checkbox name=alarm_voc_rise_en id=vre><span>Also alert on a sudden VOC jump</span><button type=button class=q id=q_rise onclick=\"help('rise')\">?</button></div>\n"
"<div class=grid>\n"
"<div><label>Jump of (index points)</label><input name=alarm_voc_rise type=number min=1 max=" WEB_STR(ALARM_VOC_RISE_MAX) "></div>\n"
"<div><label>Within (minutes)</label><input name=alarm_voc_rise_min type=number min=1 max=10></div>\n"
"</div>\n"
"<label>Volume <span class=val id=av></span></label>\n"
"<input name=alarm_volume type=range min=0 max=100 oninput=vivo(this)>\n"
"<label style='margin-top:16px'>Alarm sound <button type=button class=q id=q_sound onclick=\"help('sound')\">?</button></label>\n"
"<div class=grid>\n"
"<div><label>Beep length (ms)</label><input name=alarm_beep_on_ms type=number min=" WEB_STR(ALARM_BEEP_MS_MIN) " max=" WEB_STR(ALARM_BEEP_MS_MAX) " step=10></div>\n"
"<div><label>Gap between beeps (ms)</label><input name=alarm_beep_off_ms type=number min=" WEB_STR(ALARM_BEEP_MS_MIN) " max=" WEB_STR(ALARM_BEEP_MS_MAX) " step=10></div>\n"
"<div><label>Tone (Hz)</label><input name=alarm_beep_hz type=number min=" WEB_STR(ALARM_BEEP_HZ_MIN) " max=" WEB_STR(ALARM_BEEP_HZ_MAX) " step=10></div>\n"
"<div><label>Silence itself after (s)</label><input name=alarm_ring_s type=number min=" WEB_STR(ALARM_RING_S_MIN) " max=" WEB_STR(ALARM_RING_S_MAX) "></div>\n"
"<div><label>Default snooze (minutes)</label><input name=alarm_snooze_min type=number min=1 max=" WEB_STR(ALARM_SNOOZE_MAX_MIN) "></div>\n"
"<div><label>After silencing, stay quiet for (minutes)</label><input name=alarm_quiet_min type=number min=0 max=" WEB_STR(ALARM_QUIET_MAX_MIN) "></div>\n"
"</div>\n"
"<button type=button class=alt onclick=sndDefaults()>Reset alarm sound to defaults</button>\n"
"<div class=hint>Saved with the rest of the form. Reset fills in the defaults (press Save to keep them). Use Test alarm (top of the page) after saving to hear it.</div>\n"
"\n"
"<button type=submit>Save and restart</button></form><div id=msg></div></div>\n"
"\n"
"<h2>History</h2><div class=card>\n"
/* fork.9.1 (owner): a checkbox per reading, one colour each, instead of the
   metric dropdown; only the ticked ones are drawn */
"<label>Show</label><div>\n"
"<label class=hk id=hkw_voc><input type=checkbox id=hk_voc onchange=hsel()><span style='color:#a3e635'>&#9679;</span>&nbsp;VOC</label>\n"
"<label class=hk id=hkw_co2><input type=checkbox id=hk_co2 onchange=hsel()><span style='color:#e2e8f0'>&#9679;</span>&nbsp;CO2</label>\n"
"<label class=hk id=hkw_pm1><input type=checkbox id=hk_pm1 onchange=hsel()><span style='color:#60a5fa'>&#9679;</span>&nbsp;PM1.0</label>\n"
"<label class=hk id=hkw_pm25><input type=checkbox id=hk_pm25 onchange=hsel()><span style='color:#2dd4bf'>&#9679;</span>&nbsp;PM2.5</label>\n"
"<label class=hk id=hkw_pm4><input type=checkbox id=hk_pm4 onchange=hsel()><span style='color:#c084fc'>&#9679;</span>&nbsp;PM4.0</label>\n"
"<label class=hk id=hkw_pm10><input type=checkbox id=hk_pm10 onchange=hsel()><span style='color:#f472b6'>&#9679;</span>&nbsp;PM10</label>\n"
"<label class=hk id=hkw_nox><input type=checkbox id=hk_nox onchange=hsel()><span style='color:#fb923c'>&#9679;</span>&nbsp;NOx</label>\n"
"<label class=hk id=hkw_temperature><input type=checkbox id=hk_temperature onchange=hsel()><span style='color:#facc15'>&#9679;</span>&nbsp;Temperature</label>\n"
"<label class=hk id=hkw_humidity><input type=checkbox id=hk_humidity onchange=hsel()><span style='color:#38bdf8'>&#9679;</span>&nbsp;Humidity</label>\n"

"</div>\n"
"<label>Period</label><select id=hs onchange=hist()>\n"
"<option value=60>1 hour</option><option value=180 selected>3 hours</option><option value=360>6 hours</option>\n"
"<option value=720>12 hours</option><option value=1440>24 hours</option>\n"
"</select>\n"
"<canvas id=hc style='width:100%;height:220px;margin-top:12px;display:block'></canvas>\n"
"<div id=hmsg class=hint></div>\n"
"<div class=row style='margin-top:12px'>\n"
"<button type=button class=alt onclick=hist()>Refresh</button>\n"
"<button type=button class=alt onclick=\"location='/api/history?download=1&span='+document.getElementById('hs').value\">Download CSV</button>\n"
"</div>\n"
"<div class=hint>One point per minute, kept in memory for the last 24 hours. It is lost on restart.</div></div>\n"
"\n"
"<h2>Maintenance</h2><div class=card>\n"
"<div class=row>\n"
"<button class=alt onclick=\"post('/api/fanclean')\">Clean fan</button>\n"
"<button class=alt onclick=\"post('/api/beep')\">Test sound</button>\n"
"<button class=alt onclick=\"post('/api/reboot')\">Restart</button>\n"
"<button class=alt onclick=sleepNow()>Sleep</button>\n"
"</div>\n"
"<div class=hint>Sleep: the screen shows only the clock and the date; the sensor stops (its fan goes quiet), WiFi, this page, Home Assistant and the printer connection switch off, and there are no alarms. Touch the screen to wake it; readings come back within a minute (VOC and NOx after about 45 s).</div>\n"
"<div class=hint>Clean fan: 10 s at full speed to clear dust from the measurement channel; about 12 s without readings. Runs automatically once a week.</div>\n"
"<label style='margin-top:16px'>Recalibrate CO2 against a reference</label>\n"
"<div class=grid><div><input id=frc type=number value=420 min=400 max=2000></div>\n"
"<div><button class=alt style='margin-top:0;width:100%' onclick=recal()>Recalibrate</button></div></div>\n"
"<div class=hint style='color:#facc15'>Only with a real reference: take the device outdoors, away from people, let it measure for 5 minutes and use 420 ppm. A made-up value ruins the measurement instead of fixing it, and it is stored in the sensor.</div>\n"
"<div id=frcmsg class=hint></div>\n"
"<label style='margin-top:16px'>Update firmware (.bin)</label>\n"
"<input type=file id=fw accept='.bin'>\n"
"<button class=alt onclick=ota()>Upload and install</button>\n"
"<div id=otamsg class=hint></div></div>\n"
"\n"
"<h2>Backup</h2><div class=card>\n"
"<div class=hint>Saves the settings to a file so you can recover them if the memory is ever erased.</div>\n"
"<div class=row style='margin-top:12px'>\n"
"<button type=button class=alt onclick=\"location='/api/backup'\">Download</button>\n"
"<button type=button class=alt onclick=\"location='/api/backup?secrets=1'\">Download with passwords</button>\n"
"</div>\n"
"<div class=hint style='color:#facc15'>The file with passwords contains your WiFi password in plain text: store it where you would store a password.</div>\n"
"<label>Restore from file</label><input type=file id=bk accept=.json>\n"
"<button type=button onclick=restore()>Restore</button>\n"
"<div id=bkmsg class=hint></div></div>\n"
"\n"
/* fork.8: About, same content as the screen's swipe-down panel */
"<footer style='margin:28px 0 8px;text-align:center;color:#64748b;font-size:12.5px;line-height:1.7'>\n"
"<b style='color:#94a3b8'>" APP_NAME "</b> v" APP_VERSION " &middot; air quality monitor for 3D printer fume extraction (AirRing)<br>\n"
"<a style='color:#94a3b8' href='https://github.com/orbitinstasis/Monitor-SEN66' target=_blank rel=noopener>github.com/orbitinstasis/Monitor-SEN66</a><br>\n"
"Based on <a style='color:#94a3b8' href='https://github.com/socquique/Monitor-SEN66' target=_blank rel=noopener>Monitor-SEN66</a> by socquique<br>\n"
"Licence: <a style='color:#94a3b8' href='https://polyformproject.org/licenses/noncommercial/1.0.0' target=_blank rel=noopener>PolyForm Noncommercial 1.0.0</a> &middot; 2026<br>\n"
"Not a certified measuring instrument.</footer>\n"
"<script>\n"
"const M={co2:['CO2','ppm',0],pm1:['PM1.0','ug/m3',1],pm25:['PM2.5','ug/m3',1],\n"
"pm4:['PM4.0','ug/m3',1],pm10:['PM10','ug/m3',1],temperature:['Temperature','C',1],\n"
"humidity:['Humidity','%',1],voc:['VOC','index',0],nox:['NOx','index',0]};\n"
"const NIV={good:'Good',fair:'Fair',moderate:'Moderate',poor:'Poor',bad:'Very poor'};\n"
"let RM={},HS='',NS='';\n"
/* fork.9: what each reading is, shared by Right now and the alarm table so
   the two cannot drift. Sources in the README ("Sources for the help texts"). */
"const AB={\n"
"co2:'Carbon dioxide, measured directly by the SEN66 (not estimated from VOCs). Mostly a sign of how much exhaled air is in the room, so it shows ventilation. UK ventilation guidance: under 800 ppm good, 800-1500 adequate, consistently above 1500 means improve ventilation. Outdoor air is about 420.',\n"
"pm25:'Fine particles up to 2.5 micrometres, by mass, from a laser light-scattering counter. They reach deep into the lungs. WHO 2021 guideline: 15 ug/m3 as a 24-hour mean, 5 as an annual mean. ABS printing emits mostly ultrafine particles, which weigh very little, so PM can stay low while VOC rises.',\n"
"pm1:'Particles up to 1 micrometre, from the same laser counter. No WHO guideline of its own. On this sensor the four PM values come from one particle count, so they move together.',\n"
"pm4:'Particles up to 4 micrometres. No WHO guideline of its own; it sits between PM2.5 and PM10.',\n"
"pm10:'Particles up to 10 micrometres: dust, pollen, sanding, cooking. WHO 2021 guideline: 45 ug/m3 as a 24-hour mean, 15 as an annual mean.',\n"
"voc:'Sensirion VOC index from a metal-oxide gas sensor: relative, not a concentration. 100 is this room\\'s average over the last 24 hours; above 100 means more VOCs than usual, below means cleaner. ABS printing releases styrene and other VOCs, so this is the most sensitive reading for printer fumes. If bad air lasts for days, the index drifts back towards 100.',\n"
"nox:'Sensirion NOx index from the same gas sensor: relative. 1 is this room\\'s 24-hour baseline and means (almost) no oxidising gases; above 1 means more than usual. Gas hobs and traffic raise it; it is not a main 3D printing emission.',\n"
"temperature:'Air temperature. WHO housing guidance: at least 18 C indoors in the cold season, and 18-24 C carries no demonstrable risk for healthy people. Upstream measured this sensor at about +0.4 C against a reference thermometer.',\n"
"humidity:'Relative humidity. 40-60 % is the commonly recommended indoor range: above about 60 % encourages mould and dust mites, and very dry air irritates eyes and airways.'};\n"
"const HT={\n"
"co2:r=>'Suggested: alert '+r.d_on+', re-arm '+r.d_off+' ppm. Outdoor air is about 420 ppm; around 1000-1500 ppm is where ventilation guidance says to open a window. Mostly a measure of people breathing, not of printer fumes.',\n"
"pm25:r=>'Suggested: alert '+r.d_on+', re-arm '+r.d_off+' ug/m3. 35 is the US EPA 24-hour limit; the WHO 2021 daily guideline is stricter (15). Measured by mass, so it misses most ultrafine particles from a 3D printer: treat it as a backup to VOC.',\n"
"pm1:r=>'Suggested if used: '+r.d_on+' / '+r.d_off+' ug/m3. Follows PM2.5 closely on this sensor, so enabling both usually just doubles up.',\n"
"pm4:r=>'Suggested if used: '+r.d_on+' / '+r.d_off+' ug/m3. Sits between PM2.5 and PM10; rarely needed on its own.',\n"
"pm10:r=>'Suggested if used: '+r.d_on+' / '+r.d_off+' ug/m3. 50 is the UK daily PM10 objective (WHO 2021: 45). Picks up coarse dust from sanding, cleaning and cooking.',\n"
"voc:r=>'Suggested: alert '+r.d_on+', re-arm '+r.d_off+'. The VOC index is relative: 100 is the normal air of this room, learned over about a day, so it shows change rather than an absolute amount. Solvents, cooking and printer fumes push it up. See also the jump alert below.',\n"
"nox:r=>'Suggested if used: '+r.d_on+' / '+r.d_off+'. NOx index, where 1 is normal. Gas hobs and traffic raise it; it is not a main 3D printing emission.',\n"
"temperature:r=>'Off by default: comfort, not pollution. '+r.d_on+' / '+r.d_off+' C would warn of an overheating room. Alerts on rising values only.',\n"
"humidity:r=>'Off by default. '+r.d_on+' / '+r.d_off+' %: humidity above about 70 % for long periods encourages mould. Alerts on rising values only, so there is no too-dry alert.',\n"

"rise:()=>'Suggested: '+RM.rise_d+' points within '+RM.rise_min_d+' minutes (maximum '+RM.rise_max+'). Catches a sudden leak earlier than the absolute VOC threshold; slow drift over the day does not trigger it. Ordinary things also move the VOC index by 100 or more: cooking, cleaning sprays, perfume, people close by, and the first day after the sensor restarts its learning. If it rings for those, raise the jump; 150-250 suits a printer room. It rings once and re-arms when the rise settles, without the all-clear tone.',\n"
"sound:()=>'Defaults: " WEB_STR(ALARM_BEEP_ON_MS) " ms beep, " WEB_STR(ALARM_BEEP_OFF_MS) " ms gap, " WEB_STR(ALARM_BEEP_HZ) " Hz, silence after " WEB_STR(ALARM_RING_MAX_S) " s, snooze " WEB_STR(ALARM_SNOOZE_DEFAULT_MIN) " min. Small speakers are loudest around 1000-3000 Hz. The on/off pattern avoids the three-beep rhythm of smoke and CO alarms so it is not mistaken for one.'};\n"
"function esc(t){return String(t).replace(/[&<>\"']/g,c=>'&#'+c.charCodeAt(0)+';')}\n"
"function rules(c){RM=c;const R=c.rules||[];let h='';\n"
" for(const r of R){const st=r.dec?'0.1':'1',lim=' min='+r.min+' max='+r.max+' step='+st;\n"
"  h+='<tr><td><input type=checkbox name=rule_'+r.k+'_en></td><td>'+esc(r.name)+' <span class=u>'+esc(r.unit)+'</span>'\n"
"   +'<button type=button class=q id=q_'+r.k+' onclick=\"help(\\''+r.k+'\\')\">?</button></td>'\n"
"   +'<td><input type=number name=rule_'+r.k+'_on'+lim+'></td><td><input type=number name=rule_'+r.k+'_off'+lim+'></td></tr>'}\n"
" document.getElementById('rules').innerHTML=h;\n"
" for(const r of R){const b=document.getElementById('q_'+r.k);if(b)b.title=htxt(r.k,r)}\n"
" for(const k of ['rise','sound'])document.getElementById('q_'+k).title=HT[k]()}\n"
"function help(k){const e=document.getElementById('rhelp');\n"
" if(HS==k&&!e.hidden){e.hidden=true;return}\n"
" const r=(RM.rules||[]).find(x=>x.k==k);e.textContent=htxt(k,r);e.hidden=false;HS=k}\n"
"function htxt(k,r){return (AB[k]?AB[k]+' ':'')+(HT[k]?HT[k](r):'')}\n"
"function nh(k){const e=document.getElementById('nhelp');\n"
" if(NS==k&&!e.hidden){e.hidden=true;return}\n"
" e.textContent=M[k][0]+': '+AB[k];e.hidden=false;NS=k}\n"
"function bmin(e){const b=document.forms.f.brightness;b.min=Math.max(1,parseInt(e.value)||0);\n"
" if(+b.value<+b.min){b.value=b.min;vivo(b)}}\n"
"function sndDefaults(){const f=document.forms.f,D={alarm_beep_on_ms:" WEB_STR(ALARM_BEEP_ON_MS) ",alarm_beep_off_ms:" WEB_STR(ALARM_BEEP_OFF_MS) ",\n"
" alarm_beep_hz:" WEB_STR(ALARM_BEEP_HZ) ",alarm_ring_s:" WEB_STR(ALARM_RING_MAX_S) ",alarm_snooze_min:" WEB_STR(ALARM_SNOOZE_DEFAULT_MIN) ",alarm_quiet_min:" WEB_STR(ALARM_QUIET_DEFAULT_MIN) "};\n"
" for(const k in D)if(f[k])f[k].value=D[k]}\n"
"function vivo(e){\n"
" const s={brightness:'bv',night_brightness:'nv',alarm_volume:'av',clock_brightness:'cbv'}[e.name];\n"
" if(s)document.getElementById(s).textContent=e.value;\n"
" if(e.name=='brightness'||e.name=='clock_brightness')fetch('/api/brightness?v='+e.value+(e.name=='clock_brightness'?'&raw=1':''),{method:'POST'});\n"
/* fork.9.1: the clock preview ends 2 s after the slider stops (it used to
   stay until the screen dimmed) */
" if(e.name=='clock_brightness'){clearTimeout(window.CKT);window.CKT=setTimeout(()=>fetch('/api/brightness?restore=1',{method:'POST'}),2000)}\n"
"}\n"
"async function refresh(){const s=await(await fetch('/api/state')).json();\n"
" document.getElementById('sub').textContent=s.name+' - v'+s.version+' - '+s.id+' - '+s.ip;\n"
" let h='';for(const k in M){if(!(k in s))continue;const v=s[k];\n"
"  h+='<tr><td>'+M[k][0]+(AB[k]?'<button type=button class=q onclick=\"nh(\\''+k+'\\')\" title=\"'+esc(AB[k])+'\">?</button>':'')+'</td><td>'+(v==null?'--':Number(v).toFixed(M[k][2])+' '+M[k][1])+'</td></tr>'}\n"
" if(s.voc_raw!=null||s.nox_raw!=null)h+='<tr><td>Gas sensor raw (VOC / NOx ticks)</td><td>'+(s.voc_raw!=null?s.voc_raw:'--')+' / '+(s.nox_raw!=null?s.nox_raw:'--')+'</td></tr>';\n"
" h+='<tr><td>Air quality</td><td>'+(NIV[s.level]||s.level||'--')+'</td></tr>';\n"
" h+='<tr><td>Sensor</td><td class='+(s.sensor=='OK'?'ok':'warn')+'>'+s.sensor+'</td></tr>';\n"
" h+='<tr><td>Home Assistant</td><td class='+(s.mqtt?'ok':'warn')+'>'+(s.mqtt?'connected':'not connected')+'</td></tr>';\n"
" let pw='';\n"
" if(s.bat_pct!=null){pw='\\u{1F50B} '+s.bat_pct+'%'+(s.charging?' ⚡':'')+(s.usb?' \\u{1F50C}':'');\n"
"  h+='<tr><td>Power</td><td>Battery '+s.bat_pct+' % '+(s.charging?'(charging)':(s.usb?'(on USB)':'(on battery)'))+'</td></tr>'}\n"
" else if(s.usb){pw='\\u{1F50C} USB';h+='<tr><td>Power</td><td>USB (no battery)</td></tr>'}\n"
" document.getElementById('pw').textContent=pw;\n"
" if(s.heap_kb!=null)h+='<tr><td>Free memory (internal)</td><td>'+s.heap_kb+' KB (lowest '+s.heap_min_kb+' KB)</td></tr>';\n"

" document.getElementById('st').innerHTML=h;\n"
" if(s.co2_recal)document.getElementById('frcmsg').textContent=s.co2_recal;\n"
" const a=document.getElementById('alst');\n"
" document.getElementById('alwhy').textContent=s.ringing&&s.alarm_reason?('Cause: '+s.alarm_reason):'';\n"
" if(s.ringing){a.textContent='ALARM RINGING';a.style.color='#ef4444'}\n"
" else if(s.snooze_s>0){a.textContent='Alerts snoozed: '+Math.ceil(s.snooze_s/60)+' min left';a.style.color='#facc15'}\n"
" else if(s.quiet_s>0){a.textContent='Quiet after silencing: '+Math.ceil(s.quiet_s/60)+' min left';a.style.color='#facc15'}\n"
" else{a.textContent='No alarm ringing';a.style.color='#22c55e'}}\n"
"async function silence(){await post('/api/silence');refresh()}\n"
"async function tapo(a){const e=document.getElementById('tpst');e.textContent='Talking to the plug...';e.style.color='#94a3b8';\n"
" try{const r=await(await fetch('/api/tapo?do='+a,{method:'POST'})).json();\n"
"  e.textContent=r.ok?('Fan '+(r.on?'ON':'OFF')+(r.unconfirmed?' (sent; the plug did not confirm it, press Check)':'')):('Error: '+r.msg);e.style.color=r.ok?(r.unconfirmed?'#facc15':(r.on?'#22c55e':'#94a3b8')):'#ef4444'}\n"
" catch(x){e.textContent='No answer from the monitor';e.style.color='#ef4444'}}\n"
"async function snooze(m){await post('/api/snooze?min='+(parseInt(m)||0));refresh()}\n"
"async function load(){const c=await(await fetch('/api/settings')).json();\n"
" rules(c);\n"

" if(c.alarm_snooze_min)document.getElementById('snz').value=c.alarm_snooze_min;\n"
" if(c.alarm_ring_s)document.getElementById('rs').textContent=c.alarm_ring_s;\n"
" if(c.alarm_quiet_min!=null)document.getElementById('qm').textContent=c.alarm_quiet_min;\n"
" if(c.brightness_min!=null)document.forms.f.brightness.min=Math.max(1,c.brightness_min);\n"
" for(const [k,v] of Object.entries(c)){\n"
"  if(k=='pages_mask'){for(let i=0;i<5;i++)document.getElementById('pg'+i).checked=!!(v>>i&1);continue}\n"
"  const e=document.forms.f[k];if(!e||!e.type)continue;\n"
"  if(e.type=='checkbox'){e.checked=!!+v;continue}\n"
"  e.value=v;\n"
"  if(e.type=='select-one'&&e.selectedIndex<0){\n"
"   const o=document.createElement('option');o.value=v;o.textContent=v+' (current)';\n"
"   e.appendChild(o);e.value=v}\n"
"  if(e.type=='range'){const s={brightness:'bv',night_brightness:'nv',alarm_volume:'av',clock_brightness:'cbv'}[k];\n"
"   if(s)document.getElementById(s).textContent=e.value}}}\n"
"document.getElementById('f').onsubmit=async ev=>{ev.preventDefault();\n"
" const d=Object.fromEntries(new FormData(ev.target));\n"" for(const e of ev.target.querySelectorAll('input[type=checkbox][name]'))d[e.name]=e.checked?1:0;\n"
" let m=0;for(let i=0;i<5;i++)if(document.getElementById('pg'+i).checked)m|=1<<i;\n"
" d.pages_mask=m||1;\n"
" const r=await fetch('/api/settings',{method:'POST',body:JSON.stringify(d)});\n"
" document.getElementById('msg').textContent=r.ok?'Saved. Restarting...':'Error saving'};\n"
"async function post(u){const r=await fetch(u,{method:'POST'});\n"
" document.getElementById('msg').textContent=(r.ok?'':'Error: ')+await r.text()}\n"
"async function recal(){const p=document.getElementById('frc').value;\n"
" const m=document.getElementById('frcmsg');\n"
" if(!confirm('Recalibrate CO2 to '+p+' ppm? This is stored in the sensor.'))return;\n"
" m.textContent='Requesting...';\n"
" const r=await fetch('/api/co2recal?ppm='+p,{method:'POST'});\n"
" m.textContent=await r.text()}\n"
"async function ota(){const f=document.getElementById('fw').files[0];if(!f)return;\n"
" const m=document.getElementById('otamsg');m.textContent='Uploading '+f.size+' bytes...';\n"
" const r=await fetch('/api/ota',{method:'POST',body:f});\n"
" m.textContent=r.ok?'Installed, restarting...':'Error: '+await r.text()}\n"
"async function restore(){const f=document.getElementById('bk').files[0];\n"
" const m=document.getElementById('bkmsg');if(!f){m.textContent='Choose a file';return}\n"
" let d;try{d=JSON.parse(await f.text())}catch(e){m.textContent='Not a valid JSON file';return}\n"
" const legacy=d&&typeof d.wifi_ssid=='string'&&typeof d.device_name=='string'&&typeof d.brightness=='number';\n"
" if(!d||typeof d!='object'||(d.backup_of!=='monitor-sen66'&&!legacy)){m.textContent='Not a backup made by this panel: nothing restored';return}\n"
" if(!confirm('Restore the settings from this file and restart?'))return;\n"
" const r=await fetch('/api/settings',{method:'POST',body:JSON.stringify(d)});\n"
" m.textContent=r.ok?'Restored. Restarting...':'Error restoring'}\n"
"const U={voc:'index',nox:'index',pm25:'ug/m3',pm1:'ug/m3',pm4:'ug/m3',pm10:'ug/m3',co2:'ppm',temperature:'C',humidity:'%'};\n"
"const HK=['voc','co2','pm1','pm25','pm4','pm10','nox','temperature','humidity'];\n"
"const HC={voc:'#a3e635',co2:'#e2e8f0',pm1:'#60a5fa',pm25:'#2dd4bf',pm4:'#c084fc',pm10:'#f472b6',nox:'#fb923c',temperature:'#facc15',humidity:'#38bdf8'};\n"
/* remembered per browser; VOC alone the first time */
"let HSEL=['voc'];try{const v=JSON.parse(localStorage.getItem('hsel')||'null');if(Array.isArray(v))HSEL=v}catch(e){}\n"
"for(const k of HK){const e=document.getElementById('hk_'+k);if(e)e.checked=HSEL.includes(k)}\n"
"function hsel(){HSEL=HK.filter(k=>{const e=document.getElementById('hk_'+k);return e&&e.checked});\n"
" try{localStorage.setItem('hsel',JSON.stringify(HSEL))}catch(e){}hist()}\n"
"async function hist(){const sp=document.getElementById('hs').value,msg=document.getElementById('hmsg');let t;\n"
" if(!HSEL.length){msg.textContent='Tick at least one reading.';HD=null;draw();return}\n"
" try{t=await(await fetch('/api/history?span='+sp)).text()}catch(e){msg.textContent='Could not load history';return}\n"
" const L=t.trim().split('\\n'),H=L[0].split(',');\n"
" const S=HSEL.filter(k=>H.indexOf(k)>=0).map(k=>{const c=H.indexOf(k),P=[];\n"
"  for(let i=1;i<L.length;i++){const r=L[i].split(',');const v=parseFloat(r[c]);P.push([+r[1],isNaN(v)?null:v])}\n"
"  return {k,P,col:HC[k]}});\n"
" const un=[...new Set(S.map(s=>U[s.k]))];HD={S,un:un.length==1?un[0]:'',sp:+sp,cur:null};draw()}\n"
/* fork.10 (owner): the time axis runs from the first point to now, growing
   until it reaches the chosen period (a fresh boot is no longer a squashed
   line at the right edge); y-axis numbers when every line shares a unit;
   hover or tap shows every ticked reading at that time */
"let HD=null;\n"
"function nice(lo,hi,n){const r=(hi-lo)/n,m=Math.pow(10,Math.floor(Math.log10(r))),f=r/m,st=(f<1.5?1:f<3?2:f<7?5:10)*m;\n"
" const T=[];for(let v=Math.ceil(lo/st)*st;v<=hi+st*1e-6;v+=st)T.push(+v.toFixed(6));return {T,st}}\n"
"function draw(){const cv=document.getElementById('hc'),g=cv.getContext('2d'),d=devicePixelRatio||1;\n"
" const W=cv.width=cv.clientWidth*d,H=cv.height=220*d;g.clearRect(0,0,W,H);\n"
" const msg=document.getElementById('hmsg');if(!HD||!HD.S.length)return;const {S,un,sp}=HD;\n"
" const rng=P=>{const V=P.filter(p=>p[1]!=null).map(p=>p[1]);if(!V.length)return null;let lo=Math.min(...V),hi=Math.max(...V);if(hi-lo<1){hi+=0.5;lo-=0.5}return [lo,hi]};\n"
" const all=[].concat(...S.map(s=>s.P));let R0=rng(all);if(!R0){msg.textContent='No data yet for this period.';return}\n"
" const shared=!!un,now=Date.now()/1000,first=Math.min(...all.map(p=>p[0]));\n"
" const t1=Math.max(now,Math.max(...all.map(p=>p[0]))),t0=Math.max(t1-sp*60,first),span=Math.max(t1-t0,60);\n"
" let ticks=null;if(shared){ticks=nice(R0[0],R0[1],4);R0=[Math.min(R0[0],ticks.T[0]),Math.max(R0[1],ticks.T[ticks.T.length-1])]}\n"
" const pl=(shared?46:12)*d,pr=10*d,pt=10*d,pb=22*d;\n"
" const X=t=>pl+(t-t0)/span*(W-pl-pr),Yr=(v,r)=>H-pb-(v-r[0])/(r[1]-r[0])*(H-pb-pt);\n"
" g.font=(11*d)+'px system-ui';g.lineWidth=d;g.strokeStyle='#334155';g.fillStyle='#94a3b8';\n"
" if(shared){const dp=ticks.st<1?(ticks.st<0.1?2:1):0;for(const v of ticks.T){const y=Yr(v,R0);g.beginPath();g.moveTo(pl,y);g.lineTo(W-pr,y);g.stroke();\n"
"  const tx=v.toFixed(dp);g.fillText(tx,pl-6*d-g.measureText(tx).width,y+4*d)}g.fillText(un,2,pt+2*d)}\n"
" else{g.beginPath();g.moveTo(pl,H-pb);g.lineTo(W-pr,H-pb);g.stroke()}\n"
" const f=t=>new Date(t*1000).toLocaleTimeString([],{hour:'2-digit',minute:'2-digit'});\n"
" g.fillText(f(t0),pl,H-6*d);const e=f(t1);g.fillText(e,W-pr-g.measureText(e).width,H-6*d);\n"
" if(t1-t0>1800){const m=f((t0+t1)/2);g.fillText(m,(pl+W-pr-g.measureText(m).width)/2,H-6*d)}\n"
" HD.map={t0,span,pl,pr,W};\n"
" for(const s of S.slice().reverse()){const r=shared?R0:rng(s.P);if(!r)continue;g.strokeStyle=s.col;g.lineWidth=2*d;g.beginPath();let on=false;\n"
"  for(const p of s.P){if(p[1]==null||p[0]<t0){on=false;continue}const x=X(p[0]),y=Yr(p[1],r);if(on)g.lineTo(x,y);else g.moveTo(x,y);on=true}\n"
"  g.stroke()}\n"
" const leg=[];\n"
" if(HD.cur!=null){const c=HD.cur;g.strokeStyle='#e2e8f0';g.lineWidth=d;g.beginPath();g.moveTo(X(c),pt);g.lineTo(X(c),H-pb);g.stroke();\n"
"  for(const s of S){const p=s.P.find(q=>q[0]==c),r=shared?R0:rng(s.P);if(p&&p[1]!=null&&r){g.fillStyle=s.col;g.beginPath();g.arc(X(c),Yr(p[1],r),3.5*d,0,7);g.fill()}\n"
"   leg.push('<span style=\"color:'+s.col+'\">&#9679; '+(M[s.k]?M[s.k][0]:s.k)+' '+(p&&p[1]!=null?p[1]:'--')+' '+U[s.k]+'</span>')}\n"
"  msg.innerHTML=leg.join(' &nbsp; ')+'<br>At '+new Date(c*1000).toLocaleString([],{weekday:'short',hour:'2-digit',minute:'2-digit'})+'.';return}\n"
" for(const s of S){const v=s.P.filter(p=>p[1]!=null),r=rng(s.P),dp=M[s.k]?M[s.k][2]:1;\n"
"  leg.push('<span style=\"color:'+s.col+'\">&#9679; '+(M[s.k]?M[s.k][0]:s.k)+' '+(v.length?v[v.length-1][1]:'--')+' '+U[s.k]+(r?' ('+r[0].toFixed(dp)+'-'+r[1].toFixed(dp)+')':'')+'</span>')}\n"
" msg.innerHTML=leg.join(' &nbsp; ')+'<br>Latest values (range) over '+(sp>=60?sp/60+' h':sp+' min')+(shared?'':'. Mixed units: each line has its own scale, so there are no y-axis numbers.')+' Hover over or tap the chart to read a time.'}\n"
"function hcur(ev){if(!HD||!HD.map||!HD.S.length)return;const cv=document.getElementById('hc'),b=cv.getBoundingClientRect(),d=devicePixelRatio||1,m=HD.map;\n"
" const pt=ev.touches?ev.touches[0]:ev;const t=m.t0+((pt.clientX-b.left)*d-m.pl)/(m.W-m.pl-m.pr)*m.span;\n"
" let best=null,bd=1e18;for(const p of HD.S[0].P){const dd=Math.abs(p[0]-t);if(dd<bd&&p[0]>=m.t0){bd=dd;best=p[0]}}\n"
" if(best!=null&&best!==HD.cur){HD.cur=best;draw()}}\n"
"function hleave(){if(HD&&HD.cur!=null){HD.cur=null;draw()}}\n"
"{const cv=document.getElementById('hc');if(cv&&cv.addEventListener){cv.addEventListener('mousemove',hcur);cv.addEventListener('mouseleave',hleave);\n"
" cv.addEventListener('touchstart',hcur,{passive:true});cv.addEventListener('touchmove',hcur,{passive:true})}}\n"
/* fork.10: printer monitoring */
/* fork.10.1: the 5 s refresh no longer overwrites an unsaved tick of the
   master switch or region (owner saw the box untick itself) */
"let PRD=false;function prDirty(){PRD=true}\n"
"let PR={};const PST={IDLE:'Idle',PREPARE:'Preparing',RUNNING:'Printing',PAUSE:'Paused',FINISH:'Finished',FAILED:'Failed',SLICING:'Slicing',INIT:'Starting'};\n"
"const SPD=['','Silent','Standard','Sport','Ludicrous'];\n"
"function hm(m){return m>=60?Math.floor(m/60)+' h '+(m%60)+' min':m+' min'}\n"
"function ago(s){return s<90?s+' s':Math.round(s/60)+' min'}\n"
"async function prRefresh(){try{PR=await(await fetch('/api/printer')).json()}catch(e){return}prDraw()}\n"
"function prDraw(){const P=PR.printer||{},st=document.getElementById('prst'),sub=document.getElementById('prsub'),ring=document.getElementById('prring');\n"
" const F=PR.fan||{};if(!PRD){document.getElementById('prm').checked=!!PR.enabled;document.getElementById('prreg').value=String(PR.region||0);\n"
"  document.getElementById('prff').checked=!!F.follows;document.getElementById('prfd').value=F.delay_min!=null?F.delay_min:15}\n"
" const C={off:'Printer monitoring is off',signed_out:'Not signed in to Bambu',no_printer:'Choose a printer below',no_wifi:'No WiFi',connecting:'Connecting to the Bambu cloud...',waiting:'Connection lost, retrying',refused:'Bambu refused the sign-in: sign in again',paused:'Asleep'};\n"
" let t='',s='',rows='',show=false;\n"
" if(PR.conn!='connected'){t=C[PR.conn]||PR.conn;s=PR.msg||''}\n"
" else if(PR.offline){t='Printer offline';s='It did not answer a status request'+(PR.report_age_s>=0?' (last report '+ago(PR.report_age_s)+' ago)':'')+'. The monitor keeps asking, up to every 5 minutes, so it notices when you switch it on.'}\n"
" else if(!P.have||PR.report_age_s<0){t='Connected, waiting for the printer';s='No report yet.'}\n"
" else{const act=['RUNNING','PAUSE','PREPARE'].includes(P.state);show=act&&P.percent>=0;\n"
"  t=(PST[P.state]||P.state||'Unknown')+(P.file&&P.state!='IDLE'?' '+P.file:'');\n"
"  const bits=[];if(act&&P.layer>=0&&P.total_layers>0)bits.push('layer '+P.layer+' of '+P.total_layers);\n"
"  if(act&&P.remaining_min>=0){const d=new Date(Date.now()+P.remaining_min*60000);bits.push(hm(P.remaining_min)+' left, done at '+d.toLocaleTimeString([],{hour:'2-digit',minute:'2-digit'}))}\n"
"  s=bits.join(' \\u00b7 ')}\n"
" st.textContent=t;sub.textContent=s;ring.style.display=show?'flex':'none';\n"
" if(show){ring.style.background='conic-gradient(#38bdf8 0 '+P.percent+'%, #334155 '+P.percent+'% 100%)';document.getElementById('prpct').textContent=P.percent+'%'}\n"
" const R=(k,v,c)=>rows+='<tr><td>'+k+'</td><td'+(c?' style=\"color:'+c+'\"':'')+'>'+v+'</td></tr>';\n"
/* fork.10.1: no stale values once the printer has gone quiet (offline) */
" if(P.have&&PR.conn=='connected'&&!PR.offline&&PR.report_age_s>=0){\n"
/* fork.10.2: left nozzle first (index 0 is the right one on H2D/X2D) */
"  const nz=P.nozzles||[],nv=v=>v==null?'--':v;if(nz.length)R('Nozzle',(nz.length>1?'L '+nv(nz[1])+' / R '+nv(nz[0]):nv(nz[0]))+(P.nozzle_target>0&&nz.length==1?' / '+P.nozzle_target:'')+' C');\n"
"  if(P.bed!=null)R('Bed',P.bed+(P.bed_target>0?' / '+P.bed_target:'')+' C');\n"
"  if(P.chamber!=null)R('Chamber',P.chamber+' C');\n"
"  if(P.speed)R('Speed',SPD[P.speed]||P.speed);\n"
"  for(const a of P.ams||[]){const ht=a.id>=128,nm=ht?'AMS HT':'AMS '+(a.id+1);let v=(a.trays||[]).map((x,i)=>{const cur=P.tray_now==(ht?a.id:a.id*4+i);\n"
"   return x?'<span style=\"color:#'+esc(x.rgb)+'\">&#9679;</span> '+esc(x.type)+(cur?' (in use)':''):'<span style=\"color:#64748b\">&#9675;</span> empty'}).join(' &nbsp; ');\n"
"   if(a.hum>=0)v+=' &middot; humidity '+a.hum+' %';if(a.temp!=null)v+=' &middot; '+a.temp+' C';R(nm,v)}\n"
"  const al=(P.hms||[]).slice();if(P.error)al.unshift('error '+P.error.toString(16).toUpperCase());\n"
"  R('Printer alerts',al.length?al.map(esc).join(', '):'none',al.length?'#f59e0b':'#22c55e')}\n"
" if(PR.enabled&&F.plug&&F.plug!='none'){const pl=F.busy?'checking...':F.plug;let fv='Plug '+pl;\n"
"  if(F.follows)fv+=F.off_in_s>=0?' &middot; off in '+hm(Math.ceil(F.off_in_s/60)):(F.note?' &middot; '+esc(F.note):' &middot; follows the printer');\n"
"  R('Fan',fv,F.plug=='on'?'#22c55e':null)}\n"
" if(PR.enabled)R('Connection','Bambu cloud, '+(PR.conn=='connected'?'connected'+(PR.report_age_s>=0?' &middot; updated '+ago(PR.report_age_s)+' ago':''):(C[PR.conn]||PR.conn).toLowerCase()));\n"
" document.getElementById('prtab').innerHTML=rows;\n"
" document.getElementById('pracct').innerHTML=PR.signed_in?'<span class=ok style=\"font-weight:600\">Signed in</span><span class=hint style=\"margin:0\">as '+esc(PR.account)+'</span><button type=button class=alt onclick=prLogout()>Sign out</button>':'<span class=warn>Signed out</span>';\n"
" document.getElementById('prsignin').hidden=!!PR.signed_in;\n"
" const sel=document.getElementById('prsel');let o=PR.printers&&PR.printers.length?'':'<option value=\"\">'+(PR.signed_in?'No printers listed: press Refresh list':'Sign in first')+'</option>';\n"
" if(PR.serial&&!(PR.printers||[]).some(p=>p.serial==PR.serial))o+='<option value=\"'+esc(PR.serial)+'\">serial ending '+esc(PR.serial.slice(-4))+'</option>';\n"
" for(const p of PR.printers||[])o+='<option value=\"'+esc(p.serial)+'\">'+esc(p.name||p.model||'Printer')+(p.model&&p.name?' ('+esc(p.model)+')':'')+' &middot; serial ending '+esc(p.serial.slice(-4))+(p.online?'':' &middot; offline')+'</option>';\n"
" sel.innerHTML=o;sel.value=PR.serial||''}\n"
"async function prPost(what,body){const m=document.getElementById('prmsg');m.textContent='Talking to Bambu...';\n"
" try{const r=await(await fetch('/api/printer?do='+what,{method:'POST',body:JSON.stringify(body||{})})).json();m.textContent=r.msg||'';m.style.color=r.ok?'#22c55e':'#facc15';return r}\n"
" catch(e){m.textContent='No answer from the monitor';return {}}finally{prRefresh()}}\n"
"async function prLogin(){const pw=document.getElementById('prpw');await prPost('login',{email:document.getElementById('prem').value.trim(),password:pw.value,region:+document.getElementById('prreg').value});pw.value=''}\n"
"async function prCode(){await prPost('code',{code:document.getElementById('prcd').value.trim()});document.getElementById('prcd').value=''}\n"
"function prSelect(v){if(v)prPost('select',{serial:v})}\n"
"function prList(){prPost('list')}\n"
"function prLogout(){if(confirm('Sign out of Bambu? The token is deleted from this device.'))prPost('logout')}\n"
"function prRefreshNow(){prPost('refresh')}\n"
"async function prSave(){const r=await fetch('/api/settings',{method:'POST',body:JSON.stringify({printer_monitoring:document.getElementById('prm').checked?1:0,bambu_region:+document.getElementById('prreg').value,\n"
" fan_follows_printer:document.getElementById('prff').checked?1:0,fan_off_delay_min:+document.getElementById('prfd').value||0})});\n"
" document.getElementById('prmsg').textContent=r.ok?'Saved. Restarting...':'Error saving'}\n"
"async function sleepNow(){if(!confirm('Put the monitor to sleep? Readings, alarms and this page stop until you touch the screen.'))return;\n"
" const r=await fetch('/api/sleep',{method:'POST'});document.getElementById('msg').textContent=await r.text()}\n"
/* fork.10.2: one poll every 5 s, the two requests one after the other, so
   the page holds one connection to the device at a time */
"async function poll(){try{await refresh()}catch(e){}try{await prRefresh()}catch(e){}}\n"
"load();poll();hist();setInterval(poll,5000);setInterval(hist,60000);\n"
"</script></html>\n";

static esp_err_t h_root(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, k_page, HTTPD_RESP_USE_STRLEN);
}

// -------------------------------------------------------------------- status
static esp_err_t h_state(httpd_req_t *req)
{
    air_sample_t s;
    air_sample_clear(&s);
    if (s_get_sample) s_get_sample(&s);

    uint32_t status = 0;
    char sensor[96];
    if (!sen66_present()) {
        snprintf(sensor, sizeof(sensor), "not detected");
    } else if (sen66_read_status(&status) == ESP_OK) {
        sen66_status_text(status, sensor, sizeof(sensor));
    } else {
        snprintf(sensor, sizeof(sensor), "no response");
    }

    char json[1536]; // fork.6: +alarm reason, quiet time, raw gas ticks
    int n = snprintf(json, sizeof(json),
        "{\"name\":\"%s\",\"version\":\"%s\",\"id\":\"%s\",\"ip\":\"%s\","
        "\"rssi\":%d,\"mqtt\":%s,\"sensor\":\"%s\",\"age_s\":%u,",
        settings_get()->device_name, APP_VERSION, net_device_id(),
        net_ip()[0] ? net_ip() : "no IP", net_rssi(),
        ha_mqtt_connected() ? "true" : "false", sensor, (unsigned)s.age_s);
    n += snprintf(json + n, sizeof(json) - n, "\"ringing\":%s,\"snooze_s\":%u,\"quiet_s\":%u,",
                  sound_ringing() ? "true" : "false", (unsigned)sound_snooze_left_s(),
                  (unsigned)sound_quiet_left_s());
    if (s_alarm_reason) {
        // ASCII from app_main (metric label, number, unit): no quotes or
        // backslashes, but escape anyway so the JSON cannot break.
        char why[48], esc[2 * sizeof(why)];
        s_alarm_reason(why, sizeof(why));
        size_t j = 0;
        for (size_t i = 0; why[i] && j + 2 < sizeof(esc); i++) {
            if (why[i] == '"' || why[i] == '\\') esc[j++] = '\\';
            esc[j++] = why[i];
        }
        esc[j] = '\0';
        if (esc[0]) n += snprintf(json + n, sizeof(json) - n, "\"alarm_reason\":\"%s\",", esc);
    }
    if (s_gas_raw) {
        uint16_t rv, rn;
        if (s_gas_raw(&rv, &rn)) {
            if (rv != 0xFFFF) n += snprintf(json + n, sizeof(json) - n, "\"voc_raw\":%u,", rv);
            if (rn != 0xFFFF) n += snprintf(json + n, sizeof(json) - n, "\"nox_raw\":%u,", rn);
        }
    }

    uint32_t idle_s = 0; bool dimmed = false, idle_shown = false;
    ui_idle_debug(&idle_s, &dimmed, &idle_shown);
    n += snprintf(json + n, sizeof(json) - n,
                  "\"idle_s\":%u,\"dimmed\":%s,\"idle_view\":%s,",
                  (unsigned)idle_s, dimmed ? "true" : "false",
                  idle_shown ? "true" : "false");

    // Battery: it is the only thing that can be queried with USB unplugged, so
    // it is the tool for measuring real consumption while discharging.
    // "usb" is reported whenever the PMU answers, battery or not, so the
    // panel can show "USB power" on a device without a battery.
    pmu_status_t b;
    if (pmu_available() && pmu_read(&b) == ESP_OK) {
        n += snprintf(json + n, sizeof(json) - n, "\"usb\":%s,", b.vbus ? "true" : "false");
        if (b.present) {
            n += snprintf(json + n, sizeof(json) - n,
                          "\"bat_pct\":%d,\"bat_mv\":%u,\"charging\":%s,",
                          b.percent, b.millivolts, b.charging ? "true" : "false");
        }
    }

    for (int m = 0; m < AIR_METRIC_COUNT; m++) {
        if (!air_metric_in_use((air_metric_t)m)) continue; // fork.10: no sound meter
        const char *key = air_metric_key((air_metric_t)m);
        if (isnan(s.v[m])) {
            n += snprintf(json + n, sizeof(json) - n, "\"%s\":null,", key);
        } else {
            n += snprintf(json + n, sizeof(json) - n, "\"%s\":%.*f,", key,
                          air_metric_decimals((air_metric_t)m), s.v[m]);
        }
    }
    n += snprintf(json + n, sizeof(json) - n, "\"level\":\"%s\"",
                  s.valid ? air_level_text(air_overall(&s)) : "");
    // fork.10: internal RAM, now and the lowest since boot
    n += snprintf(json + n, sizeof(json) - n, ",\"heap_kb\":%u,\"heap_min_kb\":%u",
                  (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                  (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024));

    if (s_recal_status) {
        char recal[96];
        s_recal_status(recal, sizeof(recal));
        if (recal[0]) {
            n += snprintf(json + n, sizeof(json) - n, ",\"co2_recal\":\"%s\"", recal);
        }
    }
    n += snprintf(json + n, sizeof(json) - n, "}");

    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, json, n);
}

// ------------------------------------------------------------- settings
// Appends with snprintf semantics but never runs past the buffer: `*n` stops
// at len - 1 if the output is truncated (and the caller sees n >= len - 1).
static void jappend(char *buf, size_t len, int *n, const char *fmt, ...)
    __attribute__((format(printf, 4, 5)));
static void jappend(char *buf, size_t len, int *n, const char *fmt, ...)
{
    if (*n < 0 || (size_t)*n >= len - 1) return;
    va_list ap;
    va_start(ap, fmt);
    const int w = vsnprintf(buf + *n, len - *n, fmt, ap);
    va_end(ap);
    if (w < 0) return;
    *n = ((size_t)(*n + w) >= len) ? (int)len - 1 : *n + w;
}

// The alarm settings as flat JSON keys (no braces, no leading comma), shared
// by GET /api/settings and the backup so a backup restores through the same
// POST /api/settings. Rules are rule_<metric key>_en/_on/_off.
static void json_alarm(char *buf, size_t len, int *n, const settings_t *c)
{
    jappend(buf, len, n, "\"alarm_volume\":%u", c->alarm_volume);
    for (int i = 0; i < AIR_METRIC_COUNT; i++) {
        const air_metric_t m = (air_metric_t)i;
        if (!air_metric_in_use(m)) continue; // fork.10: no noise rule
        const char *k = air_metric_key(m);
        const int dec = air_metric_decimals(m) ? 1 : 0;
        const alarm_rule_t *r = &c->alarm_rule[m];
        jappend(buf, len, n, ",\"rule_%s_en\":%d,\"rule_%s_on\":%.*f,\"rule_%s_off\":%.*f",
                k, r->enabled ? 1 : 0, k, dec, r->on, k, dec, r->off);
    }
    jappend(buf, len, n,
            ",\"alarm_voc_rise_en\":%d,\"alarm_voc_rise\":%u,\"alarm_voc_rise_min\":%u"
            ",\"alarm_beep_on_ms\":%u,\"alarm_beep_off_ms\":%u,\"alarm_beep_hz\":%u"
            ",\"alarm_ring_s\":%u,\"alarm_snooze_min\":%u",
            c->alarm_voc_rise_enabled ? 1 : 0, c->alarm_voc_rise, c->alarm_voc_rise_min,
            c->alarm_beep_on_ms, c->alarm_beep_off_ms, c->alarm_beep_hz,
            c->alarm_ring_s, c->alarm_snooze_min);
}

// fork.6 keys, shared by GET /api/settings and the backup (leading comma).
static void json_fork6(char *buf, size_t len, int *n, const settings_t *c)
{
    jappend(buf, len, n, ",\"brightness_min\":%u,\"show_units\":%d,\"alarm_quiet_min\":%u",
            c->brightness_min, c->show_units ? 1 : 0, c->alarm_quiet_min);
    // fork.9 (same GET and backup path)
    jappend(buf, len, n, ",\"clock_brightness\":%u,\"default_page\":%u,\"large_text\":%d",
            c->clock_brightness, c->default_page, c->large_text ? 1 : 0);
    // fork.10 (same GET and backup path)
    jappend(buf, len, n, ",\"printer_monitoring\":%d,\"bambu_region\":%u",
            c->printer_monitoring ? 1 : 0, c->bambu_region);
    jappend(buf, len, n, ",\"fan_follows_printer\":%d,\"fan_off_delay_min\":%u", // fork.10.2
            c->fan_follows_printer ? 1 : 0, c->fan_off_delay_min);
}

// Ranges and suggested defaults of every rule, for the panel's table and its
// help text. Only in GET /api/settings, not in the backup.
static void json_rule_meta(char *buf, size_t len, int *n)
{
    jappend(buf, len, n, "\"rules\":[");
    bool first = true;
    for (int i = 0; i < AIR_METRIC_COUNT; i++) {
        const air_metric_t m = (air_metric_t)i;
        if (!air_metric_in_use(m)) continue; // fork.10: no sound meter
        const alarm_limits_t *l = alarm_rule_limits(m);
        const int dec = air_metric_decimals(m) ? 1 : 0;
        jappend(buf, len, n,
                "%s{\"k\":\"%s\",\"name\":\"%s\",\"unit\":\"%s\",\"dec\":%d,"
                "\"min\":%.*f,\"max\":%.*f,\"d_on\":%.*f,\"d_off\":%.*f,\"d_en\":%d}",
                first ? "" : ",", air_metric_key(m), air_metric_label(m),
                air_metric_unit_ui(m), dec, dec, l->min, dec, l->max,
                dec, l->on, dec, l->off, l->enabled ? 1 : 0);
        first = false;
    }
    jappend(buf, len, n,
            "],\"rise_d\":%d,\"rise_min_d\":%d,\"rise_max\":%d,\"rise_min_max\":%d",
            ALARM_VOC_RISE_DEFAULT, ALARM_VOC_RISE_MIN_DEFAULT,
            ALARM_VOC_RISE_MAX, ALARM_VOC_RISE_MIN_MAX);
}

#define SETTINGS_JSON_MAX 4096

static esp_err_t h_settings_get(httpd_req_t *req)
{
    const settings_t *c = settings_get();
    char *json = malloc(SETTINGS_JSON_MAX);
    if (!json) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "out of memory");
        return ESP_FAIL;
    }
    int n = 0;
    // Passwords are never returned; the form leaves them blank and they only
    // change if something is typed.
    jappend(json, SETTINGS_JSON_MAX, &n,
        "{\"wifi_ssid\":\"%s\",\"mqtt_uri\":\"%s\",\"mqtt_user\":\"%s\","
        "\"mqtt_prefix\":\"%s\",\"device_name\":\"%s\",\"lang\":\"%s\","
        "\"tz\":\"%s\",\"ntp\":\"%s\","
        "\"brightness\":%u,\"night_brightness\":%u,\"screen_timeout_s\":%u,"
        "\"page_dwell_s\":%u,\"chart_span_min\":%u,\"pages_mask\":%u,"
        "\"temp_offset\":%.1f,\"altitude_m\":%u,\"co2_asc\":%d,"
        "\"tapo_host\":\"%s\",\"tapo_user\":\"%s\",",
        c->wifi_ssid, c->mqtt_uri, c->mqtt_user, c->mqtt_prefix, c->device_name, c->lang,
        c->tz, c->ntp, c->brightness, c->night_brightness, c->screen_timeout_s,
        c->page_dwell_s, c->chart_span_min, c->pages_mask,
        c->temp_offset_dc / 10.0f, c->altitude_m, c->co2_asc ? 1 : 0,
        c->tapo_host, c->tapo_user);
    json_alarm(json, SETTINGS_JSON_MAX, &n, c);
    json_fork6(json, SETTINGS_JSON_MAX, &n, c);
    jappend(json, SETTINGS_JSON_MAX, &n, ",");
    json_rule_meta(json, SETTINGS_JSON_MAX, &n);
    jappend(json, SETTINGS_JSON_MAX, &n, "}");

    esp_err_t err;
    if (n >= SETTINGS_JSON_MAX - 1) {
        ESP_LOGE(TAG, "settings JSON truncated");
        err = httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "settings too large");
    } else {
        httpd_resp_set_type(req, "application/json");
        err = httpd_resp_send(req, json, n);
    }
    free(json);
    return err;
}

static void copy_str(const cJSON *root, const char *key, char *dst, size_t len,
                     bool skip_if_empty)
{
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(root, key);
    if (!cJSON_IsString(it) || !it->valuestring) return;
    if (skip_if_empty && it->valuestring[0] == '\0') return;
    strlcpy(dst, it->valuestring, len);
}

// The <input>s arrive as strings even when numeric, so both forms are
// accepted.
static bool get_num(const cJSON *root, const char *key, double *out)
{
    const cJSON *it = cJSON_GetObjectItemCaseSensitive(root, key);
    // Non-finite values (NaN, inf) are ignored: converting them to an integer
    // field is undefined behaviour in C.
    if (cJSON_IsNumber(it)) {
        if (!isfinite(it->valuedouble)) return false;
        *out = it->valuedouble;
        return true;
    }
    if (cJSON_IsString(it) && it->valuestring && it->valuestring[0]) {
        // strtod rather than atof: text that is not a number is ignored
        // instead of silently becoming 0.
        char *end = NULL;
        const double v = strtod(it->valuestring, &end);
        if (end == it->valuestring || !isfinite(v)) return false;
        *out = v;
        return true;
    }
    return false;
}

// Clamps before converting: a negative or huge double cast straight to an
// unsigned type is undefined behaviour in C.
static uint16_t num_u16(double d, uint16_t lo, uint16_t hi)
{
    if (!(d >= lo)) return lo; // also catches NAN
    if (d > hi) return hi;
    return (uint16_t)lrint(d);
}

static void reboot_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(700)); // let the HTTP response go out
    esp_restart();
}

static esp_err_t h_settings_post(httpd_req_t *req)
{
    // The full form (ten alarm rules included) is about 2 KB; restore files
    // are similar. 4 KB leaves room without inviting abuse.
    if (req->content_len == 0 || req->content_len > 4096) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid body");
        return ESP_FAIL;
    }
    char *body = malloc(req->content_len + 1);
    if (!body) return ESP_FAIL;

    int got = 0;
    while (got < (int)req->content_len) {
        int r = httpd_req_recv(req, body + got, req->content_len - got);
        if (r <= 0) { free(body); return ESP_FAIL; }
        got += r;
    }
    body[got] = '\0';

    cJSON *root = cJSON_Parse(body);
    free(body);
    if (!root) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "invalid JSON");
        return ESP_FAIL;
    }

    // Parse into a copy and publish it only after validation. The sensor task
    // reads the alarm rules every second and must not see a rule that is
    // half-written or not yet validated (for example re-arm above alert,
    // which would trigger and clear in the same second).
    settings_t *const live = settings_get();
    settings_t *c = malloc(sizeof(*c));
    if (!c) {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "out of memory");
        return ESP_FAIL;
    }
    *c = *live;
    copy_str(root, "wifi_ssid", c->wifi_ssid, sizeof(c->wifi_ssid), false);
    copy_str(root, "wifi_pass", c->wifi_pass, sizeof(c->wifi_pass), true);
    copy_str(root, "mqtt_uri", c->mqtt_uri, sizeof(c->mqtt_uri), false);
    copy_str(root, "mqtt_user", c->mqtt_user, sizeof(c->mqtt_user), false);
    copy_str(root, "mqtt_pass", c->mqtt_pass, sizeof(c->mqtt_pass), true);
    copy_str(root, "mqtt_prefix", c->mqtt_prefix, sizeof(c->mqtt_prefix), true);
    copy_str(root, "device_name", c->device_name, sizeof(c->device_name), true);
    copy_str(root, "lang", c->lang, sizeof(c->lang), true);
    copy_str(root, "tz", c->tz, sizeof(c->tz), true);
    copy_str(root, "ntp", c->ntp, sizeof(c->ntp), true);
    copy_str(root, "tapo_host", c->tapo_host, sizeof(c->tapo_host), false);
    copy_str(root, "tapo_user", c->tapo_user, sizeof(c->tapo_user), false);
    copy_str(root, "tapo_pass", c->tapo_pass, sizeof(c->tapo_pass), true);

    double d;
    if (get_num(root, "brightness", &d))       c->brightness = (uint8_t)(d < 1 ? 1 : (d > 255 ? 255 : d));
    if (get_num(root, "night_brightness", &d)) c->night_brightness = (uint8_t)(d < 0 ? 0 : (d > 255 ? 255 : d));
    if (get_num(root, "screen_timeout_s", &d)) c->screen_timeout_s = num_u16(d, 0, UINT16_MAX);
    if (get_num(root, "page_dwell_s", &d))     c->page_dwell_s = num_u16(d, 0, UINT16_MAX);
    if (get_num(root, "chart_span_min", &d))   c->chart_span_min = (uint16_t)(d < 5 ? 5 : (d > 1440 ? 1440 : d));
    if (get_num(root, "pages_mask", &d))       c->pages_mask = (uint8_t)(d < 1 ? 1 : (d > 63 ? 63 : d));
    if (get_num(root, "temp_offset", &d))      c->temp_offset_dc = (int16_t)lrint((d < -50 ? -50 : (d > 50 ? 50 : d)) * 10.0);
    if (get_num(root, "altitude_m", &d))       c->altitude_m = (uint16_t)(d < 0 ? 0 : (d > 3000 ? 3000 : d));
    if (get_num(root, "co2_asc", &d))          c->co2_asc = (d != 0);
    if (get_num(root, "alarm_volume", &d))     c->alarm_volume = (uint8_t)(d < 0 ? 0 : (d > 100 ? 100 : d));

    // Alarm rules. The upstream CO2 keys are still accepted (a backup made
    // with upstream firmware), and the rule_co2_* keys win if both appear.
    if (get_num(root, "alarm_enabled", &d))   c->alarm_rule[AIR_CO2].enabled = (d != 0);
    if (get_num(root, "alarm_co2_ppm", &d))   c->alarm_rule[AIR_CO2].on = (float)d;
    if (get_num(root, "alarm_clear_ppm", &d)) c->alarm_rule[AIR_CO2].off = (float)d;
    for (int i = 0; i < AIR_METRIC_COUNT; i++) {
        if (!air_metric_in_use((air_metric_t)i)) continue; // fork.10
        const char *k = air_metric_key((air_metric_t)i);
        alarm_rule_t *r = &c->alarm_rule[i];
        char key[32];
        snprintf(key, sizeof(key), "rule_%s_en", k);
        if (get_num(root, key, &d)) r->enabled = (d != 0);
        snprintf(key, sizeof(key), "rule_%s_on", k);
        if (get_num(root, key, &d)) r->on = (float)d;
        snprintf(key, sizeof(key), "rule_%s_off", k);
        if (get_num(root, key, &d)) r->off = (float)d;
    }
    if (get_num(root, "alarm_voc_rise_en", &d))  c->alarm_voc_rise_enabled = (d != 0);
    if (get_num(root, "alarm_voc_rise", &d))     c->alarm_voc_rise = num_u16(d, 1, ALARM_VOC_RISE_MAX);
    if (get_num(root, "alarm_voc_rise_min", &d)) c->alarm_voc_rise_min = (uint8_t)num_u16(d, 1, ALARM_VOC_RISE_MIN_MAX);
    if (get_num(root, "alarm_beep_on_ms", &d))   c->alarm_beep_on_ms = num_u16(d, ALARM_BEEP_MS_MIN, ALARM_BEEP_MS_MAX);
    if (get_num(root, "alarm_beep_off_ms", &d))  c->alarm_beep_off_ms = num_u16(d, ALARM_BEEP_MS_MIN, ALARM_BEEP_MS_MAX);
    if (get_num(root, "alarm_beep_hz", &d))      c->alarm_beep_hz = num_u16(d, ALARM_BEEP_HZ_MIN, ALARM_BEEP_HZ_MAX);
    if (get_num(root, "alarm_ring_s", &d))       c->alarm_ring_s = num_u16(d, ALARM_RING_S_MIN, ALARM_RING_S_MAX);
    if (get_num(root, "alarm_snooze_min", &d))   c->alarm_snooze_min = num_u16(d, 1, ALARM_SNOOZE_MAX_MIN);
    if (get_num(root, "alarm_quiet_min", &d))    c->alarm_quiet_min = num_u16(d, 0, ALARM_QUIET_MAX_MIN);
    if (get_num(root, "brightness_min", &d))     c->brightness_min = (uint8_t)num_u16(d, 0, SETTINGS_BRIGHTNESS_MIN_MAX);
    if (get_num(root, "show_units", &d))         c->show_units = (d != 0);
    if (get_num(root, "clock_brightness", &d))   c->clock_brightness = (uint8_t)num_u16(d, 1, 255);
    if (get_num(root, "default_page", &d))       c->default_page = (uint8_t)num_u16(d, 0, SETTINGS_PAGE_CLOCK);
    if (get_num(root, "large_text", &d))         c->large_text = (d != 0);
    // fork.10: printer monitoring master switch and region (the account,
    // token and printer are set through /api/printer, not this form)
    if (get_num(root, "printer_monitoring", &d)) c->printer_monitoring = (d != 0);
    if (get_num(root, "bambu_region", &d))       c->bambu_region = (d == 1) ? 1 : 0;
    if (get_num(root, "fan_follows_printer", &d)) c->fan_follows_printer = (d != 0);       // fork.10.2
    if (get_num(root, "fan_off_delay_min", &d))   c->fan_off_delay_min = num_u16(d, 0, SETTINGS_FAN_DELAY_MAX);
    cJSON_Delete(root);
    settings_sanitize_display(c); // brightness never below its floor

    // Hysteresis only exists if the re-arm level is BELOW the alert level.
    // Equal or reversed, the alert would trigger and cancel in the same
    // sample: better to correct it here than leave the device beeping.
    for (int i = 0; i < AIR_METRIC_COUNT; i++) {
        if (alarm_rule_sanitize((air_metric_t)i, &c->alarm_rule[i])) {
            ESP_LOGW(TAG, "%s alarm thresholds adjusted to %.1f / %.1f",
                     air_metric_label((air_metric_t)i),
                     c->alarm_rule[i].on, c->alarm_rule[i].off);
        }
    }

    // The form never sets last_fan_clean, but the sensor task may have
    // stored a new one (weekly fan clean) since the copy was taken: keep it.
    c->last_fan_clean = live->last_fan_clean;
    *live = *c;
    free(c);
    c = live;

    display_set_brightness(c->brightness); // this one is noticeable instantly
    sound_set_volume(c->alarm_volume);     // so the test button uses the new one
    sound_ring_config(c->alarm_beep_on_ms, c->alarm_beep_off_ms,
                      c->alarm_beep_hz, c->alarm_ring_s);

    esp_err_t err = settings_save();
    if (err != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "could not save");
        return ESP_FAIL;
    }
    httpd_resp_sendstr(req, "ok");
    // Restarting is the honest way to apply network, MQTT, pages and sensor
    // settings all at once, with no half-applied state.
    xTaskCreate(reboot_task, "reboot", 2048, NULL, 5, NULL);
    return ESP_OK;
}

// ----------------------------------------------------------- maintenance
// Settings backup. By default WITHOUT passwords: this panel has no login, and
// anyone on the network could download the WiFi one. With ?secrets=1 they are
// included, which is the only way to restore in one go after a full wipe, but
// that is something the user asks for knowingly.
static esp_err_t h_backup(httpd_req_t *req)
{
    bool con_secretos = false;
    char q[32];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK) {
        char v[8];
        if (httpd_query_key_value(q, "secrets", v, sizeof(v)) == ESP_OK && v[0] == '1') {
            con_secretos = true;
        }
    }

    const settings_t *c = settings_get();
    char *json = malloc(SETTINGS_JSON_MAX);
    if (!json) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "out of memory");
        return ESP_FAIL;
    }
    int n = 0;
    // fork.6: a marker so the panel can refuse to restore files that are not
    // backups made here (it still accepts older backups by their keys).
    jappend(json, SETTINGS_JSON_MAX, &n,
        "{\"backup_of\":\"monitor-sen66\",\"backup_version\":\"%s\","
        "\"wifi_ssid\":\"%s\",\"mqtt_uri\":\"%s\",\"mqtt_user\":\"%s\","
        "\"mqtt_prefix\":\"%s\",\"device_name\":\"%s\",\"lang\":\"%s\","
        "\"tz\":\"%s\",\"ntp\":\"%s\",\"brightness\":%u,"
        "\"night_brightness\":%u,\"screen_timeout_s\":%u,\"page_dwell_s\":%u,"
        "\"chart_span_min\":%u,\"pages_mask\":%u,\"temp_offset\":%.1f,"
        "\"altitude_m\":%u,\"co2_asc\":%d,"
        "\"tapo_host\":\"%s\",\"tapo_user\":\"%s\",",
        APP_VERSION,
        c->wifi_ssid, c->mqtt_uri, c->mqtt_user, c->mqtt_prefix, c->device_name,
        c->lang, c->tz, c->ntp, c->brightness, c->night_brightness,
        c->screen_timeout_s, c->page_dwell_s, c->chart_span_min, c->pages_mask,
        c->temp_offset_dc / 10.0, c->altitude_m, c->co2_asc ? 1 : 0,
        c->tapo_host, c->tapo_user);
    json_alarm(json, SETTINGS_JSON_MAX, &n, c);
    json_fork6(json, SETTINGS_JSON_MAX, &n, c);

    if (con_secretos) {
        jappend(json, SETTINGS_JSON_MAX, &n,
                ",\"wifi_pass\":\"%s\",\"mqtt_pass\":\"%s\",\"tapo_pass\":\"%s\"",
                c->wifi_pass, c->mqtt_pass, c->tapo_pass);
    }
    jappend(json, SETTINGS_JSON_MAX, &n, "}");
    if (n >= SETTINGS_JSON_MAX - 1) {
        ESP_LOGE(TAG, "backup JSON truncated");
        free(json);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "backup too large");
        return ESP_FAIL;
    }

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Content-Disposition",
                       "attachment; filename=\"monitor-sen66.json\"");
    httpd_resp_send(req, json, n);
    free(json);
    return ESP_OK;
}

// History as CSV: one row per minute with data, oldest first. Used by the
// chart in the panel and by the "Download CSV" button (?download=1).
// ?span=minutes, 5..1440, default 180. Streamed in chunks so the whole file
// never has to sit in RAM; the series themselves go to PSRAM when available.
static esp_err_t h_history(httpd_req_t *req)
{
    const air_history_t *h = s_get_history ? s_get_history() : NULL;
    if (!h) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "history not available");
        return ESP_FAIL;
    }

    int span_min = 180;
    bool download = false;
    char q[48];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK) {
        char v[8];
        if (httpd_query_key_value(q, "span", v, sizeof(v)) == ESP_OK) span_min = atoi(v);
        if (httpd_query_key_value(q, "download", v, sizeof(v)) == ESP_OK) download = (v[0] == '1');
    }
    if (span_min < 5) span_min = 5;
    if (span_min > 1440) span_min = 1440;

    const uint32_t slot_s = h->slot_seconds ? h->slot_seconds : 60;
    int pts = (int)((uint32_t)span_min * 60 / slot_s);
    if (pts < 1) pts = 1;
    if (pts > AIR_HIST_SLOTS) pts = AIR_HIST_SLOTS;
    const int64_t last_slot = h->cur_slot;

    const size_t bytes = sizeof(float) * (size_t)pts * AIR_METRIC_COUNT;
    float *buf = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM);
    if (!buf) buf = malloc(bytes);
    if (!buf) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "out of memory");
        return ESP_FAIL;
    }
    for (int m = 0; m < AIR_METRIC_COUNT; m++) {
        air_history_series(h, (air_metric_t)m, (uint32_t)pts * slot_s, buf + (size_t)m * pts, pts);
    }

    httpd_resp_set_type(req, "text/csv");
    if (download) {
        httpd_resp_set_hdr(req, "Content-Disposition",
                           "attachment; filename=\"monitor-sen66-history.csv\"");
    }

    char chunk[1024];
    int n = snprintf(chunk, sizeof(chunk), "time,epoch");
    for (int m = 0; m < AIR_METRIC_COUNT; m++) {
        if (!air_metric_in_use((air_metric_t)m)) continue; // fork.10
        n += snprintf(chunk + n, sizeof(chunk) - n, ",%s", air_metric_key((air_metric_t)m));
    }
    n += snprintf(chunk + n, sizeof(chunk) - n, "\n");

    esp_err_t err = ESP_OK;
    for (int i = 0; i < pts && last_slot >= 0 && err == ESP_OK; i++) {
        bool any = false;
        for (int m = 0; m < AIR_METRIC_COUNT; m++) {
            if (air_metric_in_use((air_metric_t)m) && !isnan(buf[(size_t)m * pts + i])) { any = true; break; }
        }
        if (!any) continue;

        const time_t t = (time_t)((last_slot - (pts - 1 - i)) * (int64_t)slot_s);
        struct tm tmv;
        localtime_r(&t, &tmv);
        char ts[24];
        strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M", &tmv);
        char row[200];
        int rn = snprintf(row, sizeof(row), "%s,%lld", ts, (long long)t);
        for (int m = 0; m < AIR_METRIC_COUNT; m++) {
            if (!air_metric_in_use((air_metric_t)m)) continue;
            const float v = buf[(size_t)m * pts + i];
            if (isnan(v)) rn += snprintf(row + rn, sizeof(row) - rn, ",");
            else rn += snprintf(row + rn, sizeof(row) - rn, ",%.*f",
                                air_metric_decimals((air_metric_t)m), v);
        }
        rn += snprintf(row + rn, sizeof(row) - rn, "\n");

        if (n + rn >= (int)sizeof(chunk)) {
            err = httpd_resp_send_chunk(req, chunk, n);
            n = 0;
        }
        memcpy(chunk + n, row, rn);
        n += rn;
    }
    if (err == ESP_OK && n) err = httpd_resp_send_chunk(req, chunk, n);
    if (err == ESP_OK) err = httpd_resp_send_chunk(req, NULL, 0);
    free(buf);
    return err;
}

// Speaker test: without this there is no way to know whether audio works
// without waiting for an alarm to trigger.
static esp_err_t h_beep(httpd_req_t *req)
{
    if (!sound_available()) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no audio");
        return ESP_FAIL;
    }
    // ?alarm=1 plays the real repeating alarm, to hear it and test silencing.
    char q[16], v[4];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK &&
        httpd_query_key_value(q, "alarm", v, sizeof(v)) == ESP_OK && v[0] == '1') {
        if (sound_snooze_left_s() || sound_quiet_left_s()) {
            httpd_resp_sendstr(req, "alerts are snoozed or quiet after a silence: "
                                    "press Cancel snooze to test the alarm");
            return ESP_OK;
        }
        sound_ring_start();
        httpd_resp_sendstr(req, "alarm ringing (silence it here or by touching the screen)");
        return ESP_OK;
    }
    sound_play(SOUND_TEST);
    httpd_resp_sendstr(req, "ok");
    return ESP_OK;
}

// Silence the alarm that is ringing now. fork.6: every alert then stays quiet
// for alarm_quiet_min minutes (0 = the next alarm rings straight away).
static esp_err_t h_silence(httpd_req_t *req)
{
    const uint16_t q = settings_get()->alarm_quiet_min;
    sound_silence(q);
    char msg[64];
    if (q) snprintf(msg, sizeof(msg), "alarm silenced; quiet for %u min", q);
    else snprintf(msg, sizeof(msg), "alarm silenced");
    return httpd_resp_sendstr(req, msg);
}

// Snooze every alert for ?min=N minutes (default: the alarm_snooze_min setting);
// min=0 cancels the snooze.
static esp_err_t h_snooze(httpd_req_t *req)
{
    int minutes = settings_get()->alarm_snooze_min;
    char q[24], v[8];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK &&
        httpd_query_key_value(q, "min", v, sizeof(v)) == ESP_OK) {
        minutes = atoi(v);
    }
    if (minutes < 0) minutes = 0;
    if (minutes > ALARM_SNOOZE_MAX_MIN) minutes = ALARM_SNOOZE_MAX_MIN;
    sound_snooze((uint32_t)minutes);
    char msg[48];
    if (minutes) snprintf(msg, sizeof(msg), "alerts snoozed for %d min", minutes);
    else snprintf(msg, sizeof(msg), "snooze cancelled");
    return httpd_resp_sendstr(req, msg);
}

// Fan smart plug: ?do=on|off|status. Blocks this server task while it talks
// to the plug (tapo.h), which is fine for a panel used by one person.
static esp_err_t h_tapo(httpd_req_t *req)
{
    tapo_action_t a = TAPO_STATUS;
    char q[24], v[8];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK &&
        httpd_query_key_value(q, "do", v, sizeof(v)) == ESP_OK) {
        if (strcmp(v, "on") == 0) a = TAPO_ON;
        else if (strcmp(v, "off") == 0) a = TAPO_OFF;
    }
    // fork.10.2: a manual switch wins over "Fan follows the printer" until
    // the next print event
    if (a != TAPO_STATUS) bambu_fan_manual(a == TAPO_ON);
    tapo_result_t r;
    tapo_run(a, &r);
    // msg is ASCII from tapo.c with no quotes or backslashes, but escape
    // anyway so a future message cannot break the JSON.
    char msg[2 * sizeof(r.msg)];
    size_t j = 0;
    for (size_t i = 0; r.msg[i] && j + 2 < sizeof(msg); i++) {
        if (r.msg[i] == '"' || r.msg[i] == '\\') msg[j++] = '\\';
        msg[j++] = r.msg[i];
    }
    msg[j] = '\0';
    char json[384]; // fits the longest escaped msg
    int n = snprintf(json, sizeof(json), "{\"ok\":%s,\"on\":%s,\"unconfirmed\":%s,\"msg\":\"%s\"}",
                     r.ok ? "true" : "false", r.on ? "true" : "false",
                     r.unconfirmed ? "true" : "false", msg);
    if (n < 0 || n >= (int)sizeof(json)) n = snprintf(json, sizeof(json), "{\"ok\":false,\"on\":false,\"msg\":\"reply too long\"}");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, json, n);
}

static esp_err_t h_fanclean(httpd_req_t *req)
{
    // The command used to be sent straight to the sensor WHILE MEASURING,
    // where the datasheet says it is not executed: the button did nothing. Now
    // it is queued and sensor_task stops, cleans and restarts.
    if (!s_fanclean || !s_fanclean()) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                            "not possible right now: the sensor is not ready or a clean or recalibration is already running");
        return ESP_FAIL;
    }
    return httpd_resp_sendstr(req, "cleaning (about 12 s without readings)");
}

// Forced CO2 recalibration. Here it is only validated and queued: the command
// requires measurement stopped, and stopping it from this thread would clash
// with the reading the sensor task does every second.
static esp_err_t h_co2recal(httpd_req_t *req)
{
    char q[48], v[8];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK ||
        httpd_query_key_value(q, "ppm", v, sizeof(v)) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "missing ppm");
        return ESP_FAIL;
    }
    const int ppm = atoi(v);
    if (ppm < 400 || ppm > 2000) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST,
                            "the reference must be between 400 and 2000 ppm");
        return ESP_FAIL;
    }
    if (!s_recal_request || !s_recal_request((uint16_t)ppm)) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR,
                            "not possible right now: the sensor is not measuring or one is already running");
        return ESP_FAIL;
    }
    return httpd_resp_sendstr(req, "recalibrating, takes a few seconds...");
}

// Diagnostics: stop or start the sensor's measurement. Stopped, the fan stops,
// which is what allows measuring how much noise it adds. Nothing is measured
// meanwhile.
static esp_err_t h_fan(httpd_req_t *req)
{
    char q[32], v[8];
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK ||
        httpd_query_key_value(q, "on", v, sizeof(v)) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "missing on=0|1");
        return ESP_FAIL;
    }
    if (!s_fan || !s_fan(v[0] == '1')) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "the sensor is not available");
        return ESP_FAIL;
    }
    return httpd_resp_sendstr(req, v[0] == '1' ? "measuring" : "stopped (nothing is measured)");
}

// Live brightness while the slider is dragged. Does NOT save: the saved value
// remains whatever is in NVS until Save is pressed. Without this the slider is
// blind and you have to restart to see the result.
static esp_err_t h_brightness(httpd_req_t *req)
{
    char q[32], v[8], raw[4];
    // fork.9.1: restore=1 ends a preview (the clock slider sends it 2 s after
    // the last movement): back to what the screen should show right now.
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK &&
        httpd_query_key_value(q, "restore", raw, sizeof(raw)) == ESP_OK && raw[0] == '1') {
        if (s_bright_restore) s_bright_restore();
        return httpd_resp_sendstr(req, "ok");
    }
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) != ESP_OK ||
        httpd_query_key_value(q, "v", v, sizeof(v)) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "missing v");
        return ESP_FAIL;
    }
    int b = atoi(v);
    // fork.9: raw=1 is the clock-mode preview, which brightness_min does not
    // floor (see settings_sanitize_display).
    const bool is_raw = httpd_query_key_value(q, "raw", raw, sizeof(raw)) == ESP_OK && raw[0] == '1';
    const int bmin = is_raw ? 1 : settings_get()->brightness_min; // fork.6
    if (b < bmin) b = bmin;
    if (b < 1) b = 1;
    if (b > 255) b = 255;
    display_set_brightness((uint8_t)b);
    return httpd_resp_sendstr(req, "ok");
}

static esp_err_t h_reboot(httpd_req_t *req)
{
    httpd_resp_sendstr(req, "ok");
    xTaskCreate(reboot_task, "reboot", 2048, NULL, 5, NULL);
    return ESP_OK;
}

// --------------------------------------------------------------------- OTA
static esp_err_t h_ota(httpd_req_t *req)
{
    const esp_partition_t *part = esp_ota_get_next_update_partition(NULL);
    if (!part) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "no OTA partition");
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "OTA to '%s', %u bytes", part->label, (unsigned)req->content_len);

    esp_ota_handle_t ota;
    if (esp_ota_begin(part, req->content_len, &ota) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "ota_begin");
        return ESP_FAIL;
    }

    char buf[1024];
    int remaining = req->content_len;
    while (remaining > 0) {
        int r = httpd_req_recv(req, buf, remaining < (int)sizeof(buf) ? remaining : (int)sizeof(buf));
        if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;
        if (r <= 0) {
            esp_ota_abort(ota);
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "upload interrupted");
            return ESP_FAIL;
        }
        if (esp_ota_write(ota, buf, r) != ESP_OK) {
            esp_ota_abort(ota);
            httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "ota_write");
            return ESP_FAIL;
        }
        remaining -= r;
    }

    if (esp_ota_end(ota) != ESP_OK || esp_ota_set_boot_partition(part) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "invalid image");
        return ESP_FAIL;
    }
    httpd_resp_sendstr(req, "ok");
    xTaskCreate(reboot_task, "reboot", 2048, NULL, 5, NULL);
    return ESP_OK;
}

// -------------------------------------------------------------------- start
// fork.10: Bambu printer monitoring. GET: status, account and printer
// list. POST ?do=login|code|select|list|logout with a small JSON body. The
// password is only passed through to bambu_web_login() and the body that
// held it is wiped.
#define PRINTER_JSON_MAX 8192
static esp_err_t h_printer_get(httpd_req_t *req)
{
    char *out = heap_caps_malloc(PRINTER_JSON_MAX, MALLOC_CAP_SPIRAM);
    if (!out) out = malloc(PRINTER_JSON_MAX);
    if (!out) return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "out of memory");
    const int n = bambu_web_state(out, PRINTER_JSON_MAX);
    httpd_resp_set_type(req, "application/json");
    const esp_err_t e = httpd_resp_send(req, out, n);
    free(out);
    return e;
}

static esp_err_t h_printer_post(httpd_req_t *req)
{
    char q[32], what[12] = "";
    if (httpd_req_get_url_query_str(req, q, sizeof(q)) == ESP_OK)
        httpd_query_key_value(q, "do", what, sizeof(what));
    char body[512] = "";
    if (req->content_len >= sizeof(body)) return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "body too long");
    int got = 0;
    while (got < (int)req->content_len) {
        const int r = httpd_req_recv(req, body + got, req->content_len - got);
        if (r <= 0) return ESP_FAIL;
        got += r;
    }
    body[got] = '\0';
    cJSON *root = got ? cJSON_Parse(body) : NULL;
    const cJSON *jm = cJSON_GetObjectItemCaseSensitive(root, "email");
    const cJSON *jp = cJSON_GetObjectItemCaseSensitive(root, "password");
    const cJSON *jc = cJSON_GetObjectItemCaseSensitive(root, "code");
    const cJSON *js = cJSON_GetObjectItemCaseSensitive(root, "serial");
    double reg = 0;
    get_num(root, "region", &reg);
    const char *em = cJSON_IsString(jm) ? jm->valuestring : "";
    const char *pw = cJSON_IsString(jp) ? jp->valuestring : "";
    char out[512];
    int n;
    if (!strcmp(what, "login")) n = bambu_web_login(em, pw, (int)reg, out, sizeof(out));
    else if (!strcmp(what, "code")) n = bambu_web_code(cJSON_IsString(jc) ? jc->valuestring : "", out, sizeof(out));
    else if (!strcmp(what, "select")) n = bambu_web_select(cJSON_IsString(js) ? js->valuestring : "", out, sizeof(out));
    else if (!strcmp(what, "list")) n = bambu_web_list(out, sizeof(out));
    else if (!strcmp(what, "logout")) n = bambu_web_logout(out, sizeof(out));
    else if (!strcmp(what, "refresh")) n = bambu_web_refresh(out, sizeof(out)); // fork.10.2
    else n = snprintf(out, sizeof(out), "{\"ok\":false,\"step\":\"\",\"msg\":\"unknown action\"}");
    if (cJSON_IsString(jp) && jp->valuestring) memset(jp->valuestring, 0, strlen(jp->valuestring));
    cJSON_Delete(root);
    memset(body, 0, sizeof(body)); // it held the password
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_send(req, out, n);
}

// fork.10: Sleep. The reply goes first; sensor_task waits 1.5 s before it
// stops the web server and WiFi.
static esp_err_t h_sleep(httpd_req_t *req)
{
    if (!s_sleep || !s_sleep()) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "cannot sleep now");
        return ESP_FAIL;
    }
    return httpd_resp_sendstr(req, "Going to sleep: the web page stops answering. Touch the screen to wake it.");
}

void webcfg_stop(void)
{
    if (!s_server) return;
    httpd_stop(s_server);
    s_server = NULL;
    ESP_LOGI(TAG, "web server stopped");
}

esp_err_t webcfg_start(webcfg_sample_fn get_sample)
{
    s_get_sample = get_sample;
    if (s_server) return ESP_OK; // fork.10: already running

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.stack_size = 8192;          // OTA and cJSON need headroom
    cfg.max_uri_handlers = 24;     // fork.10: 19 routes in use; headroom for more
    // fork.10.2: the default 7 connections (+3 internal) took 10 of the
    // device's 10 sockets, so the Bambu, plug and MQTT connections failed
    // ("error in accept (23)", "Failed to create socket"). 4 is plenty for a
    // PC and a phone; the least recently used idle one is closed when full.
    cfg.max_open_sockets = 4;
    cfg.lru_purge_enable = true;
    cfg.recv_wait_timeout = 10;
    cfg.send_wait_timeout = 10;
    ESP_RETURN_ON_ERROR(httpd_start(&s_server, &cfg), TAG, "httpd");

    static const httpd_uri_t routes[] = {
        {.uri = "/",              .method = HTTP_GET,  .handler = h_root},
        {.uri = "/api/state",     .method = HTTP_GET,  .handler = h_state},
        {.uri = "/api/settings",  .method = HTTP_GET,  .handler = h_settings_get},
        {.uri = "/api/settings",  .method = HTTP_POST, .handler = h_settings_post},
        {.uri = "/api/fanclean",  .method = HTTP_POST, .handler = h_fanclean},
        {.uri = "/api/beep",      .method = HTTP_POST, .handler = h_beep},
        {.uri = "/api/co2recal",  .method = HTTP_POST, .handler = h_co2recal},
        {.uri = "/api/fan",       .method = HTTP_POST, .handler = h_fan},
        {.uri = "/api/brightness",.method = HTTP_POST, .handler = h_brightness},
        {.uri = "/api/backup",    .method = HTTP_GET,  .handler = h_backup},
        {.uri = "/api/history",   .method = HTTP_GET,  .handler = h_history},
        {.uri = "/api/silence",   .method = HTTP_POST, .handler = h_silence},
        {.uri = "/api/snooze",    .method = HTTP_POST, .handler = h_snooze},
        {.uri = "/api/tapo",      .method = HTTP_POST, .handler = h_tapo},
        {.uri = "/api/reboot",    .method = HTTP_POST, .handler = h_reboot},
        {.uri = "/api/ota",       .method = HTTP_POST, .handler = h_ota},
        {.uri = "/api/sleep",     .method = HTTP_POST, .handler = h_sleep},   // fork.10
        {.uri = "/api/printer",   .method = HTTP_GET,  .handler = h_printer_get},  // fork.10
        {.uri = "/api/printer",   .method = HTTP_POST, .handler = h_printer_post}, // fork.10
    };
    for (size_t i = 0; i < sizeof(routes) / sizeof(routes[0]); i++) {
        ESP_RETURN_ON_ERROR(httpd_register_uri_handler(s_server, &routes[i]),
                            TAG, "route %s", routes[i].uri);
    }
    // No IP yet: we start before DHCP answers. Stating a specific address here
    // would be a lie (it did: it announced 192.168.4.1 even when connected to
    // the home network). net.c announces the real IP as soon as GOT_IP
    // arrives; in the portal it is always 192.168.4.1.
    ESP_LOGI(TAG, "web server listening on port %d", cfg.server_port);
    return ESP_OK;
}
