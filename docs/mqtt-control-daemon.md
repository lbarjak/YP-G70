# MQTT control daemon (`hmi_ctld`, TASK-024)

A small native daemon that lets the owner **start, stop and query the relay HMI over
Wi-Fi MQTT** instead of walking to the PC. It supervises the existing
`hmi_launch`; it is not a shell and cannot run anything else.

```
MQTT broker <-- outbound TCP 1883 -- hmi_ctld (uid 2000) -- exec --> hmi_launch start|stop|status
                                                                       |
                                                                  mqtt_hmi (LVGL UI)
```

It opens **no listening socket**: as measured in the report, its only socket is the
outbound connection to the broker.

## Topics

| Topic | Direction | Payload |
|---|---|---|
| `ypg70/hmi/set` | in | exactly `start`, `stop` or `status` |
| `ypg70/hmi/state` | out (retained) | see the state grammar below |
| `ypg70/availability` | out (retained, plus LWT) | `online` / `offline` |

The prefix is `ypg70` by default and can be changed only on the daemon's own command
line (`--prefix`), never by a message. Tests use `--prefix ypg70/test/t024`, which
gives `ypg70/test/t024/hmi/set`, `…/hmi/state`, `ypg70/test/t024/availability`.

These are **separate from the relay topics** (`ypg70/test/hmi/<session>/set|state|
availability`): the daemon never publishes or subscribes there, and the HMI's own
relay traffic is unaffected.

## Commands are an allow-list, not a parser

- The payload must be **exactly** `start`, `stop` or `status`: byte-for-byte, lower
  case, no trailing newline, no whitespace, no aliases.
- Everything else is **refused** and reported on the state topic as
  `error=bad-command`, `error=too-long` (> 32 bytes), `error=empty` (logged only —
  an empty publish is how MQTT deletes a retained message) or
  `error=rate-limited`.
- A **retained** command is refused with `error=retained-command` and the retained
  copy is **cleared**, so it cannot be replayed again on the next reconnect. (MQTT
  protocol note: a retained publish delivered *live* to an already-connected client
  arrives with `retain=0` and is indistinguishable from a normal one. The flag only
  appears on the replay path — which is exactly the path that would repeat a command
  behind the operator's back, so that is the path the check covers.)
- Commands are **idempotent**: `start` while running reports the running pid without
  starting a second instance; `stop` while stopped is a no-op.
- **Nothing is stored or replayed.** A command is executed now or refused; there is
  no queue, and a reconnect never starts anything by itself.
- **Bounded**: one command at a time, each launcher call has a timeout (20 s start,
  15 s stop, 3 s status), and commands are rate-limited to one per 0.5 s.

## State grammar

```
state=running pid=1234 uptime_s=42
state=stopped
state=stale
state=unknown
state=running pid=1234 uptime_s=42 error=bad-command
```

- The state always comes from `hmi_launch status`, i.e. from the lock and the
  `/proc` identity check — never from "I just asked it to start".
- `stale` means the process is gone but a record was left (a crash or a `kill -9`).
- `error=<reason>` is appended to whatever the real state is; it never replaces it.
- The state is **retained** and republished every 15 s (heartbeat), so a late
  subscriber sees the current state immediately and can tell a quiet daemon from a
  dead one.

## Availability and last will

- `online` is published (retained, QoS 1) on every successful connect.
- The broker's **last will** is `offline` (retained, QoS 1): a crash, a `kill -9` or
  a power cut leaves `offline` on the broker within the keep-alive window (30 s).
- A graceful `SIGTERM` publishes `offline` itself and then disconnects.

## Host commands

```bash
make ctld                                    # build build/hmi_ctld (static ARM)
make start-ctld                              # start detached, prefix ypg70
make start-ctld CTLD_ARGS="--prefix ypg70/test/t024"
make status-ctld                             # daemon RUNNING/STOPPED/STALE
make log-ctld                                # last 30 log lines
make stop-ctld                               # identity-checked SIGTERM
make fix-perms                               # chmod 600 the config/log/state files
```

`start-ctld` runs the daemon through `hmi_launch`, so it inherits the TASK-022
detachment (`setsid`, redirected stdio), the duplicate lock, the ready file and the
identity-checked stop. A second start is refused:

```
hmi_launch: already running pid=14926 (/data/local/tmp/hmi_ctld)
hmi_launch: refusing to start a second instance
start-ctld: launcher exit 2
```

## Talking to it

With the `mosquitto` clients (any machine on the same LAN):

```bash
# state and availability are retained: a fresh subscription shows the current values
mosquitto_sub -h 192.168.1.118 -t 'ypg70/hmi/state' -t 'ypg70/availability' -v

# commands (never retained: a retained command is refused by design)
mosquitto_pub -h 192.168.1.118 -t 'ypg70/hmi/set' -m 'start'
mosquitto_pub -h 192.168.1.118 -t 'ypg70/hmi/set' -m 'stop'
mosquitto_pub -h 192.168.1.118 -t 'ypg70/hmi/set' -m 'status'

# a retained command is refused and cleared - do not use:
mosquitto_pub -h 192.168.1.118 -t 'ypg70/hmi/set' -m 'start' -r
```

On a host without mosquitto clients (this development host), the repository ships an
equivalent:

```bash
make mqtt-cli
./build/mqtt_cli pub --topic 'ypg70/hmi/set' --payload 'start'
./build/mqtt_cli sub --topic 'ypg70/hmi/state' --seconds 5
```

### Node-RED example

Two `mqtt in` nodes and one `mqtt out` node, no dashboard required:

```
[mqtt in] topic ypg70/hmi/state  (QoS 1, output: parsed JSON no)
[mqtt in] topic ypg70/availability

[function] "route"   ->  msg.payload = "state=" + ...
                         (or simply display msg.payload in a debug node)

[ui_button start] -> [change: set msg.payload = "start"; msg.topic = "ypg70/hmi/set"]
                  -> [mqtt out] broker, QoS 1, retain OFF
```

Rules for a Node-RED flow:

1. `retain` **off** on the `mqtt out` node feeding `ypg70/hmi/set`. Retained commands
   are refused (and cleared), by design.
2. Subscribe to `ypg70/hmi/state` with QoS 1 and render `state=` as the truth; do not
   assume a command succeeded — wait for `state=running`/`state=stopped`.
3. Use `ypg70/availability` to grey out the buttons when the daemon is not there.
4. A simple split of the state payload:

```javascript
// function node after "mqtt in ypg70/hmi/state"
const kv = {};
msg.payload.split(' ').forEach(p => { const i = p.indexOf('='); if (i > 0) kv[p.slice(0, i)] = p.slice(i + 1); });
msg.state = kv.state;                 // running | stopped | stale | unknown
msg.pid = kv.pid ? Number(kv.pid) : 0;
msg.error = kv.error || null;         // bad-command, retained-command, ...
msg.payload = kv.state === 'running' ? 'ON' : 'OFF';
return msg;
```

## Security — read this before wider use

- The broker at `192.168.1.118:1883` has **no authentication and no TLS**, and the
  owner has accepted that for bench testing. **Any client that can reach the broker
  can start and stop the HMI.** There is no per-client authorisation to add: MQTT 3.1
  with an anonymous listener cannot tell one publisher from another.
- What that means in practice: an unauthorised client can stop the HMI (the plant
  keeps running; the panel goes dark) or start it. It **cannot** switch a relay —
  relay commands are a separate topic, published only by a physical tap on the panel.
- Before this is used anywhere but the bench: put the broker behind a private
  network/VLAN, add username/password plus ACLs (or TLS with client certificates),
  and allow only the daemon and the operator's client to publish on `ypg70/hmi/set`.
- The daemon itself keeps no secrets. Passwords are not supported by this
  implementation, on purpose: the current broker has none, and adding a half-secure
  credential path would invite using it.

## Files and permissions

All under `/data/local/tmp`, created with umask 077 (mode 0600):

| File | Owner | Content |
|---|---|---|
| `hmi_ctld` | shell | the daemon binary |
| `hmi_ctld.log` | shell | its log (rotated by `hmi_launch` at 1 MiB → `.log.1`) |
| `hmi_ctld.pid`, `hmi_ctld.run`, `hmi_ctld.ready`, `hmi_ctld.launch.lock` | shell | launcher record/lock/readiness for the daemon itself |
| `hmi_ctld.instance` | shell | the daemon's own `flock`, so a hand-started copy cannot double up |
| `hmi.conf` | shell | broker/port and the HMI wiring; `make fix-perms` sets 0600 |

`hmi.conf` used to be world-writable (0666) from an earlier deployment; TASK-024 set
umask 077 in the launcher and the daemon and added `make fix-perms`, which prints the
resulting modes.

## Recovery

| Symptom | What to do |
|---|---|
| `state=stale` | the HMI died without cleaning up (crash, `kill -9`, EXIT). Send `stop` (cleans the record, reports `state=stopped`), then `start`. |
| `state=unknown` | `hmi_launch status` could not be run (missing binary, permissions). Check `make log-ctld`. |
| `offline` on availability, no heartbeats | the daemon is gone. `make status-ctld`, then `make start-ctld` over USB. |
| commands ignored, availability `online` | the daemon is connected but refusing: the state topic carries `error=…`. A retained command clears itself after one refusal. |
| HMI running but the daemon dead | the HMI keeps running (it is a separate detached process); `make stop-hmi` over USB stops it. |
| the broker is down | the daemon retries with 1, 2, 4, … 30 s backoff and keeps supervising locally; the HMI is unaffected. **Not physically validated:** this row is the implemented behaviour, not an observation (`[N]` in the TASK-024 report). |

## Limitations

- **Boot is still manual — accepted by the owner (2026-12-16).** After a reboot the
  daemon must be started once over USB (`make start-ctld`); nothing on stock, non-root
  Android 2.3.6 can start a `shell`-uid process at boot (measured in
  `reports/TASK-023_android_launcher_research.md`). Wi-Fi then works without the cable.
  Owner-validated on the same date: MQTT `start` with the USB cable out, Q2 switched
  from the panel afterwards, MQTT `stop` and a second `start`, all wireless.
- **One daemon, one HMI, one broker.** No TLS, no credentials, no topic aliasing.
- **A command is not a guarantee.** `start` reports `state=running` only after the
  launcher confirmed the startup; a broker-side delivery failure leaves the old state
  visible instead of pretending.
- **Latency**: a command is picked up within ~50 ms, a state change is noticed within
  the poll interval (3 s), a heartbeat every 15 s. The broker's keep-alive is 30 s, so
  a dead daemon becomes `offline` within about half a minute.
- **Relay control is out of scope.** This daemon cannot switch anything; the panel
  remains the only place a relay command is produced.
