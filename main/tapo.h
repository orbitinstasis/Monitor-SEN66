// TP-Link Tapo smart plug (for the printer's inline fan), switched over the
// local network with the KLAP protocol (see tapo_klap.h). Controlled from the
// web panel only: nothing switches the plug automatically.
//
// Blocking: one call does one or two requests (plus a handshake when the
// kept session is missing, expired or dropped by the plug), a few
// hundred ms on a healthy network and at most a few timeouts (4 s each) when
// the plug does not answer. Never call it from the LVGL task.
// fork.10: thread-safe. tapo_run() holds a mutex for the whole call, so the
// web server and the swipe-down panel's background check can call it at the
// same time (the second waits for the first). Call tapo_init() once first.
#pragma once

#include <stdbool.h>

typedef enum {
    TAPO_STATUS = 0, // read whether the plug is on
    TAPO_ON,
    TAPO_OFF,
} tapo_action_t;

typedef struct {
    bool ok;        // the plug answered and the action succeeded
    bool on;        // plug state after the action (valid when ok)
    bool unconfirmed; // fork.6: switch accepted but the read-back failed
    char msg[128];  // human-readable result or error, ASCII
} tapo_result_t;

// Creates the mutex. Call once at boot, before any task can call tapo_run().
void tapo_init(void);

// Uses tapo_host / tapo_user / tapo_pass from the settings.
void tapo_run(tapo_action_t action, tapo_result_t *out);

// fork.10: the plug's last known state, from the last tapo_run() by anyone
// (web or panel). Does not block and never talks to the plug.
typedef enum {
    TAPO_KNOWN_NONE = 0,   // never asked since boot (or no plug configured)
    TAPO_KNOWN_ON,
    TAPO_KNOWN_OFF,
    TAPO_KNOWN_NO_ANSWER,  // the last call failed
} tapo_known_t;
tapo_known_t tapo_last(void);
// True while a tapo_run() is in progress (someone is talking to the plug).
bool tapo_busy(void);
