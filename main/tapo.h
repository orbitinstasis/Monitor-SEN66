// TP-Link Tapo smart plug (for the printer's inline fan), switched over the
// local network with the KLAP protocol (see tapo_klap.h). Controlled from the
// web panel only: nothing switches the plug automatically.
//
// Blocking: one call does one or two requests (plus a handshake when the
// kept session is missing, expired or dropped by the plug), a few
// hundred ms on a healthy network and at most a few timeouts (4 s each) when
// the plug does not answer. Call it from the web server task, not the UI.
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

// Uses tapo_host / tapo_user / tapo_pass from the settings.
void tapo_run(tapo_action_t action, tapo_result_t *out);
