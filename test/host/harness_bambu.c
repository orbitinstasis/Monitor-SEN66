// fork.10: end-to-end test of main/bambu.c and main/bambu_proto.c (the real
// code) against fake_bambu.py (an independent fake of Bambu's cloud API over
// plain HTTP), with esp_http_client on POSIX sockets and esp-mqtt replaced by
// a recorder that this harness drives with events.
//   harness_bambu PORT        (fake_bambu.py must be listening on PORT)
//   harness_bambu --fuzz N    (report parser fuzz only)
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bambu.h"
#include "bambu_proto.h"
#include "settings.h"
#include "net.h"
#include "esp_timer.h"
#include "esp_crt_bundle.h"
#include "mqtt_client.h"
#include "nvs.h"
#include "nvs_flash.h"

void bambu_test_base(const char *api, const char *site, const char *broker);
void bambu_test_tick(void);
void bambu_test_forget_list(void);
#include "tapo.h"
tapo_known_t tapo_last(void) { return TAPO_KNOWN_OFF; }
bool tapo_busy(void) { return false; }
static int FAN_ON = -1, FAN_CALLS;
static void fan_cb(bool on) { FAN_ON = on; FAN_CALLS++; }

// ---- clock, network, certificate bundle
static int64_t NOW = 1000000;
int64_t esp_timer_get_time(void) { return NOW; }
static net_state_t NET = NET_CONNECTED;
net_state_t net_state(void) { return NET; }
static int BUNDLE;
esp_err_t esp_crt_bundle_attach(void *c) { (void)c; BUNDLE++; return ESP_OK; }
const char *esp_err_to_name(esp_err_t e) { (void)e; return "error"; }

// ---- NVS in memory, several keys
static struct { char key[16]; unsigned char v[4096]; size_t n; } KV[8];
static int NKV;
static int kv(const char *k, int make) {
    for (int i = 0; i < NKV; i++) if (!strcmp(KV[i].key, k)) return i;
    if (!make) return -1;
    snprintf(KV[NKV].key, sizeof KV[0].key, "%s", k); KV[NKV].n = 0; return NKV++;
}
esp_err_t nvs_flash_init(void) { return ESP_OK; }
esp_err_t nvs_flash_erase(void) { return ESP_OK; }
esp_err_t nvs_open(const char *n, nvs_open_mode_t m, nvs_handle_t *h) { (void)n; (void)m; *h = 1; return ESP_OK; }
void nvs_close(nvs_handle_t h) { (void)h; }
esp_err_t nvs_get_u8(nvs_handle_t h, const char *k, uint8_t *v) { (void)h; (void)k; (void)v; return ESP_ERR_NVS_NOT_FOUND; }
esp_err_t nvs_set_u8(nvs_handle_t h, const char *k, uint8_t v) { (void)h; (void)k; (void)v; return ESP_OK; }
esp_err_t nvs_get_blob(nvs_handle_t h, const char *k, void *o, size_t *n) {
    (void)h; int i = kv(k, 0); if (i < 0 || !KV[i].n) return ESP_ERR_NVS_NOT_FOUND;
    if (*n < KV[i].n) return ESP_ERR_INVALID_SIZE;
    memcpy(o, KV[i].v, KV[i].n); *n = KV[i].n; return ESP_OK; }
esp_err_t nvs_set_blob(nvs_handle_t h, const char *k, const void *d, size_t n) {
    (void)h; int i = kv(k, 1); assert(n <= sizeof KV[0].v); memcpy(KV[i].v, d, n); KV[i].n = n; return ESP_OK; }
esp_err_t nvs_erase_key(nvs_handle_t h, const char *k) { (void)h; int i = kv(k, 0); if (i < 0) return ESP_ERR_NVS_NOT_FOUND; KV[i].n = 0; return ESP_OK; }
esp_err_t nvs_commit(nvs_handle_t h) { (void)h; return ESP_OK; }

// ---- esp-mqtt recorder
struct esp_mqtt_client { int dummy; };
static struct esp_mqtt_client CLIENT;
static esp_mqtt_client_config_t CFG;
static char CFG_HOST[64], CFG_USER[32], CFG_PASS[2048];
static esp_event_handler_t HANDLER;
static int INITS, STARTS, STOPS, DESTROYS, RECONNECTS, LIVE;
static char SUBS[4][64]; static int NSUB;
static char PUBS[16][64]; static int NPUB;
esp_mqtt_client_handle_t esp_mqtt_client_init(const esp_mqtt_client_config_t *c) {
    assert(!LIVE); INITS++; LIVE = 1; CFG = *c;
    // esp-mqtt copies the strings; so does this recorder (bambu.c wipes its copy)
    snprintf(CFG_HOST, sizeof CFG_HOST, "%s", c->broker.address.hostname);
    snprintf(CFG_USER, sizeof CFG_USER, "%s", c->credentials.username);
    snprintf(CFG_PASS, sizeof CFG_PASS, "%s", c->credentials.authentication.password);
    return &CLIENT; }
esp_err_t esp_mqtt_client_register_event(esp_mqtt_client_handle_t c, esp_mqtt_event_id_t e, esp_event_handler_t h, void *a) { (void)c; (void)e; (void)a; HANDLER = h; return ESP_OK; }
esp_err_t esp_mqtt_client_start(esp_mqtt_client_handle_t c) { (void)c; STARTS++; return ESP_OK; }
esp_err_t esp_mqtt_client_stop(esp_mqtt_client_handle_t c) { (void)c; STOPS++; return ESP_OK; }
esp_err_t esp_mqtt_client_destroy(esp_mqtt_client_handle_t c) { (void)c; assert(LIVE); LIVE = 0; DESTROYS++; return ESP_OK; }
esp_err_t esp_mqtt_client_reconnect(esp_mqtt_client_handle_t c) { (void)c; RECONNECTS++; return ESP_OK; }
int esp_mqtt_client_subscribe(esp_mqtt_client_handle_t c, const char *t, int q) { (void)c; (void)q; snprintf(SUBS[NSUB++ & 3], 64, "%s", t); return 1; }
int esp_mqtt_client_publish(esp_mqtt_client_handle_t c, const char *t, const char *d, int l, int q, int r) {
    (void)c; (void)l; (void)q; (void)r; assert(strstr(d, "\"pushall\"")); snprintf(PUBS[NPUB++ & 15], 64, "%s", t); return 1; }
static void fire(esp_mqtt_event_id_t id, esp_mqtt_event_t *e) {
    esp_mqtt_event_t z = {0}; if (!e) e = &z; e->event_id = id; e->client = &CLIENT; HANDLER(NULL, "MQTT", id, e); }
static void deliver(const char *json, int pieces) { // a report in `pieces` chunks
    const int total = (int)strlen(json), step = total / pieces + 1;
    for (int off = 0; off < total; off += step) {
        esp_mqtt_event_t e = {0}; e.data = (char *)json + off; e.data_len = off + step > total ? total - off : step;
        e.total_data_len = total; e.current_data_offset = off; fire(MQTT_EVENT_DATA, &e); } }

static char OUT[8192];
static const char *state(void) { bambu_web_state(OUT, sizeof OUT); return OUT; }
static void ticks(int s) { for (int i = 0; i < s; i++) { NOW += 1000000; bambu_test_tick(); } }

// A report as an X2D sends it after "pushall" (shape from real captures as
// documented by PrintSphere / ha-bambulab; values made up)
static const char *FULL =
    "{\"print\":{\"command\":\"push_status\",\"msg\":0,\"gcode_state\":\"RUNNING\",\"mc_percent\":47,"
    "\"mc_remaining_time\":98,\"layer_num\":112,\"total_layer_num\":240,\"subtask_name\":\"airring_case_v3\","
    "\"bed_temper\":99.8,\"bed_target_temper\":100,\"chamber_temper\":5,\"spd_lvl\":2,\"print_error\":0,"
    "\"device\":{\"extruder\":{\"state\":18,\"info\":[{\"id\":0,\"temp\":17039618},{\"id\":1,\"temp\":38}]},"
    "\"ctc\":{\"info\":{\"temp\":52}}},"
    "\"ams\":{\"tray_now\":\"0\",\"ams\":[{\"id\":\"0\",\"humidity\":\"4\",\"humidity_raw\":\"22\",\"temp\":\"24.5\","
    "\"tray\":[{\"id\":\"0\",\"tray_type\":\"ABS\",\"tray_color\":\"000000FF\",\"remain\":82},"
    "{\"id\":\"1\",\"tray_type\":\"ABS\",\"tray_color\":\"FFFFFFFF\"},{\"id\":\"2\"},{\"id\":\"3\",\"tray_type\":\"\",\"tray_color\":\"\"}]},"
    "{\"id\":\"128\",\"humidity_raw\":\"12\",\"temp\":\"65.0\",\"tray\":[{\"id\":\"0\",\"tray_type\":\"ASA\",\"tray_color\":\"2563EBFF\"}]}]},"
    "\"hms\":[],\"lights_report\":[{\"node\":\"chamber_light\",\"mode\":\"on\"}],\"upgrade_state\":{\"status\":\"IDLE\"}}}";

static void proto_tests(void)
{
    bambu_status_t st; bambu_status_reset(&st);
    assert(!bambu_report_apply(&st, "{\"info\":{\"command\":\"get_version\"}}"));
    assert(!bambu_report_apply(&st, "not json"));
    assert(bambu_report_apply(&st, FULL));
    assert(!strcmp(st.state, "RUNNING") && st.percent == 47 && st.remaining_min == 98 && st.layer == 112 && st.total_layers == 240);
    assert(!strcmp(st.file, "airring_case_v3") && st.speed_level == 2);
    assert(st.n_nozzles == 2 && st.nozzle[0] == 258 && st.nozzle[1] == 38); // 17039618 = 260 << 16 | 258
    assert(st.chamber == 52 && fabsf(st.bed - 99.8f) < 0.01f && st.bed_target == 100); // ctc wins over chamber_temper
    assert(st.n_ams == 2 && st.ams[0].humidity_pct == 22 && fabsf(st.ams[0].temp_c - 24.5f) < 0.01f);
    assert(st.ams[0].tray[0].present && !strcmp(st.ams[0].tray[0].type, "ABS") && st.ams[0].tray[0].rgba == 0x000000FF);
    assert(!st.ams[0].tray[2].present && !st.ams[0].tray[3].present && st.ams[0].ntrays == 4);
    assert(st.ams[1].id == 128 && st.ams[1].humidity_pct == 12 && st.ams[1].tray[0].rgba == 0x2563EBFF);
    assert(st.tray_now == 0 && st.n_hms == 0);
    // a delta: only progress and an alert; everything else stays
    assert(bambu_report_apply(&st, "{\"print\":{\"mc_percent\":48,\"layer_num\":113,"
        "\"hms\":[{\"attr\":50331904,\"code\":65543}],\"ams\":{\"ams\":[{\"id\":\"0\",\"humidity\":\"5\"}]}}}"));
    assert(st.percent == 48 && st.layer == 113 && st.total_layers == 240 && !strcmp(st.state, "RUNNING"));
    assert(st.n_hms == 1 && !strcmp(st.hms[0], "HMS_0300_0100_0001_0007"));
    assert(st.ams[0].humidity_pct == 22 && st.ams[0].tray[0].present); // humidity_raw kept, trays kept
    // older printers: plain fields, "humidity" level only
    bambu_status_reset(&st);
    assert(bambu_report_apply(&st, "{\"print\":{\"gcode_state\":\"FINISH\",\"nozzle_temper\":31.5,\"nozzle_target_temper\":0,"
        "\"bed_temper\":28,\"ams\":{\"ams\":[{\"id\":\"0\",\"humidity\":\"5\",\"tray\":[]}]}}}"));
    assert(st.n_nozzles == 1 && fabsf(st.nozzle[0] - 31.5f) < 0.01f && st.ams[0].humidity_pct == 10 && isnan(st.chamber));
    char j[4096];
    assert(bambu_status_json(&st, j, sizeof j) > 0 && strstr(j, "\"state\":\"FINISH\"") && strstr(j, "\"chamber\":null"));
    char small[40]; assert(bambu_status_json(&st, small, sizeof small) == -1);
    // escaping, masking, cookies, tokens, printer list
    char e[64]; bambu_json_escape(e, sizeof e, "a\"b\\c\n"); assert(!strcmp(e, "a\\\"b\\\\c\\u000a"));
    bambu_mask_email("ben@example.com", e, sizeof e); assert(!strcmp(e, "b***@example.com"));
    assert(bambu_cookie_token("token=abc.def; Path=/; HttpOnly", e, sizeof e) && !strcmp(e, "abc.def"));
    assert(!bambu_cookie_token("refresh_token=zzz; Path=/", e, sizeof e));
    assert(bambu_cookie_token("a=1; token=xyz", e, sizeof e) && !strcmp(e, "xyz"));
    char u[24];
    assert(!bambu_token_username("no-dots-here", u, sizeof u));
    assert(!bambu_token_username("a.!!!.c", u, sizeof u));
    assert(bambu_parse_uid("{\"uid\":7654321}", u, sizeof u) && !strcmp(u, "u_7654321"));
    char tok[64], key[32], err[96];
    assert(bambu_parse_login("{\"accessToken\":\"\",\"loginType\":\"verifyCode\"}", 200, tok, sizeof tok, key, sizeof key, err, sizeof err) == BAMBU_LOGIN_NEED_CODE);
    assert(bambu_parse_login("{\"loginType\":\"tfa\",\"tfaKey\":\"K\"}", 200, tok, sizeof tok, key, sizeof key, err, sizeof err) == BAMBU_LOGIN_NEED_TFA && !strcmp(key, "K"));
    assert(bambu_parse_login("{\"code\":3,\"message\":\"Incorrect password\"}", 400, tok, sizeof tok, key, sizeof key, err, sizeof err) == BAMBU_LOGIN_ERROR && strstr(err, "Incorrect"));
    assert(bambu_parse_login("<html>", 403, tok, sizeof tok, key, sizeof key, err, sizeof err) == BAMBU_LOGIN_ERROR && strstr(err, "403"));
    assert(bambu_parse_login("{\"accessToken\":\"T\"}", 400, tok, sizeof tok, key, sizeof key, err, sizeof err) == BAMBU_LOGIN_ERROR && !tok[0]);
    bambu_printer_t p[2];
    assert(bambu_parse_printers("{\"devices\":[{\"dev_id\":\"A1\",\"name\":\"n\",\"online\":false},{\"name\":\"no id\"},{\"dev_id\":\"B2\",\"dev_model_name\":\"N6\",\"online\":true},{\"dev_id\":\"C3\"}]}", p, 2) == 2);
    assert(!strcmp(p[0].serial, "A1") && !p[0].online && !strcmp(p[1].serial, "B2") && p[1].online && !strcmp(p[1].model, "N6"));
    puts("protocol parsing and merging OK");
}

static void fuzz(int n)
{
    srand(7);
    const size_t L = strlen(FULL);
    char *b = malloc(L + 1);
    for (int i = 0; i < n; i++) {
        memcpy(b, FULL, L + 1);
        const int k = 1 + rand() % 8;
        static const char CH[] = "{}[]\",:0189-.eE\\ a\x01";
        for (int j = 0; j < k; j++) b[rand() % L] = CH[rand() % (sizeof CH - 1)];
        if (rand() % 4 == 0) b[rand() % L] = '\0';
        bambu_status_t st; bambu_status_reset(&st);
        bambu_report_apply(&st, b);
        char j[4096]; bambu_status_json(&st, j, sizeof j);
        assert(st.n_ams <= BAMBU_AMS_MAX && st.n_nozzles <= BAMBU_NOZZLES_MAX && st.n_hms <= BAMBU_HMS_MAX);
    }
    free(b);
    printf("report parser fuzz: %d mutated reports, no crash\n", n);
}

static int post_login(const char *em, const char *pw) { return bambu_web_login(em, pw, 0, OUT, sizeof OUT); }

int main(int argc, char **argv)
{
    if (argc > 2 && !strcmp(argv[1], "--fuzz")) { fuzz(atoi(argv[2])); return 0; }
    proto_tests();
    char base[64]; snprintf(base, sizeof base, "http://127.0.0.1:%s", argv[1]);
    bambu_test_base(base, base, "broker.test");
    settings_t *c = settings_get();
    settings_defaults(c);
    bambu_json_hooks();
    assert(!c->printer_monitoring); // off by default
    bambu_init();
    assert(strstr(state(), "\"conn\":\"off\"") && strstr(OUT, "\"signed_in\":false"));
    ticks(3); assert(INITS == 0); // switched off: no connection at all

    // wrong password, unknown account
    post_login("direct@x.com", "nope"); assert(strstr(OUT, "\"ok\":false") && strstr(OUT, "Incorrect password"));
    post_login("", "x"); assert(strstr(OUT, "enter the email"));
    // direct sign-in (no code asked): token + user from the JWT, printer picked
    c->printer_monitoring = true;
    post_login("direct@x.com", "pa\"ss w0rd");
    printf("direct sign-in: %s\n", OUT);
    assert(strstr(OUT, "\"ok\":true") && strstr(OUT, "\"step\":\"done\""));
    assert(!strcmp(c->bambu_user, "u_1234567") && !strcmp(c->bambu_email, "direct@x.com") && !strcmp(c->bambu_serial, "0938AB1C4F21"));
    char tok[SETTINGS_BAMBU_TOKEN_MAX]; assert(settings_load_bambu_token(tok, sizeof tok) == ESP_OK && strchr(tok, '.'));
    state(); assert(strstr(OUT, "\"signed_in\":true") && strstr(OUT, "\"account\":\"d***@x.com\"") && strstr(OUT, "\"model\":\"X2D\""));
    assert(!strstr(OUT, "pa\\\"ss") && !strstr(OUT, tok)); // neither password nor token is ever shown

    // the session: TLS to the regional broker, user + token, own back-off
    ticks(1);
    assert(INITS == 1 && STARTS == 1 && !strcmp(CFG_HOST, "broker.test") && CFG.broker.address.port == 8883);
    assert(CFG.broker.address.transport == MQTT_TRANSPORT_OVER_SSL && CFG.broker.verification.crt_bundle_attach);
    assert(!strcmp(CFG_USER, "u_1234567") && !strcmp(CFG_PASS, tok) && CFG.network.disable_auto_reconnect);
    assert(strstr(state(), "\"conn\":\"connecting\""));
    fire(MQTT_EVENT_CONNECTED, NULL);
    assert(NSUB == 1 && !strcmp(SUBS[0], "device/0938AB1C4F21/report") && NPUB == 1 && !strcmp(PUBS[0], "device/0938AB1C4F21/request"));
    assert(strstr(state(), "\"conn\":\"connected\"") && strstr(OUT, "\"have\":false"));
    deliver(FULL, 3);  // in three pieces
    state(); printf("state: %.300s...\n", OUT);
    assert(strstr(OUT, "\"percent\":47") && strstr(OUT, "\"nozzles\":[258,38]") && strstr(OUT, "\"report_age_s\":0"));
    // fork.10.2: status requests 30 s, 1 min, 3 min, 5 min apart, then every
    // 5 min; replies (within 20 s) do not reset that, reports the printer
    // sends by itself do
    const char *R = "{\"print\":{\"mc_percent\":50}}";
    ticks(29); assert(NPUB == 1); ticks(2); assert(NPUB == 2); deliver(R, 1);
    ticks(58); assert(NPUB == 2); ticks(2); assert(NPUB == 3); deliver(R, 1);
    ticks(178); assert(NPUB == 3); ticks(2); assert(NPUB == 4); deliver(R, 1);
    ticks(298); assert(NPUB == 4); ticks(2); assert(NPUB == 5); deliver(R, 1);
    ticks(298); assert(NPUB == 5); ticks(2); assert(NPUB == 6); deliver(R, 1);
    ticks(30); deliver(R, 1); // the printer talking by itself: back to 30 s
    ticks(29); assert(NPUB == 6); ticks(2); assert(NPUB == 7); deliver(R, 1);
    assert(strstr(state(), "\"percent\":50") && strstr(OUT, "\"offline\":false"));
    // no reply within 20 s: offline (the old rule took 5 min)
    ticks(60); assert(NPUB == 8); ticks(18); assert(strstr(state(), "\"offline\":false"));
    ticks(3); assert(strstr(state(), "\"offline\":true"));
    deliver(R, 1); assert(strstr(state(), "\"offline\":false"));
    // the web Refresh button: a request now, schedule unchanged
    bambu_web_refresh(OUT, sizeof OUT); assert(strstr(OUT, "\"ok\":true")); ticks(1); assert(NPUB == 9);
    puts("status request schedule, offline after 20 s, refresh OK");
    // lost: retry after 5 s, then 10 s; a reconnect resets the back-off
    fire(MQTT_EVENT_DISCONNECTED, NULL); assert(strstr(state(), "\"conn\":\"waiting\""));
    ticks(4); assert(RECONNECTS == 0); ticks(2); assert(RECONNECTS == 1);
    fire(MQTT_EVENT_DISCONNECTED, NULL); ticks(9); assert(RECONNECTS == 1); ticks(2); assert(RECONNECTS == 2);
    fire(MQTT_EVENT_CONNECTED, NULL); fire(MQTT_EVENT_DISCONNECTED, NULL); ticks(6); assert(RECONNECTS == 3);
    for (int i = 0; i < 12; i++) { fire(MQTT_EVENT_DISCONNECTED, NULL); ticks(301); }
    assert(RECONNECTS == 15); // capped at 5 min, never gives up
    fire(MQTT_EVENT_CONNECTED, NULL);
    // WiFi gone: the client is closed; back: a new one
    NET = NET_CONNECTING; ticks(1); assert(DESTROYS == 1 && strstr(state(), "\"conn\":\"no_wifi\""));
    NET = NET_CONNECTED; ticks(1); assert(INITS == 2);
    fire(MQTT_EVENT_CONNECTED, NULL);
    // sleep mode
    bambu_set_paused(true); ticks(1); assert(DESTROYS == 2 && strstr(state(), "\"conn\":\"paused\""));
    ticks(5); assert(INITS == 2);
    bambu_set_paused(false); ticks(1); assert(INITS == 3);
    // token refused by the broker: stop, no retries until a new sign-in
    { esp_mqtt_error_codes_t ec = {MQTT_ERROR_TYPE_CONNECTION_REFUSED, MQTT_CONNECTION_REFUSE_NOT_AUTHORIZED};
      esp_mqtt_event_t e = {0}; e.error_handle = &ec; fire(MQTT_EVENT_ERROR, &e); fire(MQTT_EVENT_DISCONNECTED, NULL); }
    ticks(1); assert(DESTROYS == 3 && strstr(state(), "\"conn\":\"refused\"") && strstr(OUT, "sign in again"));
    ticks(600); assert(INITS == 3 && RECONNECTS == 15);

    // choosing a printer: refused if it is not a serial; a valid one restarts
    bambu_web_select("../x", OUT, sizeof OUT); assert(strstr(OUT, "\"ok\":false"));
    // sign out: token deleted
    bambu_web_logout(OUT, sizeof OUT); assert(strstr(OUT, "\"ok\":true"));
    assert(settings_load_bambu_token(tok, sizeof tok) != ESP_OK && !c->bambu_user[0]);
    ticks(1); assert(strstr(state(), "\"conn\":\"signed_out\"") && strstr(OUT, "\"signed_in\":false"));

    // emailed-code sign-in
    bambu_web_code("123456", OUT, sizeof OUT); assert(strstr(OUT, "Send code first"));
    post_login("code@x.com", "pa\"ss w0rd");
    printf("code sign-in step 1: %s\n", OUT);
    assert(strstr(OUT, "\"step\":\"code\"") && strstr(OUT, "emailed a code to c***@x.com") && strstr(state(), "\"pending\":\"code\""));
    bambu_web_code("12ab56", OUT, sizeof OUT); assert(strstr(OUT, "\"ok\":false"));
    bambu_web_code("000000", OUT, sizeof OUT); assert(strstr(OUT, "\"ok\":false") && strstr(OUT, "wrong or expired"));
    bambu_web_code("123456", OUT, sizeof OUT); assert(strstr(OUT, "\"step\":\"done\"") && !strcmp(c->bambu_user, "u_2222222"));
    assert(strstr(state(), "\"pending\":\"\"") && strstr(OUT, "\"conn\":\"refused\"") == NULL);
    ticks(1); assert(INITS == 4 && !strcmp(CFG_USER, "u_2222222")); // the new sign-in clears "refused"
    fire(MQTT_EVENT_CONNECTED, NULL);

    // two-factor sign-in: token from the Set-Cookie of the second step
    bambu_web_logout(OUT, sizeof OUT); ticks(1);
    post_login("tfa@x.com", "pa\"ss w0rd"); assert(strstr(OUT, "\"step\":\"tfa\""));
    bambu_web_code("111111", OUT, sizeof OUT); assert(strstr(OUT, "\"ok\":false") && strstr(OUT, "\"step\":\"tfa\""));
    bambu_web_code("654321", OUT, sizeof OUT); assert(strstr(OUT, "\"step\":\"done\"") && !strcmp(c->bambu_user, "u_3333333"));

    // a token that is not a JWT: the user id comes from the preference call
    bambu_web_logout(OUT, sizeof OUT);
    post_login("opaque@x.com", "pa\"ss w0rd"); assert(strstr(OUT, "\"step\":\"done\"") && !strcmp(c->bambu_user, "u_7654321"));
    bambu_web_list(OUT, sizeof OUT); assert(strstr(OUT, "\"ok\":true"));
    bambu_web_select("0938AB1C4F21", OUT, sizeof OUT); assert(strstr(OUT, "\"ok\":true"));
    // fork.10.1: two printers, none chosen: the first is taken; after a
    // restart the first page view loads the list (and picks if needed)
    assert(strstr(state(), "\"serial\":\"01P00A3B2C1D\"") && strstr(OUT, "\"online\":false"));
    c->bambu_serial[0] = '\0'; bambu_test_forget_list();
    state(); assert(!strcmp(c->bambu_serial, "0938AB1C4F21") && strstr(OUT, "\"name\":\"P1S\""));
    bambu_web_select("01P00A3B2C1D", OUT, sizeof OUT); bambu_test_forget_list();
    state(); assert(!strcmp(c->bambu_serial, "01P00A3B2C1D")); // a choice is kept
    puts("printer list after restart, first printer picked OK");

    // ---- fork.10.2: fan follows the printer (delay 2 min here)
    { ticks(2); fire(MQTT_EVENT_CONNECTED, NULL);
      bambu_set_fan_cb(fan_cb); c->fan_follows_printer = true; c->fan_off_delay_min = 2;
      #define ST(s) deliver("{\"print\":{\"gcode_state\":\"" s "\"}}", 1)
      ST("IDLE"); ticks(1); ST("FAILED"); ticks(1); assert(FAN_CALLS == 0); // never started: nothing
      ST("PREPARE"); ticks(1); assert(FAN_CALLS == 1 && FAN_ON == 1);
      assert(strstr(state(), "on: print started"));
      ST("RUNNING"); ticks(1); ST("FINISH"); ticks(1); assert(FAN_CALLS == 1);
      assert(strstr(state(), "\"off_in_s\":12") && strstr(OUT, "print finished"));
      for (int i = 0; i < 117; i++) { ticks(1); if (i % 20 == 0) ST("FINISH"); }
      assert(FAN_CALLS == 1); ticks(3); assert(FAN_CALLS == 2 && FAN_ON == 0 && strstr(state(), "\"off_in_s\":-1"));
      // a manual press wins until the next print event
      ST("RUNNING"); ticks(1); assert(FAN_CALLS == 3 && FAN_ON == 1);
      bambu_fan_manual(false); ST("FAILED"); ticks(1); // the end is a print event: countdown
      for (int i = 0; i < 121; i++) { ticks(1); if (i % 20 == 0) ST("FAILED"); }
      assert(FAN_CALLS == 4 && FAN_ON == 0);
      ST("RUNNING"); ticks(1); assert(FAN_CALLS == 5); bambu_fan_manual(true); ticks(200); ST("RUNNING"); ticks(1);
      assert(FAN_CALLS == 5); // manual during a print: no countdown, no automatic change
      ST("FINISH"); ticks(1); for (int i = 0; i < 121; i++) { ticks(1); if (i % 20 == 0) ST("FINISH"); }
      assert(FAN_CALLS == 6 && FAN_ON == 0);
      // contact lost during a print, back in time still printing: cancelled
      ST("RUNNING"); ticks(1); assert(FAN_CALLS == 7);
      fire(MQTT_EVENT_DISCONNECTED, NULL); ticks(1); assert(strstr(state(), "contact with the printer lost"));
      ticks(60); fire(MQTT_EVENT_CONNECTED, NULL); ST("RUNNING"); ticks(1);
      for (int i = 0; i < 200; i++) { ticks(1); if (i % 20 == 0) ST("RUNNING"); }
      assert(FAN_CALLS == 7 && strstr(state(), "still printing"));
      // lost and not back: off when the countdown ends
      fire(MQTT_EVENT_DISCONNECTED, NULL); ticks(119); assert(FAN_CALLS == 7); ticks(3); assert(FAN_CALLS == 8 && FAN_ON == 0);
      // the printer stops answering status requests during a print: same
      while (strstr(state(), "\"conn\":\"connected\"") == NULL) { ticks(1); fire(MQTT_EVENT_CONNECTED, NULL); }
      ST("RUNNING"); ticks(1); assert(FAN_CALLS == 9 && FAN_ON == 1);
      ticks(51); assert(strstr(state(), "\"offline\":true") && FAN_CALLS == 9);
      ticks(125); assert(FAN_CALLS == 10 && FAN_ON == 0);
      // switched off: nothing happens
      c->fan_follows_printer = false; deliver(R, 1); ST("RUNNING"); ticks(1); ST("FINISH"); ticks(200); assert(FAN_CALLS == 10);
      puts("fan follows the printer OK"); }

    // master switch off: closed, and nothing reconnects
    ticks(2); fire(MQTT_EVENT_CONNECTED, NULL);
    const int inits = INITS;
    c->printer_monitoring = false; ticks(1); assert(!LIVE && strstr(state(), "\"conn\":\"off\""));
    ticks(30); assert(INITS == inits);
    puts("bambu sign-in and session OK");
    return 0;
}
