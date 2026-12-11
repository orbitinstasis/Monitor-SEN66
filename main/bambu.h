// Bambu Lab printer monitoring over Bambu's cloud (fork.10, phase 1a: web
// page only, no screen page and no fan automation yet).
//
// Sign-in (web page): email + password, then the code Bambu emails (or a
// two-factor app code). The password goes only to api.bambulab.com over
// HTTPS with the certificate checked, and is never stored: the device keeps
// the access token Bambu returns (NVS key "bambu_tok") and the MQTT user
// name. With a printer chosen and the master switch on, a background task
// keeps a TLS MQTT session to Bambu's broker, subscribes to the printer's
// reports and asks for a full status ("pushall") when it connects and
// whenever no report has arrived for 3 minutes. So a printer switched on a
// day later is noticed within minutes. Reconnects back off from 5 s to 5 min.
// A refused token stops the retries until the next sign-in.
//
// Status only: no printer commands are ever sent besides "pushall".
#pragma once

#include <stdbool.h>
#include <stddef.h>

// Points cJSON's allocator at PSRAM (a status report parses into thousands
// of small nodes). Call once at boot, before anything uses cJSON.
void bambu_json_hooks(void);

// Starts the background task if printer monitoring is on. Call after WiFi.
void bambu_init(void);

// Sleep mode: closes the connection (true) or reopens it (false).
void bambu_set_paused(bool paused);

// ---- for the web server (blocking: they talk to Bambu over HTTPS) ----
// Each writes a JSON object for the page into `out` and returns its length.
int bambu_web_state(char *out, size_t len);                      // GET /api/printer
int bambu_web_login(const char *email, const char *password, int region,
                    char *out, size_t len);                      // step 1
int bambu_web_code(const char *code, char *out, size_t len);     // step 2
int bambu_web_select(const char *serial, char *out, size_t len);
int bambu_web_list(char *out, size_t len);                       // refresh the printer list
int bambu_web_logout(char *out, size_t len);
