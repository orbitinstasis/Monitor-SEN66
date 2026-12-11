#include "tapo.h"
#include "tapo_klap.h"
#include "settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "cJSON.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "tapo";

#define TAPO_TIMEOUT_MS 4000
#define TAPO_REPLY_MAX  4096  // get_device_info replies are about 1 KB

typedef struct {
    char cookie[96]; // "TP_SESSIONID=..." from the handshake1 reply
    int timeout_s;   // TIMEOUT=... from the same header (0 = not sent)
} hdr_ctx_t;

static esp_err_t on_event(esp_http_client_event_t *evt)
{
    hdr_ctx_t *ctx = evt->user_data;
    if (evt->event_id == HTTP_EVENT_ON_HEADER && ctx && evt->header_key && evt->header_value &&
        strcasecmp(evt->header_key, "Set-Cookie") == 0) {
        const char *p = strstr(evt->header_value, "TP_SESSIONID=");
        if (p) {
            size_t n = strcspn(p, ";");
            if (n >= sizeof(ctx->cookie)) n = sizeof(ctx->cookie) - 1;
            memcpy(ctx->cookie, p, n);
            ctx->cookie[n] = '\0';
        }
        const char *t = strstr(evt->header_value, "TIMEOUT=");
        if (t) ctx->timeout_s = atoi(t + 8);
    }
    return ESP_OK;
}

// One POST. Returns ESP_OK if the exchange happened (check *status).
static esp_err_t post(const char *url, const char *cookie, const uint8_t *body, int len,
                      uint8_t *reply, int cap, int *reply_len, int *status, hdr_ctx_t *ctx)
{
    esp_http_client_config_t cfg = {
        .url = url,
        .method = HTTP_METHOD_POST,
        .timeout_ms = TAPO_TIMEOUT_MS,
        .event_handler = on_event,
        .user_data = ctx,
        .disable_auto_redirect = true,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) return ESP_ERR_NO_MEM;
    esp_http_client_set_header(c, "Content-Type", "application/octet-stream");
    if (cookie && cookie[0]) esp_http_client_set_header(c, "Cookie", cookie);

    *reply_len = 0;
    *status = 0;
    esp_err_t err = esp_http_client_open(c, len);
    if (err == ESP_OK && esp_http_client_write(c, (const char *)body, len) != len) err = ESP_FAIL;
    if (err == ESP_OK && esp_http_client_fetch_headers(c) < 0) err = ESP_FAIL;
    if (err == ESP_OK) {
        *status = esp_http_client_get_status_code(c);
        int n = 0;
        while (n < cap) {
            const int r = esp_http_client_read(c, (char *)reply + n, cap - n);
            if (r <= 0) break;
            n += r;
        }
        *reply_len = n;
    }
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    return err;
}

// Handshake: fills `s` and the session cookie. Returns false with a message.
static bool handshake(const char *host, const char *user, const char *pass,
                      klap_session_t *s, hdr_ctx_t *ctx, tapo_result_t *out)
{
    char url[96];
    uint8_t local[KLAP_SEED_LEN], reply[64];
    int n = 0, status = 0;
    esp_fill_random(local, sizeof(local));

    snprintf(url, sizeof(url), "http://%s/app/handshake1", host);
    if (post(url, NULL, local, sizeof(local), reply, sizeof(reply), &n, &status, ctx) != ESP_OK) {
        snprintf(out->msg, sizeof(out->msg), "cannot reach the plug at %s", host);
        return false;
    }
    if (status != 200 || n != KLAP_SEED_LEN + KLAP_HASH_LEN) {
        snprintf(out->msg, sizeof(out->msg),
                 "plug refused the handshake (HTTP %d, %d bytes): check Third-Party "
                 "Compatibility in the Tapo app; newer firmware may use TPAP", status, n);
        return false;
    }
    const uint8_t *remote = reply, *server_hash = reply + KLAP_SEED_LEN;

    // The plug proves it knows the same credentials. Like python-kasa, fall
    // back to blank credentials (used by plugs never bound to an account).
    uint8_t auth[KLAP_HASH_LEN], expect[KLAP_HASH_LEN];
    klap_auth_hash(user, pass, auth);
    klap_hs1_hash(local, remote, auth, expect);
    if (memcmp(expect, server_hash, KLAP_HASH_LEN) != 0) {
        klap_auth_hash("", "", auth);
        klap_hs1_hash(local, remote, auth, expect);
        if (memcmp(expect, server_hash, KLAP_HASH_LEN) != 0) {
            snprintf(out->msg, sizeof(out->msg),
                     "wrong TP-Link email or password (the email is case-sensitive)");
            return false;
        }
        ESP_LOGW(TAG, "plug accepted blank credentials");
    }
    if (!ctx->cookie[0]) {
        snprintf(out->msg, sizeof(out->msg), "plug sent no session cookie");
        return false;
    }

    uint8_t hs2[KLAP_HASH_LEN];
    klap_hs2_hash(local, remote, auth, hs2);
    snprintf(url, sizeof(url), "http://%s/app/handshake2", host);
    if (post(url, ctx->cookie, hs2, sizeof(hs2), reply, sizeof(reply), &n, &status, NULL) != ESP_OK ||
        status != 200) {
        snprintf(out->msg, sizeof(out->msg), "handshake2 failed (HTTP %d)", status);
        return false;
    }
    klap_session_init(s, local, remote, auth);
    return true;
}

// Sends one JSON request. On success returns the parsed reply (caller frees).
static cJSON *request(const char *host, klap_session_t *s, const char *cookie,
                      const char *json, tapo_result_t *out, int *http_status)
{
    *http_status = 0;
    const size_t len = strlen(json);
    const size_t enc_cap = klap_encrypted_len(len);
    uint8_t *enc = malloc(enc_cap);
    uint8_t *reply = malloc(TAPO_REPLY_MAX);
    char *plain = malloc(TAPO_REPLY_MAX);
    cJSON *root = NULL;
    if (!enc || !reply || !plain) {
        snprintf(out->msg, sizeof(out->msg), "out of memory");
        goto done;
    }
    const size_t enc_len = klap_encrypt(s, json, len, enc, enc_cap);
    if (!enc_len) {
        snprintf(out->msg, sizeof(out->msg), "encryption failed");
        goto done;
    }
    char url[96];
    snprintf(url, sizeof(url), "http://%s/app/request?seq=%ld", host, (long)s->seq);
    int n = 0, status = 0;
    const esp_err_t perr = post(url, cookie, enc, (int)enc_len, reply, TAPO_REPLY_MAX, &n, &status, NULL);
    *http_status = status;
    if (perr != ESP_OK || status != 200) {
        snprintf(out->msg, sizeof(out->msg), "request failed (HTTP %d)", status);
        goto done;
    }
    if (!klap_decrypt(s, reply, (size_t)n, plain, TAPO_REPLY_MAX)) {
        snprintf(out->msg, sizeof(out->msg), "could not decrypt the plug's reply");
        goto done;
    }
    root = cJSON_Parse(plain);
    if (!root) {
        snprintf(out->msg, sizeof(out->msg), "plug reply is not JSON");
        goto done;
    }
    const cJSON *ec = cJSON_GetObjectItemCaseSensitive(root, "error_code");
    if (!cJSON_IsNumber(ec) || ec->valueint != 0) {
        snprintf(out->msg, sizeof(out->msg), "plug returned error %d",
                 cJSON_IsNumber(ec) ? ec->valueint : -99999);
        cJSON_Delete(root);
        root = NULL;
    }
done:
    free(enc);
    free(reply);
    free(plain);
    return root;
}

// fork.6: the KLAP session is kept between calls instead of a fresh
// handshake on every press. The owner saw intermittent "request failed
// (HTTP 403)" on Fan on/off (10-12-2026): the plug answers 403 when it no
// longer recognises the session, and a handshake per press makes that more
// likely. As python-kasa does: reuse the session until its TIMEOUT, and on a
// 403 redo the handshake once and retry that one request. The session is
// shared state: fork.10 serialises every call with s_mutex (tapo_run).
static struct {
    bool valid;
    klap_session_t s;
    char cookie[96];
    int64_t expires_us;
    char host[sizeof(((settings_t *)0)->tapo_host)];
    char user[sizeof(((settings_t *)0)->tapo_user)];
    char pass[sizeof(((settings_t *)0)->tapo_pass)];
} s_sess;

static bool session_matches(const settings_t *c)
{
    return s_sess.valid && esp_timer_get_time() < s_sess.expires_us &&
           strcmp(s_sess.host, c->tapo_host) == 0 && strcmp(s_sess.user, c->tapo_user) == 0 &&
           strcmp(s_sess.pass, c->tapo_pass) == 0;
}

static bool session_open(const settings_t *c, tapo_result_t *out)
{
    hdr_ctx_t ctx = {0};
    s_sess.valid = false;
    if (!handshake(c->tapo_host, c->tapo_user, c->tapo_pass, &s_sess.s, &ctx, out)) return false;
    strlcpy(s_sess.cookie, ctx.cookie, sizeof(s_sess.cookie));
    strlcpy(s_sess.host, c->tapo_host, sizeof(s_sess.host));
    strlcpy(s_sess.user, c->tapo_user, sizeof(s_sess.user));
    strlcpy(s_sess.pass, c->tapo_pass, sizeof(s_sess.pass));
    // Plugs send TIMEOUT=86400. Renew a minute early; if the header is
    // missing or odd, assume 10 minutes.
    int t = ctx.timeout_s;
    if (t < 120 || t > 86400) t = 600;
    s_sess.expires_us = esp_timer_get_time() + (int64_t)(t - 60) * 1000000;
    s_sess.valid = true;
    return true;
}

// One request on the kept session; on 401/403 (session dropped by the plug)
// one fresh handshake and one retry. Returns the parsed reply or NULL.
static cJSON *request_retry(const settings_t *c, const char *json, tapo_result_t *out)
{
    if (!session_matches(c) && !session_open(c, out)) return NULL;
    int status = 0;
    cJSON *r = request(c->tapo_host, &s_sess.s, s_sess.cookie, json, out, &status);
    if (r) return r;
    s_sess.valid = false; // whatever went wrong, start the next call afresh
    if (status != 401 && status != 403) return NULL;
    ESP_LOGI(TAG, "plug dropped the session (HTTP %d): new handshake", status);
    if (!session_open(c, out)) return NULL;
    r = request(c->tapo_host, &s_sess.s, s_sess.cookie, json, out, &status);
    if (!r) s_sess.valid = false;
    return r;
}

// fork.10
static SemaphoreHandle_t s_mutex;
static volatile tapo_known_t s_known;
static volatile bool s_busy;

void tapo_init(void)
{
    if (!s_mutex) s_mutex = xSemaphoreCreateMutex();
}

tapo_known_t tapo_last(void) { return s_known; }
bool tapo_busy(void) { return s_busy; }

static void tapo_run_locked(tapo_action_t action, tapo_result_t *out);

void tapo_run(tapo_action_t action, tapo_result_t *out)
{
    if (!s_mutex) tapo_init(); // safety net; app_main calls it at boot
    xSemaphoreTake(s_mutex, portMAX_DELAY);
    s_busy = true;
    tapo_run_locked(action, out);
    if (!settings_get()->tapo_host[0]) s_known = TAPO_KNOWN_NONE;
    else if (out->ok) s_known = out->on ? TAPO_KNOWN_ON : TAPO_KNOWN_OFF;
    else s_known = TAPO_KNOWN_NO_ANSWER;
    s_busy = false;
    xSemaphoreGive(s_mutex);
}

static void tapo_run_locked(tapo_action_t action, tapo_result_t *out)
{
    memset(out, 0, sizeof(*out));
    const settings_t *c = settings_get();
    if (!c->tapo_host[0]) {
        s_sess.valid = false;
        snprintf(out->msg, sizeof(out->msg), "no plug configured (set its IP address and save)");
        return;
    }

    bool switched = false;
    if (action == TAPO_ON || action == TAPO_OFF) {
        cJSON *r = request_retry(c,
                                 action == TAPO_ON
                                     ? "{\"method\":\"set_device_info\",\"params\":{\"device_on\":true}}"
                                     : "{\"method\":\"set_device_info\",\"params\":{\"device_on\":false}}",
                                 out);
        if (!r) {
            ESP_LOGW(TAG, "%s", out->msg);
            return;
        }
        cJSON_Delete(r);
        switched = true;
    }

    // Read the state back, so the panel shows what the plug reports rather
    // than what was asked for.
    cJSON *r = request_retry(c, "{\"method\":\"get_device_info\"}", out);
    if (!r) {
        if (switched) {
            // The switch command was accepted; only the read-back failed.
            // Say so instead of reporting a plain error (owner saw the plug
            // switch while the panel said "HTTP 403").
            char why[sizeof(out->msg)];
            strlcpy(why, out->msg, sizeof(why));
            out->ok = true;
            out->on = (action == TAPO_ON);
            out->unconfirmed = true;
            snprintf(out->msg, sizeof(out->msg), "switched %s, not confirmed (%.80s)",
                     out->on ? "ON" : "OFF", why);
        }
        ESP_LOGW(TAG, "%s", out->msg);
        return;
    }
    const cJSON *res = cJSON_GetObjectItemCaseSensitive(r, "result");
    const cJSON *on = cJSON_GetObjectItemCaseSensitive(res, "device_on");
    if (cJSON_IsBool(on)) {
        out->ok = true;
        out->on = cJSON_IsTrue(on);
        snprintf(out->msg, sizeof(out->msg), "plug is %s", out->on ? "ON" : "OFF");
        ESP_LOGI(TAG, "%s", out->msg);
    } else {
        snprintf(out->msg, sizeof(out->msg), "plug reply has no device_on field");
    }
    cJSON_Delete(r);
}
