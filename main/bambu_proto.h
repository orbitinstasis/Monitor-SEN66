// Bambu Lab cloud protocol, the parts that need no network (fork.10, phase
// 1a): parsing the sign-in and printer-list replies, reading the MQTT user
// name out of the access token, merging the printer's status reports, and
// writing the status as JSON for the web page.
//
// Pure C plus cJSON: no ESP-IDF, so it is tested on a PC (test/host). Own
// implementation; PrintSphere (github.com/cptkirki/PrintSphere, v1.7.9) was
// read as a protocol reference only, no code was copied.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BAMBU_AMS_MAX      6   // AMS / AMS 2 / AMS HT units shown
#define BAMBU_TRAYS_MAX    4   // slots per unit
#define BAMBU_NOZZLES_MAX  2   // H2D / X2D have two
#define BAMBU_HMS_MAX      4   // printer alerts kept
#define BAMBU_PRINTERS_MAX 8

typedef struct {
    bool present;      // a spool is loaded (the report gave a type or colour)
    char type[12];     // "PLA", "ABS", ...
    uint32_t rgba;     // tray_color "RRGGBBAA"
} bambu_tray_t;

typedef struct {
    int id;            // 0.. for AMS / AMS 2, 128.. for AMS HT
    int humidity_pct;  // -1 = unknown
    bool humidity_raw; // humidity_pct came from humidity_raw (a real %)
    float temp_c;      // NAN = unknown
    bambu_tray_t tray[BAMBU_TRAYS_MAX];
    int ntrays;
} bambu_ams_t;

typedef struct {
    bool have_report;          // at least one report since the last reset
    char state[16];            // gcode_state: IDLE, PREPARE, RUNNING, PAUSE, FINISH, FAILED...
    int percent;               // -1 = unknown
    int remaining_min;         // -1 = unknown
    int layer, total_layers;   // -1 = unknown
    char file[64];             // subtask_name
    float nozzle[BAMBU_NOZZLES_MAX];  // NAN = unknown
    int n_nozzles;
    float nozzle_target;       // NAN = unknown
    float bed, bed_target, chamber;
    int speed_level;           // spd_lvl: 1 silent, 2 standard, 3 sport, 4 ludicrous; 0 unknown
    bambu_ams_t ams[BAMBU_AMS_MAX];
    int n_ams;
    int tray_now;              // ams.tray_now: 255 = none, -1 = unknown
    uint32_t print_error;      // 0 = none
    char hms[BAMBU_HMS_MAX][24]; // "HMS_0300_0100_0001_0007"
    int n_hms;
} bambu_status_t;

void bambu_status_reset(bambu_status_t *st);

// Merges one MQTT report (device/<serial>/report) into `st`. Reports after
// the first full one ("pushall") are deltas: only the fields present change.
// `json` must be NUL-terminated. Returns false if it is not a print report.
bool bambu_report_apply(bambu_status_t *st, const char *json);

// The status as a JSON object ("{...}"), for GET /api/printer. Returns the
// length written, or -1 if it did not fit.
int bambu_status_json(const bambu_status_t *st, char *buf, size_t len);

// ---- sign-in
typedef enum {
    BAMBU_LOGIN_TOKEN = 0,  // signed in: `token` filled
    BAMBU_LOGIN_NEED_CODE,  // Bambu emailed a code: sign in again with it
    BAMBU_LOGIN_NEED_TFA,   // two-factor app code needed: `tfa_key` filled
    BAMBU_LOGIN_ERROR,      // `err` says why
} bambu_login_t;

// Reply of POST /v1/user-service/user/login (password or code).
bambu_login_t bambu_parse_login(const char *body, int http_status, char *token, size_t token_len,
                                char *tfa_key, size_t key_len, char *err, size_t err_len);

// The MQTT user name ("u_<uid>") from the access token, when it is a JWT
// whose payload carries "username" or "uid". False if it cannot tell (then
// ask GET /v1/design-user-service/my/preference: bambu_parse_uid()).
bool bambu_token_username(const char *token, char *out, size_t len);
bool bambu_parse_uid(const char *body, char *out, size_t len); // "u_<uid>"

// The "token=..." value of a Set-Cookie header (two-factor sign-in reply).
bool bambu_cookie_token(const char *set_cookie, char *out, size_t len);

typedef struct {
    char serial[24];
    char name[40];
    char model[32];
    bool online;
} bambu_printer_t;

// Reply of GET /v1/iot-service/api/user/bind. Returns how many were read.
int bambu_parse_printers(const char *body, bambu_printer_t *out, int max);

// JSON string escaping (no quotes added). Always NUL-terminates; returns
// the length written.
size_t bambu_json_escape(char *dst, size_t len, const char *src);

// "b***@example.com" for showing the account without the whole address.
void bambu_mask_email(const char *email, char *out, size_t len);
