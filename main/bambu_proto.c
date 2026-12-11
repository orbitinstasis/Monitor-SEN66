#include "bambu_proto.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cJSON.h"

// ------------------------------------------------------------- helpers
static const cJSON *obj(const cJSON *o, const char *k)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsObject(v) ? v : NULL;
}

static const cJSON *arr(const cJSON *o, const char *k)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsArray(v) ? v : NULL;
}

// Numbers come as numbers or as strings ("humidity":"4", "temp":"25.1").
static bool num(const cJSON *o, const char *k, double *out)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
    if (cJSON_IsNumber(v)) {
        *out = v->valuedouble;
        return isfinite(*out);
    }
    if (cJSON_IsString(v) && v->valuestring && v->valuestring[0]) {
        char *end;
        const double d = strtod(v->valuestring, &end);
        if (end != v->valuestring && *end == '\0' && isfinite(d)) {
            *out = d;
            return true;
        }
    }
    return false;
}

static bool str(const cJSON *o, const char *k, char *out, size_t len)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
    if (!cJSON_IsString(v) || !v->valuestring) return false;
    snprintf(out, len, "%s", v->valuestring);
    return true;
}

// Newer printers (H2D, X2D...) pack a temperature as current | target << 16.
static float packed_current(double v) { return (float)((long)v & 0xFFFF); }
static float packed_target(double v) { return (float)(((long)v >> 16) & 0xFFFF); }

size_t bambu_json_escape(char *dst, size_t len, const char *src)
{
    size_t j = 0;
    if (!len) return 0;
    for (const unsigned char *p = (const unsigned char *)(src ? src : ""); *p && j + 1 < len; p++) {
        if (*p == '"' || *p == '\\') {
            if (j + 2 >= len) break;
            dst[j++] = '\\';
            dst[j++] = (char)*p;
        } else if (*p < 0x20) {
            if (j + 6 >= len) break;
            j += (size_t)snprintf(dst + j, len - j, "\\u%04x", *p);
        } else {
            dst[j++] = (char)*p;
        }
    }
    dst[j] = '\0';
    return j;
}

void bambu_mask_email(const char *email, char *out, size_t len)
{
    if (!email || !email[0]) { snprintf(out, len, "%s", ""); return; }
    const char *at = strchr(email, '@');
    if (!at) { snprintf(out, len, "%c***", email[0]); return; }
    snprintf(out, len, "%c***%s", email[0], at);
}

// ------------------------------------------------------------- status
void bambu_status_reset(bambu_status_t *st)
{
    memset(st, 0, sizeof(*st));
    st->percent = st->remaining_min = st->layer = st->total_layers = -1;
    for (int i = 0; i < BAMBU_NOZZLES_MAX; i++) st->nozzle[i] = NAN;
    st->nozzle_target = st->bed = st->bed_target = st->chamber = NAN;
    st->tray_now = -1;
}

static bambu_ams_t *ams_unit(bambu_status_t *st, int id)
{
    for (int i = 0; i < st->n_ams; i++)
        if (st->ams[i].id == id) return &st->ams[i];
    if (st->n_ams >= BAMBU_AMS_MAX) return NULL;
    bambu_ams_t *u = &st->ams[st->n_ams++];
    memset(u, 0, sizeof(*u));
    u->id = id;
    u->humidity_pct = -1;
    u->temp_c = NAN;
    return u;
}

static void apply_ams(bambu_status_t *st, const cJSON *ams)
{
    double d;
    if (num(ams, "tray_now", &d)) st->tray_now = (int)d;
    const cJSON *units = arr(ams, "ams");
    if (!units) return;
    for (const cJSON *u = units->child; u; u = u->next) {
        if (!cJSON_IsObject(u) || !num(u, "id", &d)) continue;
        bambu_ams_t *a = ams_unit(st, (int)d);
        if (!a) continue;
        // humidity_raw is a percentage; older units only send "humidity",
        // a 1..5 level (5 = driest). Shown as a rough percentage.
        // A unit that sent humidity_raw once keeps it: a later delta with
        // only the coarse level must not overwrite the real percentage.
        if (num(u, "humidity_raw", &d) && d >= 0 && d <= 100) {
            a->humidity_pct = (int)d;
            a->humidity_raw = true;
        } else if (!a->humidity_raw && num(u, "humidity", &d) && d >= 1 && d <= 5) {
            static const int approx[5] = {80, 60, 40, 25, 10};
            a->humidity_pct = approx[(int)d - 1];
        }
        if (num(u, "temp", &d) && d > -50 && d < 150) a->temp_c = (float)d;
        const cJSON *trays = arr(u, "tray");
        if (!trays) continue;
        for (const cJSON *t = trays->child; t; t = t->next) {
            if (!cJSON_IsObject(t) || !num(t, "id", &d) || d < 0 || d >= BAMBU_TRAYS_MAX) continue;
            const int ti = (int)d;
            bambu_tray_t *tr = &a->tray[ti];
            if (ti + 1 > a->ntrays) a->ntrays = ti + 1;
            char col[12] = "";
            const bool has_type = str(t, "tray_type", tr->type, sizeof(tr->type));
            const bool has_col = str(t, "tray_color", col, sizeof(col));
            if (has_col) tr->rgba = (uint32_t)strtoul(col, NULL, 16);
            // An empty slot comes as {"id":"2"} alone, or with empty fields.
            if (has_type || has_col) tr->present = tr->type[0] != '\0';
            else if (!cJSON_GetObjectItemCaseSensitive(t, "remain")) tr->present = false;
        }
    }
}

static void apply_device(bambu_status_t *st, const cJSON *dev)
{
    double d;
    const cJSON *ext = obj(dev, "extruder");
    const cJSON *info = ext ? arr(ext, "info") : NULL;
    if (info) {
        for (const cJSON *n = info->child; n; n = n->next) {
            if (!num(n, "id", &d) || d < 0 || d >= BAMBU_NOZZLES_MAX) continue;
            const int id = (int)d;
            if (num(n, "temp", &d)) {
                st->nozzle[id] = packed_current(d);
                if (id + 1 > st->n_nozzles) st->n_nozzles = id + 1;
            }
        }
    }
    const cJSON *bi = obj(obj(dev, "bed"), "info");
    if (bi && num(bi, "temp", &d)) {
        st->bed = packed_current(d);
        if (packed_target(d) > 0) st->bed_target = packed_target(d);
    }
    const cJSON *ci = obj(obj(dev, "ctc"), "info");
    if (!ci) ci = obj(obj(dev, "chamber"), "info");
    if (ci && num(ci, "temp", &d)) st->chamber = packed_current(d);
}

bool bambu_report_apply(bambu_status_t *st, const char *json)
{
    cJSON *root = json ? cJSON_Parse(json) : NULL;
    if (!root) return false;
    const cJSON *p = obj(root, "print");
    if (!p) {
        cJSON_Delete(root);
        return false;
    }
    double d;
    char s[64];
    st->have_report = true;
    if (str(p, "gcode_state", s, sizeof(s)) && s[0]) snprintf(st->state, sizeof(st->state), "%.15s", s);
    if (num(p, "mc_percent", &d) && d >= 0 && d <= 100) st->percent = (int)d;
    if (num(p, "mc_remaining_time", &d) && d >= 0) st->remaining_min = (int)d;
    if (num(p, "layer_num", &d) && d >= 0) st->layer = (int)d;
    if (num(p, "total_layer_num", &d) && d >= 0) st->total_layers = (int)d;
    if (str(p, "subtask_name", s, sizeof(s))) snprintf(st->file, sizeof(st->file), "%s", s);
    if (num(p, "nozzle_temper", &d)) {
        st->nozzle[0] = (float)d;
        if (st->n_nozzles < 1) st->n_nozzles = 1;
    }
    if (num(p, "nozzle_target_temper", &d)) st->nozzle_target = (float)d;
    if (num(p, "bed_temper", &d)) st->bed = (float)d;
    if (num(p, "bed_target_temper", &d)) st->bed_target = (float)d;
    if (num(p, "chamber_temper", &d)) st->chamber = (float)d;
    if (num(p, "spd_lvl", &d) && d >= 1 && d <= 4) st->speed_level = (int)d;
    if (num(p, "print_error", &d) && d >= 0) st->print_error = (uint32_t)d;
    const cJSON *dev = obj(p, "device");
    if (dev) apply_device(st, dev);
    const cJSON *ams = obj(p, "ams");
    if (ams) apply_ams(st, ams);
    const cJSON *hms = arr(p, "hms");
    if (hms) { // the whole current list every time it is sent
        st->n_hms = 0;
        for (const cJSON *h = hms->child; h && st->n_hms < BAMBU_HMS_MAX; h = h->next) {
            double a, c;
            if (!num(h, "attr", &a) || !num(h, "code", &c)) continue;
            const uint32_t ua = (uint32_t)a, uc = (uint32_t)c;
            snprintf(st->hms[st->n_hms++], sizeof(st->hms[0]), "HMS_%04X_%04X_%04X_%04X",
                     (unsigned)(ua >> 16), (unsigned)(ua & 0xFFFF), (unsigned)(uc >> 16),
                     (unsigned)(uc & 0xFFFF));
        }
    }
    cJSON_Delete(root);
    return true;
}

// Appends with snprintf semantics; *n becomes -1 once something did not fit.
static void ap(char *buf, size_t len, int *n, const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static void ap(char *buf, size_t len, int *n, const char *fmt, ...)
{
    if (*n < 0) return;
    va_list a;
    va_start(a, fmt);
    const int w = vsnprintf(buf + *n, len - (size_t)*n, fmt, a);
    va_end(a);
    if (w < 0 || (size_t)(*n + w) >= len) *n = -1;
    else *n += w;
}

static void ap_num(char *buf, size_t len, int *n, const char *key, float v)
{
    if (isnan(v)) ap(buf, len, n, ",\"%s\":null", key);
    else ap(buf, len, n, ",\"%s\":%.0f", key, v);
}

int bambu_status_json(const bambu_status_t *st, char *buf, size_t len)
{
    int n = 0;
    char e[2 * sizeof(st->file)];
    bambu_json_escape(e, sizeof(e), st->file);
    ap(buf, len, &n, "{\"have\":%s,\"state\":\"%s\",\"percent\":%d,\"remaining_min\":%d,"
       "\"layer\":%d,\"total_layers\":%d,\"file\":\"%s\",\"speed\":%d,\"error\":%u",
       st->have_report ? "true" : "false", st->state, st->percent, st->remaining_min,
       st->layer, st->total_layers, e, st->speed_level, (unsigned)st->print_error);
    ap(buf, len, &n, ",\"nozzles\":[");
    for (int i = 0; i < st->n_nozzles; i++) {
        if (isnan(st->nozzle[i])) ap(buf, len, &n, "%snull", i ? "," : "");
        else ap(buf, len, &n, "%s%.0f", i ? "," : "", st->nozzle[i]);
    }
    ap(buf, len, &n, "]");
    ap_num(buf, len, &n, "nozzle_target", st->nozzle_target);
    ap_num(buf, len, &n, "bed", st->bed);
    ap_num(buf, len, &n, "bed_target", st->bed_target);
    ap_num(buf, len, &n, "chamber", st->chamber);
    ap(buf, len, &n, ",\"tray_now\":%d,\"ams\":[", st->tray_now);
    for (int i = 0; i < st->n_ams; i++) {
        const bambu_ams_t *a = &st->ams[i];
        ap(buf, len, &n, "%s{\"id\":%d,\"hum\":%d", i ? "," : "", a->id, a->humidity_pct);
        ap_num(buf, len, &n, "temp", a->temp_c);
        ap(buf, len, &n, ",\"trays\":[");
        for (int t = 0; t < a->ntrays; t++) {
            char ty[2 * sizeof(a->tray[t].type)];
            bambu_json_escape(ty, sizeof(ty), a->tray[t].type);
            if (a->tray[t].present)
                ap(buf, len, &n, "%s{\"type\":\"%s\",\"rgb\":\"%06X\"}", t ? "," : "", ty,
                   (unsigned)(a->tray[t].rgba >> 8));
            else
                ap(buf, len, &n, "%snull", t ? "," : "");
        }
        ap(buf, len, &n, "]}");
    }
    ap(buf, len, &n, "],\"hms\":[");
    for (int i = 0; i < st->n_hms; i++) ap(buf, len, &n, "%s\"%s\"", i ? "," : "", st->hms[i]);
    ap(buf, len, &n, "]}");
    return n;
}

// ------------------------------------------------------------- sign-in
bambu_login_t bambu_parse_login(const char *body, int http_status, char *token, size_t token_len,
                                char *tfa_key, size_t key_len, char *err, size_t err_len)
{
    if (token_len) token[0] = '\0';
    if (key_len) tfa_key[0] = '\0';
    snprintf(err, err_len, "%s", "");
    cJSON *root = body ? cJSON_Parse(body) : NULL;
    if (!root) {
        snprintf(err, err_len, "unexpected reply from Bambu (HTTP %d)", http_status);
        return BAMBU_LOGIN_ERROR;
    }
    // Some replies wrap the fields in "data".
    const cJSON *data = obj(root, "data");
    char lt[16] = "", msg[96] = "";
    if (!str(root, "loginType", lt, sizeof(lt)) && data) str(data, "loginType", lt, sizeof(lt));
    if (!str(root, "accessToken", token, token_len) && data) str(data, "accessToken", token, token_len);
    if (!str(root, "message", msg, sizeof(msg)) && !str(root, "error", msg, sizeof(msg)))
        str(root, "msg", msg, sizeof(msg));

    bambu_login_t r;
    if (http_status >= 200 && http_status < 300 && token_len && token[0]) {
        r = BAMBU_LOGIN_TOKEN;
    } else if (strcmp(lt, "verifyCode") == 0) {
        r = BAMBU_LOGIN_NEED_CODE;
    } else if (strcmp(lt, "tfa") == 0) {
        if (!str(root, "tfaKey", tfa_key, key_len) && data) str(data, "tfaKey", tfa_key, key_len);
        r = BAMBU_LOGIN_NEED_TFA;
    } else {
        if (msg[0]) snprintf(err, err_len, "Bambu: %s", msg);
        else snprintf(err, err_len, "sign-in refused (HTTP %d)", http_status);
        r = BAMBU_LOGIN_ERROR;
    }
    if (r != BAMBU_LOGIN_TOKEN && token_len) token[0] = '\0';
    cJSON_Delete(root);
    return r;
}

static int b64val(int c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+' || c == '-') return 62;
    if (c == '/' || c == '_') return 63;
    return -1;
}

static bool username_from(const cJSON *o, char *out, size_t len)
{
    char s[40];
    double d;
    if (str(o, "username", s, sizeof(s)) && s[0]) {
        snprintf(out, len, "%s", s);
        return true;
    }
    if (str(o, "uidStr", s, sizeof(s)) && s[0]) {
        snprintf(out, len, "u_%s", s);
        return true;
    }
    if (num(o, "uid", &d) && d > 0) {
        snprintf(out, len, "u_%.0f", d);
        return true;
    }
    return false;
}

bool bambu_token_username(const char *token, char *out, size_t len)
{
    const char *p = token ? strchr(token, '.') : NULL;
    const char *q = p ? strchr(p + 1, '.') : NULL;
    if (!q || q - p - 1 > 3000) return false;
    // base64url-decode the payload (between the two dots)
    char dec[2300];
    size_t o = 0;
    unsigned acc = 0;
    int bits = 0;
    for (const char *c = p + 1; c < q; c++) {
        const int v = b64val((unsigned char)*c);
        if (v < 0) return false;
        acc = (acc << 6) | (unsigned)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (o + 1 >= sizeof(dec)) return false;
            dec[o++] = (char)((acc >> bits) & 0xFF);
        }
    }
    dec[o] = '\0';
    cJSON *root = cJSON_Parse(dec);
    if (!root) return false;
    const bool ok = username_from(root, out, len);
    cJSON_Delete(root);
    return ok;
}

bool bambu_parse_uid(const char *body, char *out, size_t len)
{
    cJSON *root = body ? cJSON_Parse(body) : NULL;
    if (!root) return false;
    bool ok = username_from(root, out, len);
    if (!ok && obj(root, "data")) ok = username_from(obj(root, "data"), out, len);
    cJSON_Delete(root);
    return ok;
}

bool bambu_cookie_token(const char *set_cookie, char *out, size_t len)
{
    if (!set_cookie) return false;
    // "token=abc; Path=/; ..." (also matches when several cookies are joined)
    for (const char *p = set_cookie; (p = strstr(p, "token=")) != NULL; p += 6) {
        if (p != set_cookie && p[-1] != ' ' && p[-1] != ';' && p[-1] != ',') continue;
        const char *v = p + 6;
        size_t n = strcspn(v, ";, ");
        if (!n || n + 1 > len) return false;
        memcpy(out, v, n);
        out[n] = '\0';
        return true;
    }
    return false;
}

int bambu_parse_printers(const char *body, bambu_printer_t *out, int max)
{
    cJSON *root = body ? cJSON_Parse(body) : NULL;
    if (!root) return 0;
    const cJSON *list = arr(root, "devices");
    if (!list && obj(root, "data")) list = arr(obj(root, "data"), "devices");
    int n = 0;
    for (const cJSON *d = list ? list->child : NULL; d && n < max; d = d->next) {
        bambu_printer_t *p = &out[n];
        memset(p, 0, sizeof(*p));
        if (!str(d, "dev_id", p->serial, sizeof(p->serial)) || !p->serial[0]) continue;
        str(d, "name", p->name, sizeof(p->name));
        if (!str(d, "dev_product_name", p->model, sizeof(p->model)))
            str(d, "dev_model_name", p->model, sizeof(p->model));
        const cJSON *on = cJSON_GetObjectItemCaseSensitive(d, "online");
        p->online = cJSON_IsTrue(on);
        n++;
    }
    cJSON_Delete(root);
    return n;
}
