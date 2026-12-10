# The MQTT broker

The device does not talk directly to Home Assistant or HomeKit: it publishes
over MQTT and they listen. So **you need a broker**, and it is the same step
whether you then go to [Home Assistant](../README.md#home-assistant) or
[Homebridge](HOMEBRIDGE.md). If you already have one, skip step 1.

The device works perfectly well without any of this: the screen and the web
panel (including the history chart and the sound alerts) need no broker.

## 1. Install Mosquitto

### If Home Assistant runs as HAOS or supervised

Settings > Add-ons > Add-on store, install **Mosquitto broker** and start it.
Create the user under Settings > People > Users and use it in step 3; the
add-on accepts HA credentials. That's it: HA detects its own broker and
offers to set up the MQTT integration for you.

### If it is plain Debian (DietPi, Raspberry Pi OS, a container)

`dietpi-software` does NOT include it in its catalogue (checked on DietPi
10.6): it is installed with apt.

```bash
apt-get install -y mosquitto mosquitto-clients
```

Mosquitto 2.x out of the box **only listens on localhost and rejects
anonymous connections**. Freshly installed, the monitor will not connect and
will not say why, so it has to be opened up:

```bash
cat > /etc/mosquitto/conf.d/local.conf <<'EOF'
listener 1883 0.0.0.0
allow_anonymous false
password_file /etc/mosquitto/passwd
EOF
mosquitto_passwd -c /etc/mosquitto/passwd monitor
chown mosquitto:mosquitto /etc/mosquitto/passwd
chmod 0600 /etc/mosquitto/passwd
systemctl restart mosquitto
```

Two stumbling blocks you will hit for sure:

- **Do not repeat `persistence` or `persistence_location`** in `conf.d`: they
  are already in the Debian package's `mosquitto.conf` and the service refuses
  to start with `Duplicate persistence_location value`.
- **The password file must be `mosquitto:mosquitto` and 0600.** With
  `root:root` the broker exits with status 13 (permission denied). Confusingly,
  `mosquitto_passwd`, running as root, warns about exactly the opposite: what
  matters is the broker, which runs as `mosquitto`.

Check that it really started, because `restart` does not complain even when
it fails:

```bash
systemctl is-active mosquitto && ss -lntp | grep 1883
```

## 2. Choose the discovery prefix

In the device's panel, the **discovery prefix** field decides whether it
announces itself:

| Value | Effect |
|---|---|
| `homeassistant` (default) | Publishes auto-discovery and HA creates the device with its 11 entities |
| empty | Publishes no discovery. This is what you want **if you use Homebridge** and not HA |

Leaving it empty with Homebridge is not cosmetic: otherwise eleven retained
config messages are left on the broker that nobody consumes.

## 3. Point the device at the broker

In its web panel (the IP the screen shows), under Network / Home Assistant:

- **MQTT broker**: `mqtt://BROKER-IP:1883`
- **Username** and **password**: the ones from step 1
- **Discovery prefix**: per the table above

On save it restarts and connects. The screen shows the network status inside
the ring.

## 4. Check that it publishes

From the broker machine, before touching HA or Homebridge. The state is
retained, so it should arrive **instantly**; if it takes a while, it is not
publishing:

```bash
mosquitto_sub -h localhost -u monitor -P 'YOUR-PASSWORD' -t '#' -v -C 5
```

With `#` you get everything on the broker; the two that matter are these,
with `sen66-xxxxxx` derived from the MAC (the last six digits, the same as in
the portal name `SEN66-XXXXXX`):

```
sen66-8625d4/status  online
sen66-8625d4/state   {"pm1":2.8,"pm25":3.4,...,"co2":563,"level":"good","rssi":-66}
```

- `state`: a JSON every 10 s with the nine quantities, the overall level and
  the WiFi signal.
- `status`: `online` / `offline`, with a *last will*. This is what makes HA
  mark the device unavailable if it dies, instead of leaving the last value
  frozen and pretending to be current.

Careful if you want to filter by topic instead of listening to everything:
the MQTT `+` wildcard takes **a whole level**, so `sen66-+/state` matches
nothing. Either give the full identifier, `sen66-8625d4/#`, or listen to `#`.

The `level` field is a **stable English identifier** (`good`, `fair`,
`moderate`, `poor`, `bad`) that does not change with the display language, so
automations do not break when you change it.

To see the discovery messages, if enabled:

```bash
mosquitto_sub -h localhost -u monitor -P 'YOUR-PASSWORD' -t 'homeassistant/#' -v -C 11
```

## If it does not connect

| Symptom | Usual cause |
|---|---|
| The device says it cannot connect and the broker logs nothing | Mosquitto is still localhost-only: the `listener` from step 1 is missing |
| The broker log says `Connection refused: not authorised` | Wrong username or password, or `password_file` missing |
| Connects and drops every few seconds | Two clients with the same *client id*: they kick each other off |
| HA does not create the device | Empty prefix, or the MQTT integration is not added in HA |
| Values stay frozen | Look at `status`: if it says `offline`, it is the device that went down |

To see what is happening on the broker:

```bash
journalctl -u mosquitto -n 50 --no-pager
```

## Clearing retained discovery

If you change prefix or retire the device, the config messages stay on the
broker because they are retained, and HA will keep resurrecting the ghost
device. Clear them by publishing an empty message to each topic:

```bash
for k in pm1 pm25 pm4 pm10 temperature humidity voc nox co2 noise level rssi; do
  mosquitto_pub -h localhost -u monitor -P 'YOUR-PASSWORD' -r -n \
    -t "homeassistant/sensor/sen66-xxxxxx/$k/config"
done
```
