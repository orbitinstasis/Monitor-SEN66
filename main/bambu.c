// Bambu Lab cloud: sign-in, printer list and the MQTT status session
// (fork.10, phase 1a). See bambu.h. Protocol parsing lives in bambu_proto.c.
#include "bambu.h"
#include "bambu_proto.h"
#include "net.h"
#include "settings.h"
#include "tapo.h"
#include "version.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "mqtt_client.h"

static const char *TAG = "bambu";

#define HTTP_TIMEOUT_MS   15000
#define HTTP_RESP_MAX     16384        // the printer list is a few KB
#define REPORT_MAX        (64 * 1024)  // a full status report is ~10-30 KB
// fork.10.2 (owner): status requests after the last report the printer sent
// on its own: at 30 s, then 1 min, 3 min and 5 min apart, then every 5 min.
// A request with no reply within REPLY_WAIT_US means the printer is offline.
static const int PUSH_GAP_S[] = {30, 60, 180, 300};
#define REPLY_WAIT_US     (20LL * 1000000)
#define BACKOFF_MIN_S     5
#define BACKOFF_MAX_S     300
#define MQTT_PORT         8883

static const char PUSHALL[] = "{\"pushing\":{\"sequence_id\":\"0\",\"command\":\"pushall\"}}";

// Hosts by region (0 = global, 1 = China)
static const char *s_api[2] = {"https://api.bambulab.com", "https://api.bambulab.cn"};
static const char *s_site[2] = {"https://bambulab.com", "https://bambulab.cn"};
static const char *s_broker[2] = {"us.mqtt.bambulab.com", "cn.mqtt.bambulab.com"};

typedef enum {
    CONN_OFF = 0,     // master switch off
    CONN_SIGNED_OUT,
    CONN_NO_PRINTER,  // signed in, no printer chosen
    CONN_NO_WIFI,
    CONN_CONNECTING,
    CONN_CONNECTED,
    CONN_WAITING,     // lost; retrying after a back-off
    CONN_REFUSED,     // the broker refused the token: sign in again
    CONN_PAUSED,      // sleep mode
} conn_t;
static const char *const CONN_NAME[] = {"off", "signed_out", "no_printer", "no_wifi", "connecting",
                                        "connected", "waiting", "refused", "paused"};

// Everything below is protected by s_mx, except where noted.
static SemaphoreHandle_t s_mx;
static bambu_status_t s_st;
static char *s_token;                   // PSRAM, SETTINGS_BAMBU_TOKEN_MAX
static char s_tfa_key[192];             // two-factor sign-in in progress
static char s_pending_email[64];        // code sign-in in progress
static int s_pending_region;
static bambu_printer_t s_printers[BAMBU_PRINTERS_MAX];
static int s_nprinters;
static bool s_list_tried;               // fork.10.1: list fetched since boot / sign-in
static conn_t s_conn = CONN_OFF;
static char s_msg[112];                 // last problem, for the page
static int64_t s_last_report_us, s_last_pushall_us, s_since_us, s_next_try_us;
static int64_t s_push_ref_us;           // last report the printer sent unasked (or connect)
static int s_push_idx;                  // status requests since s_push_ref_us
static bool s_awaiting;                 // a status request is waiting for its reply
static bool s_refresh;                  // web Refresh button
static bool s_offline;                  // a request went unanswered; cleared by the next report
static bool s_fresh;                    // a report arrived since the last (re)connect
// fork.10.2: fan automation (see fan_tick)
static void (*s_fan_cb)(bool on);
static bool s_job_active;               // a print really started and has not ended
static bool s_manual;                   // manual plug press: wins until the next print event
static int64_t s_off_due_us;            // fan-off countdown deadline, 0 = none
static bool s_off_for_contact;          // the countdown started because contact was lost
static char s_prev_state[16];
static char s_fan_note[64];             // what the automation last did, for the page
static int s_backoff_s;
static bool s_restart;                  // settings changed: start the session afresh
static bool s_paused;
static esp_mqtt_client_handle_t s_mqtt; // created and destroyed by the task only
static char s_topic_rx[48], s_topic_tx[48], s_client_id[32], s_user[24];
// Report reassembly: MQTT task only
static char *s_rx;
static size_t s_rx_cap;

static bool ensure_init(void);
static bool ensure_init_lock(void) { return ensure_init(); }
static void lock(void) { xSemaphoreTake(s_mx, portMAX_DELAY); }
static void unlock(void) { xSemaphoreGive(s_mx); }

static void *psram_malloc(size_t n)
{
    void *p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM);
    return p ? p : malloc(n);
}

static void set_msg(const char *m)
{
    snprintf(s_msg, sizeof(s_msg), "%s", m ? m : "");
}

#ifdef BAMBU_HOST_TEST
// Host tests point everything at a local fake server over plain HTTP.
void bambu_test_base(const char *api, const char *site, const char *broker)
{
    s_api[0] = s_api[1] = api;
    s_site[0] = s_site[1] = site;
    s_broker[0] = s_broker[1] = broker;
}
#endif

static int region(void)
{
    const int r = settings_get()->bambu_region;
    return (r == 1) ? 1 : 0;
}

void bambu_json_hooks(void)
{
    cJSON_Hooks h = {.malloc_fn = psram_malloc, .free_fn = free};
    cJSON_InitHooks(&h);
}

// ------------------------------------------------------------ HTTPS
typedef struct {
    char *cookie_token; // filled from Set-Cookie "token=..." (two-factor reply)
    size_t cookie_len;
} http_ctx_t;

static esp_err_t http_ev(esp_http_client_event_t *e)
{
    http_ctx_t *c = e->user_data;
    if (e->event_id == HTTP_EVENT_ON_HEADER && c && c->cookie_token && e->header_key &&
        e->header_value && strcasecmp(e->header_key, "Set-Cookie") == 0) {
        bambu_cookie_token(e->header_value, c->cookie_token, c->cookie_len);
    }
    return ESP_OK;
}

// One request. `body` NULL = GET. The certificate is always checked (ESP-IDF
// certificate bundle); never plain HTTP on the device. Returns the reply
// length, or -1 when nothing usable came back (`err` says why).
static int https(const char *url, const char *body, const char *bearer, char *resp, int cap,
                 int *status, char *cookie, size_t cookie_len, char *err, size_t err_len)
{
    *status = 0;
    resp[0] = '\0';
    if (cookie && cookie_len) cookie[0] = '\0';
    http_ctx_t ctx = {.cookie_token = cookie, .cookie_len = cookie_len};
    const esp_http_client_config_t cfg = {
        .url = url,
        .method = body ? HTTP_METHOD_POST : HTTP_METHOD_GET,
        .timeout_ms = HTTP_TIMEOUT_MS,
        .event_handler = http_ev,
        .user_data = &ctx,
        .disable_auto_redirect = true,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .buffer_size = 6144,     // long Set-Cookie lines; > 4 KB so it goes to PSRAM
        .buffer_size_tx = 2048,  // the Authorization header carries the token
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) {
        snprintf(err, err_len, "out of memory");
        return -1;
    }
    char ua[48];
    snprintf(ua, sizeof(ua), "MonitorSEN66/%s", APP_VERSION);
    esp_http_client_set_header(c, "User-Agent", ua);
    esp_http_client_set_header(c, "Accept", "application/json");
    esp_http_client_set_header(c, "Accept-Encoding", "identity");
    if (body) esp_http_client_set_header(c, "Content-Type", "application/json");
    char *auth = NULL;
    if (bearer && bearer[0]) {
        const size_t n = strlen(bearer) + 8;
        auth = psram_malloc(n);
        if (auth) {
            snprintf(auth, n, "Bearer %s", bearer);
            esp_http_client_set_header(c, "Authorization", auth);
        }
    }
    int n = -1;
    const int blen = body ? (int)strlen(body) : 0;
    esp_err_t e = esp_http_client_open(c, blen);
    if (e != ESP_OK) {
        snprintf(err, err_len, "cannot reach Bambu (%s)", esp_err_to_name(e));
    } else if (blen && esp_http_client_write(c, body, blen) != blen) {
        snprintf(err, err_len, "sending to Bambu failed");
    } else if (esp_http_client_fetch_headers(c) < 0) {
        snprintf(err, err_len, "no reply from Bambu");
    } else {
        *status = esp_http_client_get_status_code(c);
        n = 0;
        while (n < cap - 1) {
            const int r = esp_http_client_read(c, resp + n, cap - 1 - n);
            if (r <= 0) break;
            n += r;
        }
        resp[n] = '\0';
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    if (auth) free(auth);
    return n;
}

// ------------------------------------------------------------ MQTT
static void mqtt_ev(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    esp_mqtt_event_handle_t ev = data;
    switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_CONNECTED:
        esp_mqtt_client_subscribe(ev->client, s_topic_rx, 0);
        esp_mqtt_client_publish(ev->client, s_topic_tx, PUSHALL, 0, 0, 0);
        lock();
        s_conn = CONN_CONNECTED;
        s_backoff_s = 0;
        s_since_us = s_last_pushall_us = s_push_ref_us = esp_timer_get_time();
        s_push_idx = 0;
        s_awaiting = true;
        set_msg("");
        unlock();
        ESP_LOGI(TAG, "connected to the Bambu cloud; asked the printer for its status");
        break;
    case MQTT_EVENT_DISCONNECTED:
        lock();
        s_fresh = false;
        if (s_conn != CONN_REFUSED && s_conn != CONN_PAUSED && s_conn != CONN_OFF) {
            s_backoff_s = s_backoff_s ? (s_backoff_s * 2 > BACKOFF_MAX_S ? BACKOFF_MAX_S : s_backoff_s * 2)
                                      : BACKOFF_MIN_S;
            s_next_try_us = esp_timer_get_time() + (int64_t)s_backoff_s * 1000000;
            s_conn = CONN_WAITING;
            ESP_LOGW(TAG, "connection lost; retrying in %d s", s_backoff_s);
        }
        unlock();
        break;
    case MQTT_EVENT_ERROR:
        if (ev->error_handle && ev->error_handle->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED) {
            const int rc = ev->error_handle->connect_return_code;
            lock();
            if (rc == MQTT_CONNECTION_REFUSE_BAD_USERNAME || rc == MQTT_CONNECTION_REFUSE_NOT_AUTHORIZED) {
                s_conn = CONN_REFUSED;
                set_msg("Bambu refused the sign-in (token expired?): sign in again");
            } else {
                char m[64];
                snprintf(m, sizeof(m), "Bambu broker refused the connection (code %d)", rc);
                set_msg(m);
            }
            unlock();
            ESP_LOGW(TAG, "broker refused the connection (code %d)", rc);
        } else if (ev->error_handle && ev->error_handle->error_type == MQTT_ERROR_TYPE_TCP_TRANSPORT) {
            lock();
            set_msg("cannot reach the Bambu cloud (TLS/TCP)");
            unlock();
        }
        break;
    case MQTT_EVENT_DATA: {
        // Large reports arrive in pieces: put them back together.
        const int total = ev->total_data_len, off = ev->current_data_offset;
        if (total <= 0 || total > REPORT_MAX || off < 0 || off + ev->data_len > total) break;
        if ((size_t)total + 1 > s_rx_cap) {
            size_t cap = 32 * 1024;
            while (cap < (size_t)total + 1) cap *= 2;
            char *nb = heap_caps_realloc(s_rx, cap, MALLOC_CAP_SPIRAM);
            if (!nb) nb = realloc(s_rx, cap);
            if (!nb) {
                ESP_LOGW(TAG, "no memory for a %d byte report", total);
                break;
            }
            s_rx = nb;
            s_rx_cap = cap;
        }
        memcpy(s_rx + off, ev->data, (size_t)ev->data_len);
        if (off + ev->data_len < total) break; // more pieces to come
        s_rx[total] = '\0';
        lock();
        if (bambu_report_apply(&s_st, s_rx)) {
            const int64_t t = esp_timer_get_time();
            // A report soon after a status request is its reply; any other
            // report means the printer is talking by itself: start the
            // request schedule again.
            if (!(s_awaiting && t - s_last_pushall_us < REPLY_WAIT_US)) {
                s_push_ref_us = t;
                s_push_idx = 0;
            }
            s_awaiting = false;
            s_offline = false;
            s_fresh = true;
            s_last_report_us = t;
        }
        unlock();
        break;
    }
    default:
        break;
    }
}

// Task only.
static void mqtt_stop(void)
{
    if (!s_mqtt) return;
    esp_mqtt_client_stop(s_mqtt);
    esp_mqtt_client_destroy(s_mqtt);
    s_mqtt = NULL;
    ESP_LOGI(TAG, "disconnected from the Bambu cloud");
}

// Task only, without s_mx: esp-mqtt dispatches events (mqtt_ev, which takes
// s_mx) while holding its own lock, and its API calls take that lock too, so
// calling it with s_mx held could deadlock. esp-mqtt copies the strings.
static void mqtt_start(void)
{
    const settings_t *c = settings_get();
    char *token = psram_malloc(SETTINGS_BAMBU_TOKEN_MAX);
    if (!token) return;
    lock();
    snprintf(token, SETTINGS_BAMBU_TOKEN_MAX, "%s", s_token);
    unlock();
    snprintf(s_topic_rx, sizeof(s_topic_rx), "device/%s/report", c->bambu_serial);
    snprintf(s_topic_tx, sizeof(s_topic_tx), "device/%s/request", c->bambu_serial);
    snprintf(s_client_id, sizeof(s_client_id), "monitor-sen66-%08x", (unsigned)(esp_timer_get_time() & 0xFFFFFFFF));
    snprintf(s_user, sizeof(s_user), "%s", c->bambu_user);
    const esp_mqtt_client_config_t m = {
        .broker.address.hostname = s_broker[region()],
        .broker.address.port = MQTT_PORT,
        .broker.address.transport = MQTT_TRANSPORT_OVER_SSL,
        .broker.verification.crt_bundle_attach = esp_crt_bundle_attach,
        .credentials.client_id = s_client_id,
        .credentials.username = s_user,
        .credentials.authentication.password = token,
        .session.keepalive = 60,
        .session.protocol_ver = MQTT_PROTOCOL_V_3_1_1,
        .network.timeout_ms = 15000,
        .network.disable_auto_reconnect = true, // our own back-off (bambu_tick)
        .buffer.size = 8192,      // incoming pieces; reports are reassembled in s_rx
        .buffer.out_size = 1024,
        .task.stack_size = 7168,
    };
    esp_mqtt_client_handle_t h = esp_mqtt_client_init(&m);
    memset(token, 0, SETTINGS_BAMBU_TOKEN_MAX);
    free(token);
    bool ok = false;
    if (h) {
        esp_mqtt_client_register_event(h, MQTT_EVENT_ANY, mqtt_ev, NULL);
        ok = esp_mqtt_client_start(h) == ESP_OK;
        if (!ok) esp_mqtt_client_destroy(h);
    }
    lock();
    if (ok) {
        s_mqtt = h;
        s_conn = CONN_CONNECTING;
    } else {
        set_msg(h ? "the printer connection did not start" : "no memory for the printer connection");
        s_conn = CONN_WAITING;
        s_backoff_s = BACKOFF_MAX_S / 2;
        s_next_try_us = esp_timer_get_time() + (int64_t)s_backoff_s * 1000000;
    }
    unlock();
    if (ok) ESP_LOGI(TAG, "connecting to %s:%d for printer %s", s_broker[region()], MQTT_PORT, c->bambu_serial);
}


// ------------------------------------------------------------ fan automation
// fork.10.2 (owner). With "Fan follows the printer" on: the plug goes on
// when a print starts; when it finishes, fails or is cancelled, a countdown
// of fan_off_delay_min starts and the plug goes off at its end. The countdown
// only runs if that print really started (seen printing here). If contact
// with the printer is lost while a print runs (cloud connection down, or a
// status request gets no reply), the countdown starts too; if the printer
// comes back still printing, it is cancelled. A manual press wins until the
// next print event.
static bool printing_state(const char *s)
{
    return !strcmp(s, "RUNNING") || !strcmp(s, "PREPARE") || !strcmp(s, "PAUSE");
}

static void fan_note(const char *what, bool with_time)
{
    char hm[8] = "";
    const time_t t = time(NULL);
    if (with_time && t > 1700000000) {
        struct tm lt;
        localtime_r(&t, &lt);
        strftime(hm, sizeof(hm), " %H:%M", &lt);
    }
    snprintf(s_fan_note, sizeof(s_fan_note), "%s%s", what, hm);
}

static void fan_tick(int64_t now)
{
    const settings_t *c = settings_get();
    int act = -1; // 0 = off, 1 = on
    lock();
    if (!c->fan_follows_printer || !c->printer_monitoring || s_paused) {
        s_off_due_us = 0;
        unlock();
        return;
    }
    // Contact needs a report since the last (re)connect, and no unanswered
    // request: stale values from before a loss must not cancel the countdown.
    const bool contact = s_conn == CONN_CONNECTED && s_st.have_report && s_fresh && !s_offline;
    const int64_t delay = (int64_t)c->fan_off_delay_min * 60 * 1000000;
    if (contact) {
        const bool printing = printing_state(s_st.state);
        if (printing && !s_job_active) {
            s_job_active = true;
            s_manual = false;
            s_off_due_us = 0;
            act = 1;
            fan_note("on: print started", true);
        } else if (printing && s_off_due_us && s_off_for_contact) {
            s_off_due_us = 0;
            fan_note("on: printer back, still printing", true);
        } else if (!printing && s_job_active) {
            s_job_active = false;
            s_manual = false;
            s_off_due_us = now + delay;
            s_off_for_contact = false;
            fan_note(!strcmp(s_st.state, "FAILED") ? "print failed or cancelled" : "print finished", true);
        }
    } else if (s_job_active && !s_off_due_us && !s_manual) {
        s_off_due_us = now + delay;
        s_off_for_contact = true;
        fan_note("contact with the printer lost", true);
    }
    if (s_off_due_us && now >= s_off_due_us) {
        s_off_due_us = 0;
        if (s_off_for_contact) s_job_active = false;
        act = 0;
        fan_note("off: countdown ended", true);
    }
    unlock();
    if (act >= 0) {
        ESP_LOGI(TAG, "fan follows the printer: %s", s_fan_note);
        if (s_fan_cb) s_fan_cb(act == 1);
    }
}

void bambu_set_fan_cb(void (*cb)(bool on)) { s_fan_cb = cb; }

void bambu_fan_manual(bool on)
{
    if (!ensure_init_lock()) return;
    lock();
    s_manual = true;
    s_off_due_us = 0;
    fan_note(on ? "on by hand" : "off by hand", true);
    unlock();
}

// One step of the background task (also driven directly by the host test).
// Decides under s_mx, then acts on the MQTT client without it.
static void bambu_tick(void)
{
    const settings_t *c = settings_get();
    const int64_t now = esp_timer_get_time();
    enum { DO_NOTHING, DO_STOP, DO_START, DO_RECONNECT, DO_PUSHALL } act = DO_NOTHING;
    bool restart;

    lock();
    restart = s_restart;
    s_restart = false;
    unlock();
    if (restart) {
        mqtt_stop();
        lock();
        bambu_status_reset(&s_st);
        s_last_report_us = s_last_pushall_us = s_since_us = s_push_ref_us = 0;
        s_push_idx = 0;
        s_awaiting = false;
        s_offline = s_fresh = false;
        s_backoff_s = 0;
        s_next_try_us = 0;
        s_conn = CONN_OFF;
        set_msg("");
        unlock();
    }

    lock();
    int idle = -1; // the state to show when there should be no connection
    if (!c->printer_monitoring) idle = CONN_OFF;
    else if (s_paused) idle = CONN_PAUSED;
    else if (!s_token[0] || !c->bambu_user[0]) idle = CONN_SIGNED_OUT;
    else if (!c->bambu_serial[0]) idle = CONN_NO_PRINTER;
    else if (net_state() != NET_CONNECTED) idle = CONN_NO_WIFI;

    if (idle >= 0) {
        s_conn = (conn_t)idle;
        if (s_mqtt) act = DO_STOP;
    } else if (s_conn == CONN_REFUSED) { // until the next sign-in
        if (s_mqtt) act = DO_STOP;
    } else if (!s_mqtt) {
        if (now >= s_next_try_us) act = DO_START;
        else s_conn = CONN_WAITING;
    } else if (s_conn == CONN_WAITING && now >= s_next_try_us) {
        s_conn = CONN_CONNECTING;
        act = DO_RECONNECT;
    } else if (s_conn == CONN_CONNECTED) {
        // Status requests on the schedule above (a printer switched on later
        // answers the next one), or at once for the web Refresh button.
        int64_t due = 0;
        for (int i = 0; i <= s_push_idx; i++) due += (int64_t)PUSH_GAP_S[i < 3 ? i : 3] * 1000000;
        if (s_refresh || now - s_push_ref_us >= due) {
            if (!s_refresh) s_push_idx++;
            s_refresh = false;
            s_last_pushall_us = now;
            s_awaiting = true;
            act = DO_PUSHALL;
        }
    }
    // fork.10.2: offline stays set until the printer sends a report again
    // (a later request must not make it look online for 20 s)
    if (s_conn == CONN_CONNECTED && s_awaiting && now - s_last_pushall_us >= REPLY_WAIT_US) s_offline = true;
    unlock();

    switch (act) {
    case DO_STOP:      mqtt_stop(); break;
    case DO_START:     mqtt_start(); break;
    case DO_RECONNECT: esp_mqtt_client_reconnect(s_mqtt); break;
    case DO_PUSHALL:
        esp_mqtt_client_publish(s_mqtt, s_topic_tx, PUSHALL, 0, 0, 0);
        ESP_LOGI(TAG, "asked the printer for its status");
        break;
    default: break;
    }
    fan_tick(now);
}

#ifdef BAMBU_HOST_TEST
void bambu_test_tick(void) { bambu_tick(); }
#endif

static void bambu_task(void *arg)
{
    (void)arg;
    for (;;) {
        bambu_tick();
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

static bool ensure_init(void)
{
    if (s_mx) return true;
    s_mx = xSemaphoreCreateMutex();
    s_token = psram_malloc(SETTINGS_BAMBU_TOKEN_MAX);
    if (!s_mx || !s_token) return false;
    s_token[0] = '\0';
    bambu_status_reset(&s_st);
    return true;
}

void bambu_init(void)
{
    if (!ensure_init()) {
        ESP_LOGE(TAG, "no memory");
        return;
    }
    if (settings_load_bambu_token(s_token, SETTINGS_BAMBU_TOKEN_MAX) != ESP_OK) s_token[0] = '\0';
    const settings_t *c = settings_get();
    if (!c->printer_monitoring) {
        ESP_LOGI(TAG, "printer monitoring is off: no Bambu connection");
        return;
    }
    ESP_LOGI(TAG, "printer monitoring on (%s, printer %s)", s_token[0] ? "signed in" : "signed out",
             c->bambu_serial[0] ? c->bambu_serial : "none chosen");
    // 4 KB is enough: the TLS work happens in the MQTT client's own task.
    if (xTaskCreate(bambu_task, "bambu", 4096, NULL, 3, NULL) != pdPASS)
        ESP_LOGE(TAG, "could not start the task");
}

void bambu_set_paused(bool paused)
{
    if (!s_mx) return;
    lock();
    s_paused = paused;
    unlock();
#ifndef BAMBU_HOST_TEST
    // Only the bambu task touches the client; it closes it on its next tick
    // (once a second). Wait for that, so it is gone before WiFi stops.
    if (paused) vTaskDelay(pdMS_TO_TICKS(1200));
#endif
}

// ------------------------------------------------------------ web side
static int reply(char *out, size_t len, bool ok, const char *step, const char *msg)
{
    char e[200];
    bambu_json_escape(e, sizeof(e), msg);
    const int n = snprintf(out, len, "{\"ok\":%s,\"step\":\"%s\",\"msg\":\"%s\"}", ok ? "true" : "false",
                           step, e);
    return (n < 0 || (size_t)n >= len) ? 0 : n;
}

// Fetches the printer list with the current token. Called without s_mx.
static bool fetch_printers(const char *token, char *err, size_t err_len)
{
    char url[96];
    snprintf(url, sizeof(url), "%s/v1/iot-service/api/user/bind", s_api[region()]);
    char *resp = psram_malloc(HTTP_RESP_MAX);
    if (!resp) {
        snprintf(err, err_len, "out of memory");
        return false;
    }
    int st;
    const int n = https(url, NULL, token, resp, HTTP_RESP_MAX, &st, NULL, 0, err, err_len);
    bool ok = false;
    if (n >= 0 && st == 200) {
        bambu_printer_t list[BAMBU_PRINTERS_MAX];
        const int np = bambu_parse_printers(resp, list, BAMBU_PRINTERS_MAX);
        lock();
        memcpy(s_printers, list, sizeof(list));
        s_nprinters = np;
        unlock();
        ok = true;
    } else if (n >= 0) {
        snprintf(err, err_len, "printer list refused (HTTP %d)", st);
    }
    free(resp);
    return ok;
}

// The token is in hand: find the MQTT user name, store everything, load the
// printer list (and pick the printer if there is only one).
static int finish_signin(const char *token, const char *email, int reg, char *out, size_t len)
{
    char user[24] = "", err[96] = "";
    if (!bambu_token_username(token, user, sizeof(user))) {
        char url[96];
        snprintf(url, sizeof(url), "%s/v1/design-user-service/my/preference", s_api[reg]);
        char *resp = psram_malloc(HTTP_RESP_MAX);
        if (!resp) return reply(out, len, false, "", "out of memory");
        int st;
        const int n = https(url, NULL, token, resp, HTTP_RESP_MAX, &st, NULL, 0, err, sizeof(err));
        if (n >= 0 && st == 200) bambu_parse_uid(resp, user, sizeof(user));
        free(resp);
    }
    if (!user[0]) return reply(out, len, false, "", err[0] ? err : "signed in, but Bambu did not say the account id");

    if (settings_save_bambu_token(token) != ESP_OK) return reply(out, len, false, "", "could not store the token");
    lock();
    snprintf(s_token, SETTINGS_BAMBU_TOKEN_MAX, "%s", token);
    s_tfa_key[0] = s_pending_email[0] = '\0';
    settings_t *c = settings_get();
    snprintf(c->bambu_email, sizeof(c->bambu_email), "%s", email);
    snprintf(c->bambu_user, sizeof(c->bambu_user), "%s", user);
    c->bambu_region = (uint8_t)reg;
    unlock();

    const bool listed = fetch_printers(token, err, sizeof(err));
    lock();
    bool found = false;
    for (int i = 0; i < s_nprinters; i++) found |= strcmp(s_printers[i].serial, c->bambu_serial) == 0;
    if (!found && listed) c->bambu_serial[0] = '\0';
    // fork.10.1 (owner): no printer chosen yet: take the first in the list
    if (!c->bambu_serial[0] && s_nprinters > 0)
        snprintf(c->bambu_serial, sizeof(c->bambu_serial), "%s", s_printers[0].serial);
    s_list_tried = true;
    s_restart = true;
    unlock();
    settings_save();
    ESP_LOGI(TAG, "signed in (%s), %d printer(s)", user, s_nprinters);
    return reply(out, len, true, "done", listed ? "Signed in." : "Signed in, but the printer list did not load: press Refresh.");
}

int bambu_web_login(const char *email, const char *password, int reg, char *out, size_t len)
{
    if (!ensure_init()) return reply(out, len, false, "", "out of memory");
    if (!email || !email[0] || !password || !password[0])
        return reply(out, len, false, "", "enter the email and the password");
    if (strlen(email) >= sizeof(s_pending_email)) return reply(out, len, false, "", "email too long");
    reg = (reg == 1) ? 1 : 0;
    // The body holds the password: built in PSRAM and wiped after use.
    char e1[2 * 64 + 1], *body = psram_malloc(1024), *resp = psram_malloc(HTTP_RESP_MAX);
    char *token = psram_malloc(SETTINGS_BAMBU_TOKEN_MAX);
    if (!body || !resp || !token) {
        free(body); free(resp); free(token);
        return reply(out, len, false, "", "out of memory");
    }
    bambu_json_escape(e1, sizeof(e1), email);
    int bl = snprintf(body, 1024, "{\"account\":\"%s\",\"password\":\"", e1);
    bl += (int)bambu_json_escape(body + bl, 1024 - bl - 24, password);
    snprintf(body + bl, 1024 - bl, "\",\"apiError\":\"\"}");
    char url[96], err[96] = "", key[sizeof(s_tfa_key)];
    snprintf(url, sizeof(url), "%s/v1/user-service/user/login", s_api[reg]);
    int st;
    const int n = https(url, body, NULL, resp, HTTP_RESP_MAX, &st, NULL, 0, err, sizeof(err));
    memset(body, 0, 1024);
    free(body);
    int r;
    if (n < 0) {
        r = reply(out, len, false, "", err);
    } else {
        switch (bambu_parse_login(resp, st, token, SETTINGS_BAMBU_TOKEN_MAX, key, sizeof(key), err, sizeof(err))) {
        case BAMBU_LOGIN_TOKEN:
            r = finish_signin(token, email, reg, out, len);
            break;
        case BAMBU_LOGIN_NEED_CODE: {
            lock();
            snprintf(s_pending_email, sizeof(s_pending_email), "%s", email);
            s_pending_region = reg;
            s_tfa_key[0] = '\0';
            unlock();
            char b2[200];
            snprintf(b2, sizeof(b2), "{\"email\":\"%s\",\"type\":\"codeLogin\"}", e1);
            snprintf(url, sizeof(url), "%s/v1/user-service/user/sendemail/code", s_api[reg]);
            const int n2 = https(url, b2, NULL, resp, HTTP_RESP_MAX, &st, NULL, 0, err, sizeof(err));
            char m[200], masked[80];
            bambu_mask_email(email, masked, sizeof(masked));
            if (n2 >= 0 && st >= 200 && st < 300)
                snprintf(m, sizeof(m), "Bambu emailed a code to %s. Enter it and press Sign in.", masked);
            else
                snprintf(m, sizeof(m), "Bambu wants an emailed code, but sending it failed (%.60s). Try again.",
                         n2 < 0 ? err : "refused");
            r = reply(out, len, n2 >= 0 && st >= 200 && st < 300, "code", m);
            break;
        }
        case BAMBU_LOGIN_NEED_TFA:
            lock();
            snprintf(s_tfa_key, sizeof(s_tfa_key), "%s", key);
            snprintf(s_pending_email, sizeof(s_pending_email), "%s", email);
            s_pending_region = reg;
            unlock();
            r = reply(out, len, true, "tfa", "Enter the code from your authenticator app and press Sign in.");
            break;
        default:
            r = reply(out, len, false, "", err);
            break;
        }
    }
    memset(token, 0, SETTINGS_BAMBU_TOKEN_MAX);
    free(token);
    free(resp);
    return r;
}

int bambu_web_code(const char *code, char *out, size_t len)
{
    if (!ensure_init()) return reply(out, len, false, "", "out of memory");
    lock();
    char email[64], key[sizeof(s_tfa_key)];
    snprintf(email, sizeof(email), "%s", s_pending_email);
    snprintf(key, sizeof(key), "%s", s_tfa_key);
    const int reg = s_pending_region;
    unlock();
    if (!email[0]) return reply(out, len, false, "", "press Send code first");
    // Codes are 6 digits; refuse anything else rather than send it.
    size_t cl = code ? strlen(code) : 0;
    if (cl < 4 || cl > 8 || strspn(code, "0123456789") != cl) return reply(out, len, false, "code", "the code is the digits from the email");

    char *resp = psram_malloc(HTTP_RESP_MAX), *token = psram_malloc(SETTINGS_BAMBU_TOKEN_MAX);
    if (!resp || !token) {
        free(resp); free(token);
        return reply(out, len, false, "", "out of memory");
    }
    char url[96], body[320], err[96] = "", e1[2 * 64 + 1], k[sizeof(s_tfa_key)];
    int st, r;
    bambu_json_escape(e1, sizeof(e1), email);
    if (key[0]) {
        bambu_json_escape(k, sizeof(k), key);
        snprintf(url, sizeof(url), "%s/api/sign-in/tfa", s_site[reg]);
        snprintf(body, sizeof(body), "{\"tfaKey\":\"%s\",\"tfaCode\":\"%s\"}", k, code);
        const int n = https(url, body, NULL, resp, HTTP_RESP_MAX, &st, token, SETTINGS_BAMBU_TOKEN_MAX, err, sizeof(err));
        if (n >= 0 && st == 200 && token[0]) r = finish_signin(token, email, reg, out, len);
        else r = reply(out, len, false, "tfa", n < 0 ? err : "code refused: enter a fresh one");
    } else {
        snprintf(url, sizeof(url), "%s/v1/user-service/user/login", s_api[reg]);
        snprintf(body, sizeof(body), "{\"account\":\"%s\",\"code\":\"%s\"}", e1, code);
        const int n = https(url, body, NULL, resp, HTTP_RESP_MAX, &st, NULL, 0, err, sizeof(err));
        if (n < 0) {
            r = reply(out, len, false, "code", err);
        } else if (bambu_parse_login(resp, st, token, SETTINGS_BAMBU_TOKEN_MAX, k, sizeof(k), err, sizeof(err)) ==
                   BAMBU_LOGIN_TOKEN) {
            r = finish_signin(token, email, reg, out, len);
        } else {
            r = reply(out, len, false, "code", st == 400 ? "code wrong or expired: press Send code for a new one" : err);
        }
    }
    memset(token, 0, SETTINGS_BAMBU_TOKEN_MAX);
    free(token);
    free(resp);
    return r;
}

int bambu_web_list(char *out, size_t len)
{
    if (!ensure_init()) return reply(out, len, false, "", "out of memory");
    char *token = psram_malloc(SETTINGS_BAMBU_TOKEN_MAX);
    if (!token) return reply(out, len, false, "", "out of memory");
    lock();
    snprintf(token, SETTINGS_BAMBU_TOKEN_MAX, "%s", s_token);
    unlock();
    char err[96] = "";
    int r;
    if (!token[0]) r = reply(out, len, false, "", "sign in first");
    else if (fetch_printers(token, err, sizeof(err))) r = reply(out, len, true, "done", "Printer list updated.");
    else r = reply(out, len, false, "", err);
    memset(token, 0, SETTINGS_BAMBU_TOKEN_MAX);
    free(token);
    return r;
}

int bambu_web_select(const char *serial, char *out, size_t len)
{
    if (!ensure_init()) return reply(out, len, false, "", "out of memory");
    if (!serial || !serial[0] || strlen(serial) >= sizeof(((settings_t *)0)->bambu_serial) ||
        strspn(serial, "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz") != strlen(serial))
        return reply(out, len, false, "", "not a printer serial number");
    lock();
    settings_t *c = settings_get();
    snprintf(c->bambu_serial, sizeof(c->bambu_serial), "%s", serial);
    s_restart = true;
    unlock();
    settings_save();
    return reply(out, len, true, "done", "Printer chosen.");
}

int bambu_web_logout(char *out, size_t len)
{
    if (!ensure_init()) return reply(out, len, false, "", "out of memory");
    settings_save_bambu_token("");
    lock();
    s_token[0] = s_tfa_key[0] = s_pending_email[0] = '\0';
    settings_t *c = settings_get();
    c->bambu_email[0] = c->bambu_user[0] = '\0';
    s_nprinters = 0;
    s_list_tried = false;
    s_restart = true;
    unlock();
    settings_save();
    ESP_LOGI(TAG, "signed out");
    return reply(out, len, true, "done", "Signed out. The token was deleted from this device.");
}

// fork.10.1 (owner): after a restart the printer list was empty until
// "Refresh list". The first page view after boot (or sign-in) loads it, and
// picks the first printer if none is chosen. Web server task only (HTTPS).
static void list_once(void)
{
    lock();
    const bool need = !s_list_tried && s_token[0] && settings_get()->bambu_user[0];
    s_list_tried = true; // once, even if it fails: "Refresh list" retries
    unlock();
    if (!need) return;
    char *token = psram_malloc(SETTINGS_BAMBU_TOKEN_MAX);
    if (!token) return;
    lock();
    snprintf(token, SETTINGS_BAMBU_TOKEN_MAX, "%s", s_token);
    unlock();
    char err[96];
    const bool ok = fetch_printers(token, err, sizeof(err));
    memset(token, 0, SETTINGS_BAMBU_TOKEN_MAX);
    free(token);
    if (!ok) {
        ESP_LOGW(TAG, "printer list: %s", err);
        return;
    }
    lock();
    settings_t *c = settings_get();
    const bool pick = !c->bambu_serial[0] && s_nprinters > 0;
    if (pick) {
        snprintf(c->bambu_serial, sizeof(c->bambu_serial), "%s", s_printers[0].serial);
        s_restart = true;
    }
    unlock();
    if (pick) settings_save();
}

int bambu_web_refresh(char *out, size_t len)
{
    if (!ensure_init()) return reply(out, len, false, "", "out of memory");
    lock();
    const bool ok = s_conn == CONN_CONNECTED;
    if (ok) s_refresh = true; // the task sends it within a second
    unlock();
    return reply(out, len, ok, "done", ok ? "Asked the printer for its status." : "Not connected to the Bambu cloud.");
}

#ifdef BAMBU_HOST_TEST
void bambu_test_forget_list(void) { s_nprinters = 0; s_list_tried = false; }
#endif

int bambu_web_state(char *out, size_t len)
{
    if (!ensure_init()) return reply(out, len, false, "", "out of memory");
    list_once();
    const settings_t *c = settings_get();
    const int64_t now = esp_timer_get_time();
    char masked[80], msg[2 * sizeof(s_msg)], pending[16] = "";
    lock();
    bambu_mask_email(c->bambu_email, masked, sizeof(masked));
    bambu_json_escape(msg, sizeof(msg), s_msg);
    if (s_tfa_key[0]) strcpy(pending, "tfa");
    else if (s_pending_email[0]) strcpy(pending, "code");
    const bool signed_in = s_token[0] && c->bambu_user[0];
    // Before the task has run once (monitoring just switched on), say off.
    const conn_t conn = c->printer_monitoring ? s_conn : CONN_OFF;
    const long age = s_last_report_us ? (long)((now - s_last_report_us) / 1000000) : -1;
    const long since = (conn == CONN_CONNECTED && s_since_us) ? (long)((now - s_since_us) / 1000000) : -1;
    // fork.10.2
    const bool offline = conn == CONN_CONNECTED && s_offline;
    const long off_in = s_off_due_us ? (long)((s_off_due_us - now + 999999) / 1000000) : -1;
    const tapo_known_t pk = tapo_last();
    char note[2 * sizeof(s_fan_note)];
    bambu_json_escape(note, sizeof(note), s_fan_note);
    int n = snprintf(out, len,
                     "{\"enabled\":%s,\"signed_in\":%s,\"account\":\"%s\",\"region\":%d,\"pending\":\"%s\","
                     "\"conn\":\"%s\",\"msg\":\"%s\",\"serial\":\"%s\",\"report_age_s\":%ld,\"connected_s\":%ld,"
                     "\"offline\":%s,\"fan\":{\"follows\":%s,\"delay_min\":%u,\"off_in_s\":%ld,\"note\":\"%s\","
                     "\"plug\":\"%s\",\"busy\":%s},\"printers\":[",
                     c->printer_monitoring ? "true" : "false", signed_in ? "true" : "false", masked,
                     c->bambu_region, pending, CONN_NAME[conn], msg, c->bambu_serial, age, since,
                     offline ? "true" : "false", c->fan_follows_printer ? "true" : "false",
                     c->fan_off_delay_min, off_in, note,
                     !c->tapo_host[0] ? "none" : pk == TAPO_KNOWN_ON ? "on" : pk == TAPO_KNOWN_OFF ? "off" : "unknown",
                     tapo_busy() ? "true" : "false");
    for (int i = 0; i < s_nprinters && n > 0 && (size_t)n < len; i++) {
        char nm[2 * sizeof(s_printers[0].name)], md[2 * sizeof(s_printers[0].model)];
        bambu_json_escape(nm, sizeof(nm), s_printers[i].name);
        bambu_json_escape(md, sizeof(md), s_printers[i].model);
        n += snprintf(out + n, len - n, "%s{\"serial\":\"%s\",\"name\":\"%s\",\"model\":\"%s\",\"online\":%s}",
                      i ? "," : "", s_printers[i].serial, nm, md, s_printers[i].online ? "true" : "false");
    }
    if (n > 0 && (size_t)n < len) n += snprintf(out + n, len - n, "],\"printer\":");
    if (n > 0 && (size_t)n < len) {
        const int m = bambu_status_json(&s_st, out + n, len - n);
        n = m < 0 ? -1 : n + m;
    }
    unlock();
    if (n > 0 && (size_t)n + 2 <= len) {
        out[n++] = '}';
        out[n] = '\0';
        return n;
    }
    return reply(out, len, false, "", "status too long");
}
