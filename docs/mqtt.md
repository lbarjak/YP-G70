# MQTT connectivity

Native MQTT from the device, without Android APIs: a small static ARM binary
using [MQTT-C](https://github.com/LiamBindle/MQTT-C) (MIT) and a custom
non-blocking platform layer.

## Library choice

| Candidate | Files / LOC | Licence | Transport / DNS | Fit for this target |
|---|---|---|---|---|
| **MQTT-C v1.1.7** (chosen) | 2 core files, 3 443 LOC (`mqtt.c` + `mqtt.h`) | MIT | **user-supplied socket via `mqtt_pal`**; no DNS inside | non-blocking by design (`mqtt_sync` returns immediately, partial sends tracked), no dependencies, MIT |
| Eclipse Paho embedded C | 6 core files, 2 505 LOC (MQTTClient.c + MQTTPacket) | EPL-2.0 **or** EDL (dual, permissive option) | transport-agnostic too, but its Linux transport (`MQTTLinux.c`) uses `getaddrinfo` | good runner-up; synchronous `MQTTYield` model with blocking-ish reads is a worse fit for an LVGL timer |
| Eclipse Paho C (full) | 42 files, 28 429 LOC | EPL-2.0 or EDL | resolves the broker with `getaddrinfo()` (`src/Socket.c`), 7 files use pthreads | rejected: heavy, thread-based, and DNS resolution is broken on this Android image |
| libmosquitto | whole broker repo | EPL-2.0 | event loop + DNS resolution, TLS optional | rejected: too much machinery for one client |
| wolfMQTT | — | **GPL-3.0** (or commercial) | own socket layer | rejected on licence (copyleft not needed here) |

Why MQTT-C: it is the only candidate that is *designed* to be driven from a
loop that must never block, is MIT-licensed, and takes the socket from the
caller — which matters twice on this device:

1. `getaddrinfo()` does not work here (no `/etc/resolv.conf`, no NSS modules —
   measured in TASK-001), so name resolution has to stay outside the library.
2. The future application is a single-threaded LVGL superloop; a library that
   wants its own thread or its own blocking read cycle would fight it.

Pinned revision: **v1.1.7 = `102e59c14dd0e01770b357a462bd462c83de62e2`**
(fetched by `scripts/fetch_mqtt_c.sh`, not vendored).

## Build

```
make -C tests/probes mqtt         # or from the repository root: make -C tests/probes mqtt
```

The recipe compiles three files into one static binary:

```
tests/probes/mqtt_probe/mqtt_probe.c        probe: CLI, TCP, MQTT roundtrip
tests/probes/mqtt_probe/mqtt_pal_posix_nb.c non-blocking PAL (sendall/recvall)
third_party/mqtt-c/src/mqtt.c               the library
```

Flags are the project defaults: `-march=armv7-a -marm -Os -static -fno-pie
-no-pie -fno-stack-protector`, plus `-Ithird_party/mqtt-c/include`. Result:
626 128 bytes, no dynamic dependencies, runs on Linux 2.6.35.7 with the stock
Android 2.3.6 image.

## Run

```bash
adb push build/probes/mqtt_probe /data/local/tmp/mqtt_probe
adb shell chmod 755 /data/local/tmp/mqtt_probe

# TCP only (fast sanity check)
adb shell /data/local/tmp/mqtt_probe --connect-only --timeout 5

# full publish/subscribe roundtrip (QoS 0 default, QoS 1 with --qos 1)
adb shell /data/local/tmp/mqtt_probe --verbose --timeout 15
```

Defaults: broker `192.168.1.118:1883`, no credentials, client id
`ypg70-probe-<pid>-<epoch>`, topic `ypg70/test/probe-<epoch>`, payload
`ypg70 mqtt probe marker <epoch>`, **not retained**, clean session, keepalive
20 s. Exit codes: 0 OK, 2 timeout, 3 TCP connect error, 4 MQTT error, 5 usage.

Nothing outside `ypg70/test/` is ever touched, and every run uses a fresh topic
and client id, so runs cannot influence each other or any control topic.

## Dependencies and licences

| Component | Licence | Notes |
|---|---|---|
| MQTT-C v1.1.7 | MIT | fetched at a pinned commit into `third_party/mqtt-c` (gitignored) |
| probe + PAL | project sources | no third-party code copied in |
| glibc | LGPL-2.1+ | static link, as for the rest of the project |

No TLS: the broker is plain MQTT on 1883 and the probe deliberately does not
pull OpenSSL/mbedTLS into the static binary. If TLS is ever needed, wolfSSL or
mbedTLS would have to be added and pinning/licensing revisited.

## Driving it from the LVGL loop (proposal, not implemented)

`mqtt_sync()` is the whole integration surface: it pushes queued packets and
drains whatever has arrived, without blocking (`mqtt_pal_recvall()` returns 0
when the socket has nothing). The plan for the application:

```c
static void mqtt_timer_cb(lv_timer_t *t) {
    struct mqtt_ctx *c = lv_timer_get_user_data(t);
    if (mqtt_sync(&c->client) != MQTT_OK) mqtt_reconnect(c);   /* reconnect_callback */
    /* publish UI events here; failed publish => keep in the app's own queue */
}
lv_timer_create(mqtt_timer_cb, 50, &ctx);   /* 20 Hz, measured cost < 3 ms */
```

Measured cost on the device: `max_sync` between 1.4 ms and 2.9 ms per call
while a roundtrip was in flight, and ~0.1–0.2 ms idle. A 50 ms timer is
therefore comfortable.

Integration items to design later:

- **Reconnect** — `mqtt_init_reconnect()` + `mqtt_reconnect()` with backoff, and
  re-subscribe on reconnect (clean session drops subscriptions).
- **Backpressure** — `mqtt_publish()` returns `MQTT_ERROR_SEND_BUFFER_IS_FULL`;
  the app needs its own small queue and must not lose UI events.
- **Buffer sizing** — the probe uses 2 KB send/receive buffers on a 15 MB-free
  device; the app should size them to its largest payload plus one packet.
- **Keepalive** — 20 s in the probe; `mqtt_sync` sends PINGREQ itself.
- **DNS** — broker must be configured by IP, or resolution implemented as in
  `tests/probes/net_dns/` (raw DNS query to the gateway).
- **Offline behaviour** — LVGL must stay responsive when the broker disappears;
  tested only as a connect failure so far, not as mid-session loss.
