# TASK-005 – Native MQTT Connectivity

- **Task ID:** TASK-005
- **Role:** Hermes Agent (implementation, testing, documentation)
- **Supervisor:** ChatGPT (architecture, review)
- **Date:** 2026-12-15 (CET)
- **Device:** Samsung YP-G70, Android 2.3.6, Linux 2.6.35.7 (Wi-Fi `eth0` = 192.168.1.189)
- **Broker:** existing, `192.168.1.118:1883`, assumed plain MQTT, no credentials
- **Repository:** https://github.com/lbarjak/YP-G70
- **Branch:** `feature/mqtt-probe` (from `feature/display-investigation`, not merged)
- **Report commit:** `79912ee` (the commit that introduced this report; the
  follow-up commit only replaces this placeholder with the identifier)

## 1. Objective

Prove that the device can speak MQTT from native C, choose and pin a small
maintained C MQTT library suitable for a static ARMv7/glibc build on Linux
2.6.35.7, and leave the application untouched. Confirm connectivity, run a
subscribe/publish roundtrip on an isolated topic with a unique client id, verify
cleanup, and document the integration path.

Constraints honoured: broker, Wi-Fi configuration, Node-RED and PLC untouched;
no root; no system changes; no packages installed; nothing published outside
`ypg70/test/`; nothing retained; every run bounded by a timeout; deployment only
under `/data/local/tmp`.

## 2. Environment facts relevant to the work

| Item | Value |
|---|---|
| Device address | `192.168.1.189` (`eth0`, up) |
| Route / DNS | `192.168.1.0/24` via `192.168.1.1` (`eth0`), DNS1 `192.168.1.1` |
| Cross toolchain | `arm-linux-gnueabi-gcc` 15.2.0, static glibc 2.43 |
| `getaddrinfo()` | **unusable** on this image (no `/etc/resolv.conf`, no NSS modules — TASK-001); the probe therefore takes a **numeric address** and does no DNS |
| Broker reachability | verified from the host (`192.168.1.118:1883` accepts TCP) and from the device |

## 3. Library comparison and decision

| Candidate | Size | Licence | Transport / DNS | Verdict |
|---|---|---|---|---|
| **MQTT-C v1.1.7** (chosen) | 2 core files, 3 443 LOC | **MIT** | caller supplies the socket through `mqtt_pal`; **no DNS inside** | non-blocking by design, zero dependencies, smallest licence risk |
| Eclipse Paho embedded C | 6 core files, 2 505 LOC | EPL-2.0 **or** EDL (dual) | transport-agnostic; its Linux transport uses `getaddrinfo` | viable runner-up; `MQTTYield`/blocking-read model fits a GUI timer worse |
| Eclipse Paho C (full) | 42 files, 28 429 LOC | EPL-2.0 or EDL | `getaddrinfo()` in `src/Socket.c`, pthreads in 7 files | rejected: heavy, thread-based, DNS unusable here |
| libmosquitto | whole broker project | EPL-2.0 | event loop, DNS, TLS | rejected: far too much machinery for one client |
| wolfMQTT | — | **GPL-3.0** or commercial | own socket layer | rejected on licence |

Decision: **MQTT-C v1.1.7**, pinned to commit
`102e59c14dd0e01770b357a462bd462c83de62e2` (the tag target *and* the current
master head), fetched by `scripts/fetch_mqtt_c.sh` with the same
`--filter=blob:none` + commit-by-SHA pattern as the LVGL pin. Nothing is
vendored; `third_party/mqtt-c` is gitignored.

Decisive reasons, in order:

1. **No hidden I/O policy.** The library never resolves, connects or reads on its
   own — the platform layer does, so the same code path can be driven from an
   LVGL timer without blocking (measured: `mqtt_sync` max 2.9 ms).
2. **DNS is broken on this image**, so a library that insists on
   `getaddrinfo()` (Paho full C) would need patching before its first byte.
3. **MIT**, no dual-licence reasoning needed for a project that has not declared
   a licence of its own.
4. Small: 3 443 LOC against 28 429 for Paho full C.

## 4. What was built

| Path | Purpose |
|---|---|
| `tests/probes/mqtt_probe/mqtt_probe.c` | CLI, TCP connect with bound, MQTT roundtrip, timings, exit codes |
| `tests/probes/mqtt_probe/mqtt_pal_posix_nb.c` | non-blocking PAL: `sendall` bounded by a deadline, `recvall` returns 0 on `EAGAIN` |
| `tests/probes/Makefile` | `make mqtt` target: fetch pin, compile probe + PAL + `mqtt.c` |
| `scripts/fetch_mqtt_c.sh` | reproducible fetch of the pinned MQTT-C commit |
| `docs/mqtt.md` | library rationale, build/run, licences, LVGL integration proposal |

Application sources were **not** modified; this is a standalone probe.

Build:

```
make -C tests/probes mqtt
arm-linux-gnueabi-gcc -march=armv7-a -marm -Os -Wall -static -fno-pie -no-pie \
    -fno-stack-protector -I../../third_party/mqtt-c/include -o ../../build/probes/mqtt_probe \
    mqtt_probe/mqtt_probe.c mqtt_probe/mqtt_pal_posix_nb.c ../../third_party/mqtt-c/src/mqtt.c
```

Result: **626 128 bytes**, static, no dynamic dependencies, no warnings.

## 5. Safety properties of the probe

- **Client id**: `ypg70-probe-<pid>-<epoch>` — unique per run, never reused.
- **Topic**: `ypg70/test/probe-<epoch>` — unique per run, inside `ypg70/test/`,
  which the task reserves for this purpose. No PLC, Zigbee or control topic is
  ever referenced; there is no code path that builds a topic from anything but
  the default or an explicit `--topic` argument.
- **Payload**: `ypg70 mqtt probe marker <epoch>` — harmless, ~34 bytes.
- **Retain: never set** (`MQTT_PUBLISH_QOS_0/1` without `MQTT_PUBLISH_RETAIN`).
- **Bounded**: TCP connect ≤ 5 s (and ≤ the overall deadline), whole run ≤
  `--timeout` (default 15 s), each `sendall` ≤ 2 s, disconnect flush fixed at
  ~200 ms. No unbounded wait exists in the probe.
- **Clean session**, no will, no username/password.
- **Cleanup**: `mqtt_disconnect()` then a bounded flush, then `close(fd)`; the
  process exits, no thread, no state file, nothing persisted on the device.

## 6. Test results

### 6.1 Host run (control, same code, same broker)

Run from the development host to separate "the probe is wrong" from
"the network is wrong":

```
tcp: connected in 51.6 ms
mqtt: session pumped for 2003.2 ms, no error (clean session, keepalive 20s)
mqtt: SUBSCRIBE+PUBLISH queued in 0.0 ms (34 B payload)
  <- PUBLISH topic=ypg70/test/probe-1797361314 payload="ypg70 mqtt probe marker 1797361314" (34 B)
mqtt: roundtrip OK (topic match, payload match) in 61.1 ms
loop: iterations=4 max_sync=0.17 ms (non-blocking call budget)
mqtt_probe: RESULT OK
```

### 6.2 Device runs (the actual deliverable) — **VERIFIED**

| Run | Result |
|---|---|
| `--connect-only` | `tcp: connected in 117.6 ms` (further runs: 39.1 ms, 44.6 ms) |
| QoS 0 roundtrip | `roundtrip OK (topic match, payload match) in 63.7 ms` — second run 103.6 ms |
| QoS 1 roundtrip | `roundtrip OK ... in 67.6 ms` — second run 23.5 ms |
| Non-blocking budget | `max_sync` 1.38–2.91 ms per call, 2–6 iterations per roundtrip |
| Cleanup | `disconnect flushed, error=MQTT_OK`, process exits, no leftover process |
| Exit code | `rc=0` for every successful run |

Verbatim from the device (QoS 0):

```
tcp: connected in 39.1 ms
mqtt: session pumped for 2003.4 ms, no error (clean session, keepalive 20s)
mqtt: SUBSCRIBE+PUBLISH queued in 0.1 ms (34 B payload)
mqtt: received topic=ypg70/test/probe-1797361555 payload="ypg70 mqtt probe marker 1797361555"
mqtt: roundtrip OK (topic match, payload match) in 103.6 ms
loop: iterations=6 max_sync=1.38 ms (non-blocking call budget)
mqtt: disconnect flushed, error=MQTT_OK
mqtt_probe: RESULT OK
```

So the message travelled device → broker → device inside 24–104 ms, with the
topic and the payload byte-identical to what was published.

### 6.3 Negative tests (proving the probe can fail)

| Case | Observed |
|---|---|
| Closed port `192.168.1.118:1884` | `connect refused: errno=111 (Connection refused)`, exit code **3**, immediate |
| Unroutable `10.255.255.1:1883` | `connect to 10.255.255.1:1883 timed out after 5000 ms`, exit code **3**, ~5 s |

The probe therefore distinguishes success from failure instead of reporting
optimistically.

### 6.4 Not tested / limitations

- **TLS** not tested and not built in (plain 1883 only). Adding TLS would mean
  pinning wolfSSL/mbedTLS and revisiting licences.
- **Broker-side confirmation** is not available to the agent: the broker was not
  inspected or modified, so "the broker received DISCONNECT" rests on the client
  side (`mqtt_disconnect()` accepted, flush completed without error) plus the
  fact that no socket or process is left behind. A retained-message or
  broker-log check would be a supervisor-side verification, not something this
  task may perform.
- **Mid-session loss** (broker restart, Wi-Fi drop) was not exercised: it would
  require disturbing the broker or the Wi-Fi, both out of scope.
- **QoS 2** is not exposed by the probe (only 0 and 1), and QoS 2 is not needed
  for this project.
- **DNS** is deliberately not implemented: the probe takes an IPv4 literal, so a
  deployment that needs a hostname must add the resolver (prototype exists in
  `tests/probes/net_dns/`).
- Timings are single-run measurements on a shared home network, not benchmarks.

## 7. Files created

`tests/probes/mqtt_probe/mqtt_probe.c`,
`tests/probes/mqtt_probe/mqtt_pal_posix_nb.c`,
`scripts/fetch_mqtt_c.sh`, `docs/mqtt.md`, this report.
Modified: `tests/probes/Makefile` (new `mqtt` target), `tests/README.md` (probe
list). Unchanged: all application sources, LVGL pin, existing probes.

## 8. Conclusions

1. **Native MQTT works on this device**: a 626 kB static ARM binary, no root, no
   Android API, completed a subscribe/publish roundtrip against the existing
   broker in 24–104 ms, QoS 0 and QoS 1, with a unique client id and an isolated
   non-retained topic.
2. **MQTT-C v1.1.7 (MIT) is the right library here**: no DNS dependency (which
   this image cannot provide), no threads, a socket the application owns, and a
   `mqtt_sync()` call that costs 1.4–2.9 ms — small enough for an LVGL timer at
   20 Hz.
3. The probe fails loudly and quickly when it should (refused in milliseconds,
   unroutable in 5 s), so future regressions will not look like slow successes.
4. What remains unproven is exactly what this task could not touch: TLS,
   reconnect after mid-session loss, and broker-side confirmation.

## 9. Proposed next steps

1. **Integration design (TASK-006 candidate):** an MQTT service inside the LVGL
   application — `lv_timer` at 50 ms driving `mqtt_sync()`, reconnect with
   backoff via `mqtt_init_reconnect()` + re-subscribe, an application-side queue
   for `MQTT_ERROR_SEND_BUFFER_IS_FULL`, and a status indicator on the UI
   (`docs/mqtt.md` has the skeleton).
2. **Reconnect/fault-injection test** (needs approval): point the probe at a
   *second*, temporary broker on the host to restart it mid-session and measure
   recovery — without touching the existing broker.
3. **Hostname support:** reuse the raw DNS client from `tests/probes/net_dns/`
   so the broker can be configured by name rather than IP.
4. **TLS decision:** only if the production broker ever requires it; evaluate
   mbedTLS (Apache-2.0) versus wolfSSL (GPLv3/commercial) at that point.

---

*Prepared by Hermes Agent. Broker, Wi-Fi, Node-RED and PLC untouched; no root, no
system changes, no packages installed; only `ypg70/test/` topics used, never
retained, all runs bounded.*
