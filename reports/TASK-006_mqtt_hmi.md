# TASK-006 – Native LVGL MQTT Simulated Relay HMI

- **Task ID:** TASK-006
- **Role:** Hermes Agent (implementation, testing, documentation)
- **Supervisor:** ChatGPT (architecture, review)
- **Date:** 2026-12-15 (CET)
- **Device:** Samsung YP-G70, Android 2.3.6, Linux 2.6.35.7, Wi-Fi `eth0` 192.168.1.189
- **Broker:** existing, `192.168.1.118:1883`, no credentials (unchanged)
- **Repository:** https://github.com/lbarjak/YP-G70
- **Branch:** `feature/mqtt-hmi` (from `feature/mqtt-probe`, not merged)
- **Report commit:** `5ceb3c1` (the commit that introduced this report; the
  follow-up commit only replaces this placeholder with the identifier)

## 1. Objective

Build a **separate** native LVGL application for one simulated relay `Q2`: show
the confirmed state, offer one large switch control, and never claim anything
the relay has not said. Ship a host-side simulator that plays the relay, and
prove the whole loop — including the failure modes — without touching the
broker, Node-RED, the PLC, the Wi-Fi or the existing smoke test.

## 2. What was built

| Path | Content |
|---|---|
| `apps/hmi/main.c` | LVGL UI, superloop, CLI, clean shutdown, replay support |
| `apps/hmi/hmi_model.c/.h` | pure state machine + payload parsing (no LVGL, no sockets) |
| `apps/hmi/hmi_net.c/.h` | worker thread, TCP + MQTT-C, event/command queues, reconnect |
| `apps/hmi/hmi_pal.c` | non-blocking MQTT PAL for the worker (500 ms send deadline) |
| `tools/mqtt_relay_sim.c` | host-side relay simulator with fault injection |
| `tests/host/test_hmi_model.c` | 65-assertion unit test of the model |
| `tests/traces/hmi_switch_tap_generated.txt` | synthesized tap on the SWITCH button (with `@sleep 6000`) |
| `src/evdev_replay.c` | added `@sleep <ms>` recording gaps (shared by smoke app and HMI) |
| `Makefile` | `hmi`, `sim`, `deploy-hmi`, `run-hmi`, `stop-hmi`, `test-hmi` |
| `docs/hmi.md` | architecture, topics, build/run, human test procedure |

Existing smoke test, probes and application sources are untouched apart from the
one additive replay feature (see §6). Sizes: HMI **1 119 372 B** static ARM,
simulator 40 696 B host binary.

## 3. Architecture

Single-threaded LVGL UI + one network worker, connected by two small locked
queues:

- **UI thread**: LVGL superloop, 100 ms `ui_timer_cb` that drains net events,
  ticks the model and refreshes labels; the SWITCH callback only calls
  `hmi_model_command()` + `hmi_net_send_command()`.
- **Worker thread**: owns socket and `struct mqtt_client`; non-blocking TCP
  connect with a 4 s poll; `mqtt_sync()` every 20 ms; publishes at most one
  command; pushes inbound `state`/`availability` into the event queue.
- **PAL**: reads never block (`EAGAIN` → “nothing available”), a write may wait
  at most 500 ms in `poll()` before failing that packet.

Consequences: the GUI cannot be stalled by connect, send or keep-alive work —
which is what the task demanded instead of blocking network operations.

Reconnect: backoff 1, 2, 4, 8, 16, 32 s; on every successful connect the worker
**re-subscribes** to `state` and `availability` (clean session forgets them) and
**clears the command slot**, so nothing is replayed.

## 4. Requirements → implementation

| Requirement | Where / how |
|---|---|
| Separate native LVGL HMI for Q2 | `apps/hmi/`, own binary; smoke test untouched |
| Pinned MQTT-C, existing display/touch ports | `scripts/fetch_mqtt_c.sh` (v1.1.7), `src/fbdev_port.c`, `src/evdev_port.c` |
| English UI: status, UNKNOWN/OFF/ON, large SWITCH, pending, EXIT | `build_ui()`, `refresh_ui()` |
| Broker configurable locally | `--host`, `--port`, `--session`, `--client-id` |
| Only `…/<session>/{set,state,availability}` | `TOPIC_PREFIX "ypg70/test/hmi/%s"` |
| Unique session and client id | default `s<epoch>` / `ypg70-hmi-<pid>-<epoch>` |
| Non-retained commands | `MQTT_PUBLISH_QOS_1` only, never `MQTT_PUBLISH_RETAIN` |
| Host simulator, reproducible command, independent of Node-RED | `tools/mqtt_relay_sim.c` |
| Simulator acknowledges `true`/`false` with the actual state | command → simulated relay → publish resulting state |
| Initial/current state on query or heartbeat | initial publish + 2 s heartbeat (+ on every command) |
| Never infer state from the command | model changes state only in `hmi_model_on_state()` |
| Controls disabled until connected + fresh state | `hmi_model_controls_enabled()` |
| Timeout pending; stale/offline → UNKNOWN | `hmi_model_tick()`, `hmi_model_on_availability()` |
| No queued/replayed commands on reconnect | command slot cleared in `open_link()` and `link_down` |
| No automatic switching on start or exit | no publish path outside a user command |
| Duplicate QoS 1 commands idempotent | model counts duplicates; simulator re-publishes the same state |
| UI responsive, no blocking network in GUI | worker thread + non-blocking PAL |
| Reconnect backoff and resubscribe | worker loop, `open_link()` |
| Fault tests without touching broker/Wi-Fi | `--silent-after`, `--drop-after`, `--offline`, `--drop-link-after`, wrong port |
| Test parser, transitions, rapid taps, timeout, reconnect, clean exit | §5 |
| No root/packages/display/power/broker changes; deploy only to `/data/local/tmp` | honoured |

## 5. Test results

### 5.1 Host unit tests — **VERIFIED**

`make test`:

```
PASSED (32 checks, 0 failures)     # evdev decoder (unchanged, shared)
PASSED (65 checks, 0 failures)     # HMI model
```

The model suite covers: initial UNKNOWN and disabled controls; link-up alone
does not enable; fresh state enables; command does not change the shown state;
confirmation via a state message; pending timeout keeps the last confirmed state
and raises the hint; duplicate/redelivered state idempotent; payload variants
(`ON`, `on`, `"ON"`, `true`, `1`, `0`, padded, quoted) and malformed payloads
rejected without side effects; availability offline → UNKNOWN; online alone does
not invent a state; staleness after 30 s; disconnect/reconnect starts at UNKNOWN
with no replay; refused commands counted, not queued.

### 5.2 Device runs against the simulator — **VERIFIED**

All device runs below used different sessions; the simulator ran on the host and
the HMI on the device, both talking to the existing broker.

**(a) Happy path — state, command, confirmation**

```
hmi: LINK_UP
net: rx topic=ypg70/test/hmi/t3/state payload=OFF
hmi: STATE "OFF"                       <- controls enable
replay: frame 1 press at (240,350)     <- synthesized tap on SWITCH
hmi: command true queued
net: rx topic=ypg70/test/hmi/t3/state payload=ON
hmi: STATE "ON"                        <- confirmation, pending cleared
hmi: stopping, link=ONLINE state=ON tx=1 timeouts=0
```

Framebuffer read-back of that state: `Q2 Relay - Simulated`, `ONLINE
192.168.1.118:1883`, green **ON** panel, red **SWITCH OFF** button, “confirmed
state received”, footer `session t3 rx 2 dup 7 tx 1 timeouts 0`.

**(b) Rapid taps — second tap ignored while pending**

Two taps 16 ms apart in the replay trace:

```
hmi: STATE "OFF"
replay: frame 1 press at (240,350)
replay: frame 2 release at (240,350)
hmi: command true queued              <- first tap accepted
replay: frame 3 press at (240,350)    <- second tap: no command line
replay: frame 4 release at (240,350)
hmi: stopping, link=ONLINE state=OFF tx=1 timeouts=1
```

**(c) Pending timeout — no confirmation**

Same run, with the simulator going silent after 8 s: the command is never
confirmed, `timeouts=1`, and the state stays the last confirmed value (`OFF`),
never the requested value.

**(d) Availability offline**

```
hmi: LINK_UP
hmi: AVAILABILITY "offline"     (repeated)
hmi: stopping, link=ONLINE state=UNKNOWN tx=0 timeouts=0
```

The link is up but the relay is absent → UNKNOWN, controls disabled. Framebuffer
read-back: red `OFFLINE …`, amber **UNKNOWN** panel, grey disabled button
labelled `OFFLINE`, “controls disabled”.

**(e) Forced link loss, reconnect, resubscribe**

```
hmi: LINK_UP
hmi: STATE "OFF"  (x4)
hmi: note: fault injection: link closed
hmi: LINK_DOWN
hmi: LINK_UP
hmi: STATE "OFF"  (resumed, 11 further messages)
```

Reconnect happened within the 1 s backoff and the subscription was restored —
without it no further states would have arrived.

**(f) Broker unreachable — UI stays alive**

```
hmi: note: broker unreachable, retrying   (x4 in 9 s: backoff 1+2+4 s)
hmi: stopping, link=OFFLINE state=UNKNOWN tx=0 timeouts=0
hmi: clean exit
```

**(g) No publishing on start or exit**

The simulator logs the commands it receives. In the reconnect run it reports
`commands_rx=0 states_tx=66`, i.e. the HMI published nothing at start-up, during
the reconnect or on exit. Commands appear only in runs that contain a tap.

### 5.3 Bugs found while testing (and fixed)

1. **Topic prefix omitted.** The first build built topics as `<session>/set`
   instead of `ypg70/test/hmi/<session>/set`, i.e. outside the reserved
   namespace. Caught by the end-to-end run (no state arrived) and fixed by
   putting the prefix into the format string. This is exactly the class of
   mistake the "only these topics" rule is meant to prevent, so the constant is
   now a single `TOPIC_PREFIX` used by all three.
2. **Simulator self-deadlock.** `mqtt_publish()` was called from inside the
   publish callback; MQTT-C holds a non-recursive mutex across the callback, so
   the simulator froze the first time it received a command. Fixed by setting a
   flag in the callback and publishing from the main loop.

Both were found by running the system, not by reading it.

### 5.4 Physical / human validation — **HUMAN VALIDATION REQUIRED**

| # | What | Status |
|---|---|---|
| 1 | UI visible and legible on the panel | HUMAN VALIDATION REQUIRED (framebuffer read-back verified, panel not observed) |
| 2 | Physical tap on SWITCH changes the relay (with the simulator running) | HUMAN VALIDATION REQUIRED |
| 3 | Button disabled state is visually clear on the panel | HUMAN VALIDATION REQUIRED |
| 4 | EXIT via touch leaves the app cleanly | HUMAN VALIDATION REQUIRED (the code path is exercised by the replay trace only at the SWITCH coordinates) |

The logic behind 1–4 is verified (§5.2); the finger is not.

## 6. Changes to shared code

One additive change: `src/evdev_replay.c` understands `@sleep <ms>` lines, so a
recorded or synthesized touch trace can contain gaps (“tap, wait 6 s, tap”)
without blocking the replay caller. The smoke application uses the same replay
module and is unaffected (its trace has no directive); its 32-check host test
still passes.

## 7. Error handling and edge cases

- TCP connect bounded (4 s), whole run bounded by `--seconds` when given.
- `mqtt_publish` failure (e.g. send buffer full) is reported as an event and the
  command is **dropped**, not retried — the model has already moved to pending,
  which then times out. No silent replay.
- Malformed `state` payloads are ignored and logged; they do not change the
  screen or the freshness flag.
- A `state` message with the same value as the shown one is applied
  idempotently, counted as a duplicate, and can serve as the confirmation.
- Worker → UI queue is bounded (32 events); if the UI were ever to fall behind,
  events are dropped rather than growing memory.

## 8. Limitations

- One relay, one session per process; no config file (CLI only).
- No TLS, no credentials — the broker has none; adding either is a separate task.
- Numeric broker address only (`getaddrinfo()` is unusable on this image).
- State and availability are not retained, so a late subscriber waits up to one
  heartbeat (2 s in the reference run).
- The shown state can be up to 30 s old before it decays to UNKNOWN; nothing in
  the UI shows the age of the last state message.
- The worker prints to stdout from its own thread; that is fine for a probe-like
  application but would need a log sink if this became a product.
- Mid-session Wi-Fi loss was not exercised (it would disturb the network for the
  whole household); the reconnect path was tested with an injected link drop.

## 9. How to run it (exact commands)

```bash
# 1. build everything
cd ~/YP-G70 && make hmi && make sim

# 2. host: play relay Q2 (keep this terminal open)
./build/mqtt_relay_sim --session demo --state OFF --heartbeat 2 --verbose

# 3. device: start the HMI against that session
make deploy-hmi
adb shell /data/local/tmp/mqtt_hmi --session demo

# 4. on the device: tap SWITCH ON -> the simulator applies it and publishes ON,
#    the screen must change from OFF/UNKNOWN to ON and the button to SWITCH OFF.
#    Tap EXIT to stop.

# emergency stop
make stop-hmi
```

Fault variants for the human test:

```bash
# pending timeout: the simulator stops confirming after 8 s
./build/mqtt_relay_sim --session demo --state OFF --heartbeat 2 --silent-after 8
# offline relay
./build/mqtt_relay_sim --session demo --offline --heartbeat 1
# abrupt relay crash
./build/mqtt_relay_sim --session demo --state ON --heartbeat 2 --drop-after 10
```

## 10. Files created or modified

Created: `apps/hmi/{main.c,hmi_model.c,hmi_model.h,hmi_net.c,hmi_net.h,hmi_pal.c}`,
`tools/mqtt_relay_sim.c`, `tests/host/test_hmi_model.c`,
`tests/traces/hmi_switch_tap_generated.txt`, `docs/hmi.md`, this report.

Modified: `Makefile` (HMI + simulator targets, `test-hmi` folded into `test`),
`src/evdev_replay.c/.h` and `src/evdev_port.c` (`@sleep` replay gaps),
`tests/README.md`, `README.md`.

Unchanged: `src/main.c` and the smoke-test UI, `config/lv_conf.h`, all probes,
LVGL and MQTT-C pins.

## 11. Conclusions

1. The relay HMI works end to end on the device: confirmed state arrives, a tap
   publishes a command, the simulator applies it, the resulting state comes back
   and the screen follows it — with the state provenance rule intact (the screen
   never moved on its own).
2. Every behaviour the task specified in the negative direction is implemented
   and demonstrated: disabled until fresh, pending with timeout, UNKNOWN on
   offline/stale, no replay across reconnect, no publish at start or exit,
   idempotent duplicates, bounded network work in a worker thread.
3. Fault injection stayed inside the project: an injected link drop, a silent
   relay, an offline relay and a wrong port covered the failure paths without
   touching the broker, the Wi-Fi or Node-RED.
4. Two defects were caught only by running the system (topic namespace,
   simulator deadlock); both are fixed and their causes are now documented in
   the code where they can recur.

## 12. Proposed next steps

1. **Human validation** of §5.4 with the commands in §9.
2. **Multiple relays:** the model is already per-relay; making it a table of N
   relays (one worker, N subscriptions) is the natural growth path.
3. **State age in the UI:** show the age of the last state message (the data is
   already tracked in `last_state_at`).
4. **Config file** for broker/session/relay list, so the device does not need
   long command lines.
5. **Retained availability / LWT** if the broker is ever dedicated to this
   project; today nothing is retained on purpose.

---

*Prepared by Hermes Agent. No root, no packages, no broker/Node-RED/PLC/Wi-Fi
changes, no display ownership or power changes; everything deployed only to
`/data/local/tmp`. Physical panel and touch behaviour remain HUMAN VALIDATION
REQUIRED.*
