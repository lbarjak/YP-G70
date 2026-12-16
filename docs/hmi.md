# Relay HMI (native LVGL + MQTT)

A native C application for one simulated relay (`Q2`) on the Samsung YP-G70:
LVGL UI on the raw framebuffer, MQTT over Wi-Fi, no Android APIs, no root.

It is a **separate application** from the TASK-002/003 smoke test. It links the
same hardware ports (`src/fbdev_port.c`, `src/evdev_port.c`) and its own UI and
network code under `apps/hmi/`.

## Behaviour (what the screen is allowed to say)

| Situation | Screen |
|---|---|
| Broker unreachable | `OFFLINE`, state `UNKNOWN`, button disabled (`OFFLINE`) |
| Connected, no state message yet | `ONLINE`, state `UNKNOWN`, button disabled (`WAITING FOR STATE`) |
| Fresh state received | `ONLINE`, state `ON`/`OFF`, button offers the opposite (`SWITCH OFF`/`SWITCH ON`) |
| Command sent, no confirmation yet | `PENDING...`, button disabled, "waiting for confirmation" |
| Confirmation arrived | state updates, "confirmed state received" |
| Confirmation did not arrive in 3 s | pending clears, "no confirmation - state unchanged" |
| `availability` = offline | state `UNKNOWN`, controls disabled |
| No state for 30 s | state decays to `UNKNOWN` |
| Link drops | `UNKNOWN`, controls disabled, pending dropped |

Rules the implementation guarantees:

- **The shown state only ever comes from a `state` message.** A command never
  changes it (no optimistic UI, no inference).
- **Nothing is queued across a reconnect.** The command slot is cleared on every
  connect and disconnect, so a command can never be replayed.
- **Nothing is published on start-up or shutdown.** There is no automatic
  switching in either direction.
- **Controls are disabled until connected *and* a fresh state has arrived.**
- **Duplicate QoS 1 messages are idempotent** (they are applied, counted as
  duplicates, and can serve as a confirmation).

## Topics

Everything lives under one session namespace, unique per run:

```
ypg70/test/hmi/<session>/set            HMI -> relay   "true" | "false"   (QoS 1, not retained)
ypg70/test/hmi/<session>/state          relay -> HMI   "ON" | "OFF"       (QoS 1, not retained)
ypg70/test/hmi/<session>/availability   relay -> HMI   "online" | "offline" (QoS 1, not retained)
```

`<session>` defaults to `s<epoch>` for the HMI; give the simulator the session
the HMI prints. No PLC, Zigbee or control topic is ever referenced.

## Architecture

```
UI thread (LVGL superloop)                worker thread
-------------------------                 -------------
ui_timer_cb (100 ms)                      tcp_connect (non-blocking, 4 s)
  hmi_net_poll()  <- event queue  -----   mqtt_sync() every 20 ms
  hmi_model_tick()                         publish "set" on command request
  refresh labels                           on_publish() -> event queue
switch_cb                                       ^
  hmi_model_command()                            |
  hmi_net_send_command() --- command slot --->   |
```

- The UI thread **never** touches the socket. It cannot be delayed by a TCP
  connect, a send deadline or a keeper-alive.
- The network PAL is non-blocking: reads return "nothing available", a send may
  wait at most 500 ms in `poll()` inside the worker.
- The model (`hmi_model.c`) is pure logic — no LVGL, no sockets — and is unit
  tested on the host.

## Build

```bash
make hmi          # device binary: build/mqtt_hmi   (~1.1 MB static ARM)
make sim          # host simulator: build/mqtt_relay_sim
make test         # host unit tests: evdev decoder (32) + HMI model (65)
```

`make hmi` needs the pinned LVGL and MQTT-C trees; both are fetched on demand by
`scripts/fetch_lvgl.sh` and `scripts/fetch_mqtt_c.sh` (never vendored).

## Run the simulator (host)

```bash
# terminal 1: pretend to be relay Q2, initial state OFF, heartbeat every 2 s
./build/mqtt_relay_sim --session demo --state OFF --heartbeat 2 --verbose

# fault injection:
#   --silent-after 8   stop publishing state after 8 s   (pending timeout)
#   --drop-after 10    exit abruptly after 10 s         (relay crash)
#   --offline          announce availability=offline, never publish state
```

Independent of Node-RED and of the PLC: it is an ordinary MQTT client on the
existing broker.

## Run the HMI (device)

```bash
make deploy-hmi
adb shell /data/local/tmp/mqtt_hmi --session demo          # attach to the sim above
```

Useful flags: `--host`, `--port`, `--session`, `--seconds N`, `--verbose-net`
(logs every inbound publish), `--drop-link-after S` (fault injection: closes the
link once to exercise reconnect + resubscribe), `--replay TRACE` (drive the UI
from a recorded touch trace instead of the panel).

Clean exit: **EXIT** button, `Ctrl-C`, or `--seconds` expiry. Emergency stop:

```bash
make stop-hmi          # or: adb shell kill -15 <pid from /data/local/tmp/mqtt_hmi.pid>
```

### Running it without the ADB session (TASK-022)

Everything above ties the HMI to the shell that started it. For Wi-Fi-only
operation `hmi_launch` starts the same binary detached (`setsid`, stdout/stderr to
`/data/local/tmp/mqtt_hmi.log`, stdin from `/dev/null`) and confirms the startup
before returning:

```bash
make start-hmi         # make stop-hmi / make status-hmi / make log-hmi
```

Duplicate instances are refused through a kernel `flock` held by the HMI, and a
stale pid record is never turned into a signal for another process. Design,
state files, exit codes and the owner's physical validation steps:
`docs/standalone-hmi.md`.


## Tests

| Test | Where |
|---|---|
| Model: parser, transitions, pending, timeout, staleness, reconnect, duplicates | `make test` → `tests/host/test_hmi_model.c` |
| Launcher ownership: pid identity, stale/zombie/recycled/forged records | `make test` → `tests/host/test_launch_state.c` |
| Touch decoder (shared with the smoke app) | `make test` → `tests/host/test_evdev_decode.c` |
| End-to-end roundtrip, rapid taps, timeout, offline, reconnect | device + simulator, see the TASK-006 report |

The device-side runs use `--replay tests/traces/hmi_switch_tap_generated.txt` so
the tap goes through the real LVGL event path without a human. Physical tapping
still needs a human; see the report for the exact commands.

## Limitations

- One relay, one session, single-threaded UI. No configuration file; the broker
  is an argument (default `192.168.1.118:1883`).
- No TLS, no credentials (the broker has none).
- Numeric IP only: `getaddrinfo()` is broken on this image (no `/etc/resolv.conf`).
- Availability/state are not retained, so a late subscriber waits up to one
  heartbeat; the simulator repeats both every beat.
- The displayed state can be up to `HMI_STALE_S` (30 s) old before it decays to
  `UNKNOWN`; the heartbeat is 2 s in the reference run.
- No command history, no logging to disk, no persistence.

## Configuration (TASK-017)

Wiring is data now, not code: broker, port, which outputs exist, their labels and
their exact topics come from a validated runtime file, and the HMI refuses to start
without one. Format, validation rules and the deployment procedure:
`docs/hmi-config.md`. Shipped example: `config/hmi.conf.example` (Q2 enabled on the
demo topics, the other fifteen disabled).

## Sixteen outputs (TASK-016)

The screen is a 4x4 grid of `Q1`..`Q16`, each cell a `relay_button` in its compact
font set, inside the 480x762 viewport (cells 116x116, gap 4, from y=62).

**One contract, fifteen placeholders that are not placeholders.** Only Q2 is wired
to the existing `set` / `state` / `availability` topics. Q1 and Q3-Q16 have *no
topic at all* and are structurally unable to change: `apps/hmi/hmi_outputs.c` gives
each output its own `hmi_model`, and every routed update passes through one gate:

```c
if (!valid(o, idx) || !o->wired[idx]) { o->rejected_routing++; return 0; }
```

So an unwired output cannot receive a state, cannot go online, and cannot accept a
command - no matter what the UI shows - and an attempt is counted rather than
ignored (`refused` in the footer; it stays 0 unless something is misrouted).

**The session name is the routing key.** The demo flow is bound to the session
`demo`; the HMI run with `--session demo` shows Q2's real state, any other session
receives nothing and every cell stays `UNKNOWN` and refuses taps. That is the safe
default, not a failure.

Owner commands and expected behaviour: `reports/TASK-016_multi_relay_hmi.md` §9.

## The relay button (TASK-015)

One button per output: the name (`Q2`) and the confirmed state, in **words as
well as colour**, because a colour alone is not a state.

| View | Colour | Meaning |
|---|---|---|
| `ON` | green `0x2E7D32` | the relay itself said ON, on this connection, recently |
| `OFF` | red `0xC62828` | the relay itself said OFF |
| `WAIT` | amber `0xF9A825` | a command is in flight; the relay has **not** confirmed anything yet |
| `UNKNOWN` | gray `0x546E7A` | no feedback yet, stale feedback, link down, or no confirmed value |

Plus a small `TIMEOUT` note when the previous command expired without a
confirmation. The state word is never changed by a tap: a tap can only produce
`WAIT` (and then whatever the relay answers).

**When a tap is accepted** (`apps/hmi/relay_view.c`, `relay_view_compute()`):
link up, a fresh state since this connect, nothing pending, feedback not stale,
and a confirmed value. Everything else refuses the tap, dims the button, and puts
the reason on the hint line (`offline - command refused`, `feedback is stale -
command refused`, `command in flight`, `no confirmation yet - command refused`).

The gate is computed in exactly one function and used both to paint the button and
to re-check inside the click handler, so the two can never disagree. It mirrors
`hmi_model_controls_enabled()`: the view is never looser than the model, and is
stricter only where the model cannot reach (a fresh state with no confirmed
value).

**Sixteen outputs later** means sixteen `struct relay_button` instances: the
component takes a name, a size and a click callback, and carries no Q2 knowledge.
`relay_view.c` is the same for every output; only the topic suffix and the model
instance differ.

### Looking at it without the device

```bash
make preview     # builds LVGL for the host and renders 5 frames (480x762 BGRA)
tools/raw_to_png.py build/preview_off.raw build/preview_off.png --height 762
```

This is how the component's appearance is verified when the device run is gated:
the PNGs come from the real widget code and the real fonts, not from a mock-up.

