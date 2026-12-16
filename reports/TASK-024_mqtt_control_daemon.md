# TASK-024 — MQTT control daemon

**Task:** a small native daemon that starts/stops/reports the relay HMI over Wi-Fi
MQTT, using the existing `hmi_launch`, with no arbitrary command surface.
**Branch:** `feature/mqtt-control-daemon` (from `feature/android-launcher-research`
`e98ae1b`), fast-forwarded into `production` at closeout.
**Status:** **closed** — owner validation passed (2026-12-16).
**Commits:** `2233490` (deliverable), `235a641` (its identifier), `c2f51ad`
(owner validation + closeout), cited by the commit that records it — a commit cannot
cite its own hash.

## 1. What was built

`apps/hmi_ctld/` → `build/hmi_ctld` (595 004 B, static ARMv7, MQTT-C v1.1.7 pinned):

- an MQTT **client** (no listening socket) that subscribes to one command topic and
  publishes a retained state topic plus a retained availability topic with an LWT;
- it executes exactly `hmi_launch start|stop|status`, with fixed argv, from a path
  given on its own command line. No MQTT payload can name an executable, a path or
  an argument;
- it is started through `hmi_launch`, so it inherits TASK-022's detachment
  (`setsid`, redirected stdio), duplicate lock, record, ready file and
  identity-checked stop. It *also* holds its own `flock` (`hmi_ctld.instance`), so
  even a hand-started copy cannot double up.

Pure logic (command allow-list, prefix validation, topic building, state
formatting, launcher-status parsing) lives in `apps/hmi_ctld/ctld_logic.c` and is
host-tested; `main.c` is I/O and supervision.

## 2. Topics and payloads

| Topic (prefix `ypg70`) | Direction | Payload |
|---|---|---|
| `ypg70/hmi/set` | in | exactly `start`, `stop`, `status` |
| `ypg70/hmi/state` | out, retained | `state=running pid=1234 uptime_s=42` / `state=stopped` / `state=stale` / `state=unknown`, optionally ` error=<reason>` |
| `ypg70/availability` | out, retained + LWT | `online` / `offline` |

These are separate from the relay topics. The daemon never publishes to
`…/hmi/<session>/set`, and relay control stays on the panel — nothing in this task
can switch a relay.

Payload rules: byte-exact match, no trimming, no aliases; > 32 bytes is refused
without being read; a **retained** command is refused (`error=retained-command`) and
the retained copy is cleared so it cannot be replayed again; an empty publish is how
MQTT deletes a retained message, so it is logged and ignored rather than answered.

Idempotency: `start` on a running HMI reports the running pid and starts nothing;
`stop` on a stopped HMI is a no-op. The reported state is always the post-action
`hmi_launch status`, i.e. the lock plus the `/proc` identity check — never an
assumption.

## 3. Test matrix (device, isolated topics `ypg70/test/t024/*`)

The daemon ran with `--prefix ypg70/test/t024 --config /data/local/tmp/t022.conf`, so
both the daemon and the HMI it started used the **isolated TASK-022 test topics**.
Nothing was published on `ypg70/test/hmi/<session>/set` (the relay command topic):
the HMI's log has no `command … queued` line in any TASK-024 run (checked per run,
15 runs in the log, the last three all `session=t022`).

| # | Test | Result |
|---|---|---|
| 3.1 | host unit tests (`make test`) | **PASSED** — 487 checks, 0 failures (60 new in `tests/host/test_ctld.c`) |
| 3.2 | fresh clone (`scripts/fresh_check.sh`) | **VERIFIED** — builds `hmi_ctld` among the artefacts, all tests pass, tree clean, `FRESH_BUILD_OK` |
| 3.3 | daemon start via `hmi_launch` | **VERIFIED** — `started pid=14312`, ready file, log shows broker, topics, `connected … subscribed ypg70/test/t024/hmi/set`, retained `online` + `state=stopped` |
| 3.4 | `status` command | **VERIFIED** — state topic `state=stale` (real leftover record), log `status requested` |
| 3.5 | `start` command | **VERIFIED** — `state=running pid=14340 uptime_s=0`; device `hmi_launch status` → `RUNNING pid=14340` |
| 3.6 | duplicate `start` (idempotent) | **VERIFIED** — same pid 14340, `start is a no-op, HMI already running` |
| 3.7 | `stop` command | **VERIFIED** — `state=stopped`, device `STOPPED (no lock holder, no record)` |
| 3.8 | duplicate `stop` (idempotent) | **VERIFIED** — `stop is a no-op, HMI already stopped` |
| 3.9 | malformed payloads `START`, `start `, `reboot`, `start;rm -rf /` | **VERIFIED** — each refused: `state=running … error=bad-command`, HMI untouched |
| 3.10 | retained command replayed at subscribe | **VERIFIED** — retained `start` parked on the broker while the daemon was down; on start the daemon refused it (`error=retained-command`), **cleared** it, and the HMI stayed stopped |
| 3.11 | command burst (5 × `status`, 0 ms gap) | **VERIFIED** — 4 refused `error=rate-limited`, bounded execution |
| 3.12 | link drop + reconnect (`--drop-link-after 5`) | **VERIFIED** — `FAULT: dropping the link`, `link down`, reconnected, `state=stopped` republished, **HMI not started by the reconnect** |
| 3.13 | LWT on an abrupt death (`kill -9`) | **VERIFIED** — broker published retained `offline`; a fresh subscriber sees `offline retain=1`; `status-ctld` → `STALE record for pid=14618` |
| 3.14 | HMI `EXIT` while the daemon supervises | **VERIFIED** — HMI started with the synthesized EXIT tap: `state=running pid=14681` → after the tap `state=stale`; daemon still running |
| 3.15 | daemon survives an ADB transport restart | **VERIFIED** — `adb kill-server` / `start-server`: `RUNNING pid=14676 uptime=22s`, state still published |
| 3.16 | stale record cleaned by `stop` | **VERIFIED** — after the EXIT run: `state=stopped`, device `STOPPED (no lock holder, no record)` |
| 3.17 | graceful shutdown | **VERIFIED** — `state=stopped` published, `offline` published, `clean exit`, pid/record/ready files removed |
| 3.18 | no listening socket | **VERIFIED** — the daemon has exactly one socket fd (inode 19559); `/proc/net/tcp` shows it as `state=01` (ESTABLISHED) to `192.168.1.118:1883`; the only LISTEN entry on the device is adbd's |
| 3.19 | file permissions | **VERIFIED** — `hmi.conf`, `hmi_ctld.log`, `.pid`, `.run`, `.ready`, `.launch.lock` all `-rw-------`; `hmi.conf` was `-rw-rw-rw-` before `make fix-perms` |
| 3.20 | idle CPU and memory | **VERIFIED** — 50 ms loop: **0.80 % of one core** (own) / 1.08 % with children over 60 s; RSS **340 kB**; the first draft at a 20 ms loop measured 1.48 % / 1.78 % and was changed because of it |
| 3.21 | MQTT `start` with the USB cable out | **VERIFIED `[O]`** — owner: the HMI started successfully from an MQTT command without the cable |
| 3.22 | physical PLC Q2 control from the panel after the MQTT start | **VERIFIED `[O]`** — owner: switching Q2 works |
| 3.23 | MQTT `stop`, then `start` again, all wireless | **VERIFIED `[O]`** — owner: both succeeded |
| 3.24 | 50 ms processing loop | **ACCEPTED `[O]`** — owner accepts the measured idle cost (0.80 % of one core) and the ~50 ms command pickup |
| 3.25 | one USB start per boot as the boot solution | **ACCEPTED `[O]`** — owner accepts this as the documented limitation |
| 3.26 | behaviour during a Wi-Fi / broker outage | **NOT TESTED `[N]`** — the owner did not report this step; the daemon's backoff and the state topic's staleness are implemented and host/bench-tested, but the physical outage was never exercised |

## 4. Commands executed (representative)

```bash
git checkout -b feature/mqtt-control-daemon feature/android-launcher-research
make ctld && make mqtt-cli && make launcher
make deploy-launcher && make deploy-ctld && make fix-perms
make start-ctld CTLD_ARGS="--prefix ypg70/test/t024 --config /data/local/tmp/t022.conf --verbose"
make status-ctld && make log-ctld
./build/mqtt_cli sub  --topic 'ypg70/test/t024/hmi/state' --seconds 5
./build/mqtt_cli pub  --topic 'ypg70/test/t024/hmi/set' --payload 'start'
./build/mqtt_cli pub  --topic 'ypg70/test/t024/hmi/set' --payload 'status' --repeat 5 --gap-ms 0
./build/mqtt_cli pub  --topic 'ypg70/test/t024/hmi/set' --payload 'start' --retain
make stop-ctld
adb shell 'cat /proc/<pid>/fd; cat /proc/net/tcp'
make test && ./scripts/fresh_check.sh
```

Equivalent `mosquitto_pub`/`mosquitto_sub` invocations (documented for the owner, not
run here because the host has no mosquitto clients) are in
`docs/mqtt-control-daemon.md` §Talking to it.

## 5. Files created or modified

| File | Change |
|---|---|
| `apps/hmi_ctld/main.c` | new: MQTT client, supervision, reconnect/backoff, LWT, heartbeat |
| `apps/hmi_ctld/ctld_logic.c/.h` | new: pure command allow-list, prefix/topic/state logic |
| `apps/hmi_ctld/mqtt_pal_posix_nb.c` | new: non-blocking PAL (copy of the TASK-005 PAL, attributed) |
| `apps/hmi_launch/main.c` | `umask(0077)` — new files are the shell's, not the world's |
| `tools/mqtt_cli.c` | new: host pub/sub bench client (mosquitto equivalent) |
| `tests/host/test_ctld.c` | new: 60 checks |
| `Makefile` | `ctld`, `mqtt-cli`, `deploy-ctld`, `start/status/stop/log-ctld`, `fix-perms`; new test in `make test` |
| `docs/mqtt-control-daemon.md` | new: topics, commands, Node-RED example, security, recovery |
| `README.md`, `tests/README.md`, `scripts/fresh_check.sh` | pointers, test list, fresh check builds `hmi_ctld` |

No HMI source change: colours, layout, state semantics and configuration are
untouched. The only HMI-adjacent change is the launcher's umask.

## 6. Security

The broker (`192.168.1.118:1883`) has **no authentication and no TLS**, as the owner
accepted for bench testing. Consequences, stated plainly:

- **any client that can reach the broker can start and stop the HMI.** The daemon
  has no way to tell publishers apart: MQTT 3.1 with an anonymous listener carries
  no identity;
- what such a client **cannot** do is switch a relay — the relay command topic is
  written only by a physical tap in the HMI, and the daemon never touches it;
- the state and availability topics are retained and readable by anyone on the LAN,
  and they disclose the HMI's pid and uptime;
- before wider use: private VLAN, broker ACLs (only the daemon and the operator's
  client may publish `ypg70/hmi/set`), and TLS if the traffic leaves the bench. No
  credentials are implemented here on purpose — a half-secure credential path invites
  being used against a broker that has none.

No secrets are committed.

## 7. Errors, findings and limitations

1. **A retained command delivered *live* cannot be recognised.** MQTT 3.1.1 sets the
   retain flag only when a message is sent because of a *new subscription*; a live
   delivery of a retained publish arrives with `retain=0`. So the check protects the
   replay path (the one that repeats a command behind the operator's back) and the
   daemon clears the retained copy on refusal, but a retained command published while
   the daemon is connected behaves like a normal one. Documented, not hidden.
2. **The daemon needs one USB start after each boot** — accepted by the owner on
   2026-12-16. Stock non-root Android 2.3.6 has no legitimate boot trigger for a
   `shell`-uid process (TASK-023 §7). Wi-Fi then works without the cable.
3. **No command queue, by design.** A command published while the daemon is
   disconnected is lost, not replayed; the state topic shows the truth instead.
4. **Rate limit window is 0.5 s and per-process.** A burst that arrives inside one
   `mqtt_sync` batch collapses to the last message; separate batches closer than
   0.5 s are refused. Both effects bound the work, neither is a queue.
5. **Latency**: ≤ 50 ms pickup, ≤ 3 s to notice a state change, 15 s heartbeat, 30 s
   keep-alive, so a dead daemon becomes `offline` within about half a minute.
6. **A `kill -9` of the daemon leaves a stale launcher record** (reported as `STALE`
   by `status-ctld`, cleaned by the next start/stop).
7. **The state topic is retained** — a fresh subscriber can read a state up to 15 s
   old. That is the point (a late client sees something true) but it is not a
   measurement at subscribe time.
8. **One broker, one daemon, one HMI.** No TLS, no credentials, no multi-device
   coordination.
9. **Physical validation is partial**: the agent's matrix ran over USB ADB; the owner
   then confirmed MQTT start/stop and Q2 control **with the cable out** (§8), but the
   Wi-Fi/broker outage step was not exercised and stays `[N]`.

## 8. Owner validation result (2026-12-16)

Physical validation is **done** for the parts the owner exercised, recorded here as
`[O]` because the agent cannot see the panel, the relay or the cable:

- the HMI **started from an MQTT command with the USB cable out** — no PC, no USB;
- the **physical PLC Q2 relay** could be switched from the panel afterwards;
- MQTT **`stop` and a subsequent `start`** both succeeded over Wi-Fi;
- the **50 ms processing loop is accepted** (idle cost 0.80 % of one core, ~50 ms
  command pickup);
- **one USB `make start-ctld` per boot is accepted** as the documented limitation.

Not validated, and deliberately **not** marked verified:

- **Wi-Fi / broker outage behaviour** (step 5 below). The owner did not report it.
  The implementation retries with 1→30 s backoff, keeps supervising locally, and the
  retained state topic simply stops being refreshed (so it ages while the daemon is
  unreachable); but none of that has been observed physically. It stays `[N]`.

The steps below remain the checklist if that last item is ever exercised:

1. `make start-ctld`, then unplug USB.
2. From a phone or another machine: `mosquitto_pub -h 192.168.1.118 -t 'ypg70/hmi/set'
   -m 'stop'` → the panel must return to the framework; `mosquitto_sub … -t
   'ypg70/hmi/state'` must show `state=stopped`.
3. `… -m 'start'` → the HMI must come back on the panel with a live link line.
4. `… -m 'status'` → `state=running pid=… uptime_s=…`.
5. **Not done:** pull the device's Wi-Fi (or the broker's power): the state must go
   offline within the keep-alive; commands during the outage must not be replayed
   afterwards. **[N]**
6. Report the panel observations and any delay you notice.

## 9. Device state at the end of the session

- Daemon stopped (`clean exit`), HMI stopped, no lock holders, no records, no
  processes left; the touchscreen grab is free.
- `/data/local/tmp` holds the temporary deployment: `hmi_ctld`, `hmi_launch`,
  `mqtt_hmi`, `mqtt_cli` is host-only, `t022.conf`, `hmi.conf` (0600), logs 0600.
- Nothing was installed as a service, no system file was touched, the device was not
  rebooted, and no listening port was opened.

## 10. Proposed next steps

1. §8 is closed except the outage step; run it if the behaviour during a Wi-Fi or
   broker outage ever needs to be asserted rather than reasoned about.
2. Broker ACLs before any use beyond the bench (a separate task: it is a Node-RED/
   broker-side change, out of scope here).
3. If a **boot-time** start is still wanted, it needs an explicit decision about root
   or a system-signed app — TASK-023 §7 lists every legitimate route and why each is
   closed today.
