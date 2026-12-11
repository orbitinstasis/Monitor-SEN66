#pragma once
#include "esp_err.h"
// Host stand-in: the real one attaches ESP-IDF's CA bundle to a TLS config.
esp_err_t esp_crt_bundle_attach(void *conf);
