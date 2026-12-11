// WiFi (station + configuration portal) and time via SNTP.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

typedef enum {
    NET_IDLE = 0,
    NET_CONNECTING,
    NET_CONNECTED,
    NET_PORTAL,   // own access point, waiting for the network to be configured
} net_state_t;

// Brings up netif, the event loop and the WiFi driver. Must be called once and
// BEFORE contiguous internal memory is needed for TLS.
esp_err_t net_init(void);

// Starts the connection according to the settings: if there is an SSID,
// station mode; otherwise it opens the configuration access point.
esp_err_t net_start(void);

net_state_t net_state(void);
const char *net_ip(void);       // "192.168.1.42" or "" if none
int net_rssi(void);             // dBm, 0 if not applicable
const char *net_device_id(void);// "sen66-a1b2c3", stable per MAC
const char *net_ap_ssid(void);  // portal SSID

// Radio power saving. On battery it is worth it: the modem sleeps between
// beacons. Plugged in we leave it off, because with DTIM ping and MQTT become
// erratic.
void net_set_power_save(bool enabled);

// fork.10 sleep mode: radio off (station and setup portal), and back on with
// the saved settings. While stopped, disconnect events are ignored (no
// retries, no portal).
void net_stop(void);
void net_resume(void);

// fork.10.1: the device answers as NET_HOSTNAME.local (mDNS) and gives the
// router the same name (DHCP). Call once after net_start().
#define NET_HOSTNAME "airring"
void net_mdns_start(void);

// Optional callback when SNTP syncs (to set the RTC).
void net_set_time_sync_cb(void (*cb)(void));
