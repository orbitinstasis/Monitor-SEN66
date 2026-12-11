#!/usr/bin/env bash
# Host checks for the parts of the firmware that can run without ESP-IDF or
# LVGL. Needs gcc, python3 and node. Run from anywhere:  test/host/run.sh
#
# What it covers:
#  - test/test_alarm.c: alarm.c logic (hysteresis, VOC jump, rule table).
#  - harness_alarm.c: alarm_check() from app_main.c (extracted by text, so it
#    is the real code) against settings defaults and fake sound functions.
#  - harness_web.c: the REAL webcfg.c, settings.c, alarm.c, air.c and
#    history.c compiled against stubs/ (fake ESP-IDF, HTTP server, NVS and a
#    minimal cJSON): settings GET/POST, backup round trip, upstream backup
#    keys, NVS migration, /api/state power fields. JSON outputs are checked
#    with python's json module.
#  - pagetest.js: the panel's JavaScript (extracted from the page webcfg.c
#    serves) against a mock DOM: rule table, checkboxes, help text, power
#    badge, and that the form POST it builds is accepted by the C side.
#  - Tapo plug: the real tapo.c and tapo_klap.c (with esp_http_client over
#    POSIX sockets and mbedtls over the system's libcrypto) against
#    fake_tapo_plug.py, an independent Python implementation of KLAP that also
#    checks request signatures: on/off/status, wrong password, a plug refusing
#    the handshake (as newer TPAP firmware does), unreachable plug, and the
#    blank-credential fallback. Needs python3 with the `cryptography` package.
#  - A fuzz of POST /api/settings (every key with garbage values, plus random
#    mixes) under AddressSanitizer and UBSan, asserting the stored alarm
#    settings are always valid.
#  - lvgl_sig/lvgl.h: ui.c type-checked against LVGL 9 signatures written by
#    hand. This catches typos and type errors only; it is NOT a build against
#    real LVGL and says nothing about how the screen looks.
#
# None of this replaces `idf.py build`, the simulator or the hardware.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
M="$ROOT/main"
OUT="$(mktemp -d)"
trap 'rm -rf "$OUT"' EXIT
CFLAGS="-std=gnu11 -include $HERE/stubs/compat.h -Wall -Wextra -Wformat=2 -Wno-unused-parameter -Wno-unused-function -Wno-unused-variable -Wno-misleading-indentation"

echo "== alarm.c unit test"
gcc -std=c11 -Wall -Wextra -Werror -I"$M" "$ROOT/test/test_alarm.c" "$M/alarm.c" "$M/air.c" -lm -o "$OUT/test_alarm"
"$OUT/test_alarm"

echo "== alarm_check() from app_main.c"
python3 - "$M/app_main.c" "$OUT/alarm_check_extract.c" <<'PY'
import sys
s=open(sys.argv[1]).read()
a=s.index('static void alarm_log(air_metric_t m'); b=s.index('// ------------------------------------------------ forced CO2 recalibration')
open(sys.argv[2],'w').write(s[a:b])
PY
gcc $CFLAGS -I"$HERE/stubs" -I"$M" -I"$OUT" "$HERE/harness_alarm.c" "$M/settings.c" "$M/alarm.c" "$M/air.c" "$HERE/harness_nvs_stub.c" -lm -o "$OUT/ha"
"$OUT/ha" 2>/dev/null

echo "== webcfg.c / settings.c"
gcc $CFLAGS -I"$HERE/stubs" -I"$M" "$HERE/harness_web.c" "$M/settings.c" "$M/alarm.c" "$M/air.c" "$M/history.c" "$HERE/stubs/cjson_stub.c" -lm -o "$OUT/hw"
( cd "$OUT" && ./hw 2>/dev/null )
( cd "$OUT" && python3 -c "
import json
for f in ['get_default.json','backup.json','state_usb.json','state_bat.json','state_nopmu.json','tapo.json']:
    json.load(open(f))
print('JSON outputs valid')" )

echo "== panel JavaScript"
( cd "$OUT" && ./hw --page > page.html && cp "$HERE/pagetest.js" . && node pagetest.js && STATE=state_usb.json node pagetest.js | grep -q 'USB' && ./hw "$(cat posted.json)" 2>/dev/null | grep 'browser form' )

echo "== Tapo plug: real tapo.c + tapo_klap.c against fake_tapo_plug.py (independent Python KLAP)"
gcc -std=gnu11 -include "$HERE/stubs/compat.h" -w -fsanitize=address,undefined -I"$HERE/stubs" -I"$M" \
    "$HERE/harness_tapo.c" "$M/tapo.c" "$M/tapo_klap.c" "$HERE/http_client_sock.c" "$HERE/mbedtls_shim.c" \
    "$HERE/stubs/cjson_stub.c" /usr/lib/x86_64-linux-gnu/libcrypto.so.3 -lpthread -o "$OUT/ht"
python3 "$HERE/fake_tapo_plug.py" 18765 'Ben@Example.com' 'pa"ss w0rd' > "$OUT/plug1.log" 2>&1 & P1=$!
python3 "$HERE/fake_tapo_plug.py" 18766 'x@y.z' 'p' --mode tpap > "$OUT/plug2.log" 2>&1 & P2=$!
python3 "$HERE/fake_tapo_plug.py" 18767 '' '' > "$OUT/plug3.log" 2>&1 & P3=$!
python3 "$HERE/fake_tapo_plug.py" 18768 'a@b.c' 'pw' --expire 2 > "$OUT/plug4.log" 2>&1 & P4=$!
trap 'kill $P1 $P2 $P3 $P4 2>/dev/null; rm -rf "$OUT"' EXIT
sleep 1.5
# 10 rounds: each starts a fresh session with random seeds, so negative and
# positive sequence numbers both get exercised.
for i in $(seq 10); do "$OUT/ht" 127.0.0.1:18765 'Ben@Example.com' 'pa"ss w0rd' ok > "$OUT/t.log" 2>&1 || { cat "$OUT/t.log"; exit 1; }; done
echo "on/off/status round trip x10 OK"
# fork.6 session reuse: each round is one process making 4 calls; with the
# session kept that is 1 handshake per round (it used to be 4).
H=$(grep -c '^handshake' "$OUT/plug1.log"); [ "$H" -eq 10 ] || { echo "expected 10 handshakes, got $H"; exit 1; }
echo "one handshake per 4-call round (session reused) OK"
# fork.10: two threads calling tapo_run() at once (web + panel check)
"$OUT/ht" 127.0.0.1:18765 'Ben@Example.com' 'pa"ss w0rd' concurrent > "$OUT/tc.log" 2>&1 || { cat "$OUT/tc.log"; exit 1; }
tail -1 "$OUT/tc.log"
"$OUT/ht" 127.0.0.1:18765 'ben@example.com' 'pa"ss w0rd' "wrong TP-Link" 2>/dev/null | tail -1
"$OUT/ht" 127.0.0.1:18766 'x@y.z' 'p' "refused the handshake" 2>/dev/null | tail -1
"$OUT/ht" 127.0.0.1:18799 'x@y.z' 'p' "cannot reach" 2>/dev/null | tail -1
"$OUT/ht" 127.0.0.1:18767 'any@one.com' 'whatever' ok 2>/dev/null | tail -1   # blank-credential fallback
# fork.6: a plug that drops the session (403) gets one new handshake and a
# retry, never an error.
"$OUT/ht" 127.0.0.1:18768 'a@b.c' 'pw' ok > "$OUT/t4.log" 2>&1 || { cat "$OUT/t4.log"; exit 1; }
grep -q "dropped session" "$OUT/plug4.log" || { echo "expire test did not drop a session"; exit 1; }
echo "dropped session (403) recovered by retry OK"

echo "== Bambu cloud (fork.10): real bambu.c + bambu_proto.c against fake_bambu.py, MQTT recorder"
gcc -std=gnu11 -include "$HERE/stubs/compat.h" -Wall -Wextra -Wno-unused-parameter -Werror=implicit-function-declaration \
    -fsanitize=address,undefined -fno-sanitize-recover=all -DBAMBU_HOST_TEST -I"$HERE/stubs" -I"$M" \
    "$HERE/harness_bambu.c" "$M/bambu.c" "$M/bambu_proto.c" "$M/settings.c" "$M/alarm.c" "$M/air.c" \
    "$HERE/http_client_sock.c" "$HERE/stubs/cjson_stub.c" -lpthread -lm -o "$OUT/hb"
python3 "$HERE/fake_bambu.py" 18780 "$OUT/bambu.log" & PB=$!
trap 'kill $P1 $P2 $P3 $P4 $PB 2>/dev/null; rm -rf "$OUT"' EXIT
sleep 1
"$OUT/hb" 18780 > "$OUT/hb.log" 2>&1 || { tail -30 "$OUT/hb.log"; exit 1; }
grep -E 'OK$' "$OUT/hb.log"
if grep -E '^(LEAK|BADAUTH|BADJSON)' "$OUT/bambu.log"; then echo "fake Bambu server saw a bad request"; exit 1; fi
grep -q 'ua=MonitorSEN66/' "$OUT/bambu.log" || { echo "no User-Agent"; exit 1; }
echo "fake Bambu server: password only in password sign-ins, every token call authorised"
"$OUT/hb" --fuzz 3000

echo "== settings POST fuzz under AddressSanitizer/UBSan"
gcc -std=gnu11 -include "$HERE/stubs/compat.h" -w -fsanitize=address,undefined,float-cast-overflow -fno-sanitize-recover=all \
    -I"$HERE/stubs" -I"$M" "$HERE/harness_web.c" "$M/settings.c" "$M/alarm.c" "$M/air.c" "$M/history.c" "$HERE/stubs/cjson_stub.c" -lm -o "$OUT/hw_san"
( cd "$OUT" && python3 - <<'PY'
import random, json, subprocess, sys
keys = list(json.load(open('get_default.json')).keys())
random.seed(3)
vals = ['', 'abc', '-1', '1e9', '-1e9', 'NaN', 'inf', '-inf', '0', '65536', '-99999', '3.7', 1e300, -1e300]
bodies = [json.dumps({k: v}) for k in keys for v in vals]
bodies += [json.dumps({k: random.choice(vals + [random.uniform(-1e5, 1e5)]) for k in random.sample(keys, 30)}) for _ in range(200)]
for b in bodies:
    r = subprocess.run(['./hw_san', b], capture_output=True, text=True)
    if r.returncode != 0 or 'runtime error' in r.stderr:
        print('FAIL', b[:300], r.stderr[-800:]); sys.exit(1)
print(f'{len(bodies)} bodies: no crash, no undefined behaviour, stored alarm settings always valid')
PY
)

echo "== display.c PSRAM staging logic"
python3 - "$M/display.c" "$OUT/stage_extract.c" <<'PY'
import sys
s=open(sys.argv[1]).read()
a=s.index('#define DISPLAY_PSRAM_BUFFER 1'); b=s.index('// Returns the panel handle to give esp_lvgl_port')
open(sys.argv[2],'w').write(s[a:b])
PY
gcc -std=gnu11 -w -fsanitize=address,undefined -I"$OUT" "$HERE/harness_stage.c" -o "$OUT/hs" && "$OUT/hs"

echo "== ui.c against LVGL signatures (syntax and types only)"
gcc -std=gnu11 -Wall -Wextra -Wno-unused-parameter -fsyntax-only -I"$HERE/lvgl_sig" -I"$M" "$M/ui.c"
echo "ok"
echo "ALL HOST CHECKS PASSED"
