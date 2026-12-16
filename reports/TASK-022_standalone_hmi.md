# TASK-022 — Standalone HMI operation

**Task:** run the existing relay HMI independently of the USB ADB session on stock
Android 2.3.6, with Wi-Fi MQTT.
**Branch:** `feature/standalone-hmi` (from `production` `90b35c5`; not merged, not
tagged).
**Status:** **closed** — owner validation passed (2026-12-16), fast-forwarded
into `production`.
**Report commits:** `5bcd708` (report), `66ef69f`, `9282eb4` (fresh check),
`eb9c2db` (owner validation + closeout); cited here by the commit that follows it,
because a commit cannot cite its own hash.

## 1. Objective and scope

Make the HMI runnable without a live `adb shell`, using only temporary deployment
under `/data/local/tmp`: no root, no APK, no firmware or system-file change, no
persistent startup, no reboot, no PLC/Node-RED change. Preserve the existing
lifecycle, confirmed-state semantics and configuration. Provide host
start/status/stop commands and documentation, prevent duplicate instances with
robust ownership/liveness checks, never signal an unrelated process, handle stale
state and a clean `EXIT`/`SIGTERM`, and test on isolated simulator topics.

## 2. Investigation: what the shell and the process lifetime actually do

New probe `tests/probes/pid_life/pid_life.c` (static ARM, three modes) answers the
question the task starts with. Each mode appends a heartbeat with pid, ppid, session
id and tty state to a log, is started with `cmd &` from `adb shell`, and is then
examined 3–4 s after that shell exits.

| Mode | Result | Evidence |
|---|---|---|
| `plain` (`cmd &`, no detachment) | **dies with the shell** | log stops at the shell's exit (last beat `t=95135.5`, `ppid=10531`); no re-parent to 1 |
| `setsid` (`setsid()`, fds unchanged) | **survives** | `ppid` becomes `1` after the shell exits, `sid` = own pid |
| `setsid-redirect` (`setsid()` + `/dev/null` stdin + log on stdout/stderr) | **survives** | same, plus the shell's descriptors are gone |

Primitives on the image (checked, not assumed): `/system/bin/setsid`,
`/system/bin/nohup`, `busybox`, `start-stop-daemon` — **none exist**. The device
shell has **no `test`/`[` builtin** either, and `adb shell` itself **always returns
0**: measured with `adb shell 'test -f /data/local/tmp/hmi.conf'; echo rc=$?` →
`test: not found` and `rc=0` from the client. Both facts change how a host command
must be written (see §5).

Second finding, on hardware during the first `start`: `adb shell` hung for 60 s
although the shell had printed its output and exited. `ls -l /proc/<pid>/fd` on the
detached HMI showed **fd 16 → `/dev/pts/0` (deleted)**: adbd hands the shell extra
descriptors beyond 0/1/2, and a detached child keeping the controlling pty open
makes the adb client wait for EOF that never comes. Fixed by closing every
descriptor above 2 in the child except the lock fd; the same start then returned in
**0.295 s** and the HMI's fd table contained only `/dev/null`, the log, the lock,
`/dev/graphics/fb0`, `/dev/input/event5` and its sockets.

## 3. Design

`apps/hmi_launch/` — one new static ARM binary, `build/hmi_launch`:

```
start    fork -> setsid() -> stdin=/dev/null, stdout/stderr=log -> execv
         (all other inherited fds closed except the lock)
status   RUNNING pid=… uptime=… exe=… / STOPPED / STALE
stop     SIGTERM only after an identity check, then wait for the exit
```

- **Ownership/liveness is the kernel's answer, not a file's.** The HMI holds a
  `flock()` on `/data/local/tmp/mqtt_hmi.lock` for its whole lifetime (the fd is
  inherited across `exec`), so the lock is released even by `kill -9`. `start`
  refuses when the lock is held.
- **The record is the identity.** `/data/local/tmp/mqtt_hmi.run` stores pid,
  `/proc/<pid>/stat` field 22 (start time) and `argv[0]`. Both must match before a
  signal is sent; this is what stops a recycled pid or a forged record from becoming
  a `kill()`. The decision lives in `apps/hmi_launch/launch_state.c` as pure
  functions (`SAME` / `STALE` / `FOREIGN` / `UNKNOWN`) and is host-tested.
- **Startup is confirmed, not assumed.** New HMI flag `--ready-file PATH`: the HMI
  writes `ready pid=…` atomically after its first frame and unlinks it on a clean
  exit. The launcher waits up to 10 s; on failure it prints the child's exit code
  and the last six log lines. With the flag absent the HMI behaves exactly as
  before (one `write_ready` call guarded by `if (ready_file)`).
- **Logging.** stdout/stderr go to `/data/local/tmp/mqtt_hmi.log` (append), rotated
  once at 1 MiB to `.log.1` so the previous run's failure tail survives.
- **No new publishing, no behaviour change.** The HMI publishes only on an accepted
  tap, as before; nothing is published at start or stop.

## 4. Files created or modified

| File | Change |
|---|---|
| `apps/hmi_launch/launch_state.h/.c` | new: record format/parse, `/proc/<pid>/stat` field parsing, argv[0] comparison, identity decision |
| `apps/hmi_launch/main.c` | new: `hmi_launch start/status/stop` |
| `apps/hmi/main.c` | `--ready-file PATH`, written after the first frame, removed on clean exit; one log line with session id and `tty` |
| `Makefile` | `launcher`, `deploy-launcher`, `start-hmi`, `status-hmi`, `stop-hmi` (now identity-checked, legacy pid-file fallback kept), `log-hmi`, `deploy-hmi-conf`; new host test in `make test` |
| `tests/host/test_launch_state.c` | new: 36 checks |
| `tests/probes/pid_life/pid_life.c` | new: the lifetime probe of §2 |
| `tests/traces/task022_exit_tap_generated.txt` | new: synthesized EXIT tap for a detached run |
| `docs/standalone-hmi.md` | new: design, state files, exit codes, limitations, owner validation |
| `README.md`, `docs/hmi.md`, `tests/README.md` | pointers, new commands, test counts |

## 5. Host commands

```bash
make start-hmi [HMI_ARGS="--lifecycle"]   # detached start, startup confirmed
make status-hmi                            # RUNNING / STOPPED / STALE
make log-hmi [LOG_LINES=30]                # last lines of the detached log
make stop-hmi                              # identity-checked SIGTERM, waits
```

Because `adb shell` always returns 0 here, each target **echoes `$?` from inside the
device shell** and parses it on the host: a refused start is a failing make target
(verified: `start-hmi: launcher exit 2` → `make: *** [Makefile:267: start-hmi] Error 1`).

## 6. Test matrix

Device runs used the isolated configuration `t022` (`/data/local/tmp/t022.conf`,
topics `ypg70/test/hmi/t022/{set,state,availability}`) with the host simulator
`./build/mqtt_relay_sim --session t022 --state OFF --heartbeat 2`. No demo,
production, PLC or Node-RED topic was used, and the simulator log contains **no
`set` message at all** (only its own topic listing) — the HMI published nothing.

| # | Test | Result |
|---|---|---|
| 6.1 | `make test` (host) | **PASSED** — 427 checks, 0 failures (36 new launcher checks) |
| 6.1b | `scripts/fresh_check.sh` (clone of the branch, no `third_party/`, no `build/`) | **VERIFIED** — `make build hmi launcher sim stab test` from scratch, artefacts `hmi_launch` 529 468 B / `mqtt_hmi` 1 184 948 B, pins `7f07a12` / `102e59c`, tree clean, `FRESH_BUILD_OK` |
| 6.2 | `start` with a good config | **VERIFIED** — `started pid=10684`, ready file written, `hmi: session=10684 tty=0`, `LINK_UP`, `STATE "OFF"`, ready file content `ready pid=10684` |
| 6.3 | Process survives the starting shell | **VERIFIED** — `status` after 31 s with no shell attached: `RUNNING pid=10684 uptime=31s`; log grew to 4 630 B; `ppid=1`, `sid=10684` |
| 6.4 | Survives a host-side adb transport restart | **VERIFIED** — `adb kill-server` / `adb start-server` while running: `RUNNING pid=10962 uptime=7s` afterwards |
| 6.5 | Duplicate instance refused | **VERIFIED** — `already running pid=10684`, `hmi_launch` exit **2**, make target fails |
| 6.6 | Graceful `SIGTERM` | **VERIFIED** — `stopped after 0.1s`, log ends `exclusive grab released` / `hmi: clean exit`, pid file, record and ready file gone |
| 6.7 | Touch grab held while running / released after stop | **VERIFIED** — `EVIOCGRAB(1)=-1 errno=16` (EBUSY) while running; `EVIOCGRAB(1)=0` after `stop` |
| 6.8 | UI `EXIT` in a detached run | **VERIFIED** — replayed tap at (240,646) → `hmi: EXIT pressed`, `clean exit`; the record is then reported `STALE` and cleaned by the next start/stop |
| 6.9 | Failure: invalid config | **VERIFIED** — `startup FAILED: exit 7`, log tail shows `config error: line 11: invalid topic`, launcher exit **4** |
| 6.10 | Failure: missing config | **VERIFIED** — `startup FAILED: exit 7`, `cannot open /data/local/tmp/nope.conf`, exit **4** |
| 6.11 | Failure: missing binary | **VERIFIED** — `startup FAILED: exit 127`, `cannot exec …: No such file or directory`, exit **4** |
| 6.12 | Stale record (dead pid) | **VERIFIED** — `status` → `STALE record for pid=99999`, exit **3**; `stop` → `not running; removing stale record`, exit 1; `start` prints `removing stale record` and starts |
| 6.13 | Forged record pointing at pid 1 (same pid, matching start time, our exe path) while an HMI holds the lock | **VERIFIED** — `pid 1 is a different process - refusing to touch it`, exit **3**; `init` still alive, HMI still running; with the genuine record restored, the same pid stops cleanly |
| 6.14 | Wi-Fi MQTT without USB networking | **VERIFIED** — device interface `eth0 192.168.1.189`, broker `192.168.1.118:1883`; the detached HMI logged `LINK_UP` and then every `AVAILABILITY`/`STATE` heartbeat, while the simulator published 119 states |
| 6.14b | Real relay Q2 over the real wiring, cable out | **VERIFIED `[O]`** — owner: after the physical unplug, Q2 could be switched from the panel and the final confirmed state shown on the HMI was correct |
| 6.15 | Physical USB unplug after a detached start | **VERIFIED `[O]`** — owner: with the cable physically unplugged the HMI keeps working |
| 6.16 | Reboot survival / persistence | **N/A by task definition** — nothing is persistent; after a reboot nothing restarts the HMI |
| 6.17 | HMI started by hand (without the launcher) while a detached instance runs | **NOT TESTED** — a direct start bypasses the lock by design; documented as a limitation, not as a guarantee |

## 7. Errors and limitations

1. **`adb shell` exit is not `USB unplugged`** — it was, however, a good proxy:
   the owner physically unplugged the cable and the HMI kept running and kept
   controlling Q2 (§10). The mechanism is a new session with no controlling
   terminal plus closed inherited descriptors; that is now measured for a lost
   shell, a restarted adb server and a physical unplug. It has been observed once,
   with one cable, on one device — not across a reboot or a re-enumeration storm.
2. **A direct `adb shell /data/local/tmp/mqtt_hmi …` bypasses duplicate
   prevention**, because the lock is taken by the HMI only through the launcher's
   inherited fd. The supported interface is `hmi_launch` / `make start-hmi`.
3. **Record durability is `/data/local/tmp` durability.** A record whose lock is
   free is treated as stale and cleaned; a record whose lock is held is verified
   against `/proc` before anything is signalled.
4. **Wi-Fi is a dependency** for MQTT on this hardware (no USB network). A Wi-Fi
   drop shows `OFFLINE` and refuses commands; the process keeps running.
5. **No persistence, no watchdog.** If Android kills the process or the device
   reboots, nothing restarts it. Out of scope here.
6. **`stop` never escalates to `SIGKILL`.** If the HMI does not exit within the
   timeout (10 s default) the launcher reports that and leaves the process and its
   record in place; killing is a human decision.
7. **`status` can be as wrong as any polled state**: between `stop`'s SIGTERM and
   the process actually exiting there is a window (measured ≲ 0.2 s here) in which
   the lock is still held.
8. **The screen may still blank after 10 minutes** (Android's timeout,
   `docs/closed-decisions.md`); the opt-in `--lifecycle` and an explicit restart
   are unchanged by this task.
9. **No safety certification is claimed.** The launcher changes how the process is
   started and stopped, not what the HMI is allowed to do.

## 8. Conclusions

- The requirement was reachable without root, without an APK and without touching
  system files: the missing primitive is `setsid()`, which is a syscall even
  though the binary is absent, so a 530 KB static launcher is enough.
- Duplicate prevention is better answered by the kernel (`flock` held by the HMI)
  than by a pid file, and identity (`start time` + `argv[0]`) is what makes `stop`
  safe. Both are host-tested, and both were exercised on hardware, including the
  deliberate attempt to make `stop` kill pid 1 — it refused.
- The one behaviour change in the HMI is opt-in (`--ready-file`); nothing about
  the lifecycle, the confirmed-state semantics or the configuration parser moved.
- Two platform traps cost real time and are now documented: the pty at fd 16 that
  makes `adb shell` hang on a detached child, and the fact that this `adb shell`
  always returns 0 (so host commands must echo `$?` from the device).
- The feature is closed: the agent-verifiable half was measured here, and the
  owner confirmed the half that needs eyes and a live relay — unplug survival, Q2
  switching and a correct final confirmed state (§10).

## 9. Commands executed (representative)

```bash
git pull                                       # ae374c3..90b35c5 (adds tasks/TASK-022.md)
git checkout -b feature/standalone-hmi production
make test                                      # 427 checks, 0 failures
make launcher                                  # build/hmi_launch, 529 468 B
make hmi                                       # build/mqtt_hmi, 1 184 948 B
make sim                                       # host simulator
./build/mqtt_relay_sim --session t022 --state OFF --heartbeat 2 --verbose
adb push build/hmi_launch /data/local/tmp/hmi_launch
adb push build/mqtt_hmi /data/local/tmp/mqtt_hmi
adb push build/t022.conf /data/local/tmp/t022.conf
adb shell /data/local/tmp/hmi_launch start --config /data/local/tmp/t022.conf
adb shell /data/local/tmp/hmi_launch status
adb shell /data/local/tmp/hmi_launch start --config /data/local/tmp/t022.conf   # exit 2
adb shell /data/local/tmp/evdev_caps                                            # EBUSY
adb kill-server; adb start-server; adb shell /data/local/tmp/hmi_launch status
adb shell /data/local/tmp/hmi_launch stop                                       # exit 0
adb shell /data/local/tmp/evdev_caps                                            # EVIOCGRAB(1)=0
adb shell /data/local/tmp/hmi_launch start --config /data/local/tmp/bad.conf    # exit 4
adb shell /data/local/tmp/hmi_launch start --bin /data/local/tmp/does_not_exist # exit 4
make start-hmi && make status-hmi && make log-hmi LOG_LINES=4 && make stop-hmi
./scripts/fresh_check.sh                         # fresh clone: build, tests, clean tree
```

## 10. Owner validation result (2026-12-16)

Physical validation is **done**. The owner's observation, recorded here as an
`[O]` result because the agent cannot see the panel or touch the relay:

- after the **physical USB unplug**, the HMI **kept working** — the panel stayed
  live and the Wi-Fi link stayed up;
- the **PLC's Q2 relay could be switched** from the panel with the cable out;
- the **final confirmed state** shown by the HMI was **correct**, i.e. it came from
  the relay's own `state` message, not from the command that was sent.

This closes the one item the agent could not test (matrix row 6.15) and adds the
end-to-end result over the real wiring (row 6.14b). It does **not** close:

- `EXIT` while detached and the keyguard/unlock check from
  `docs/standalone-hmi.md` §Owner validation steps — those were not reported, so
  they stay open as `[N]`;
- the switch colours and gradients: untouched by this task, and unchanged by the
  closure commit.

No safety certification is implied: "the relay switched correctly once, on the
bench" is evidence, not a certification.

## 11. Device state at the end of the session

- No HMI process is running (`status` → `STOPPED`, no lock holder, no record);
  the touchscreen grab is free.
- `/data/local/tmp` holds the temporary deployment only: `mqtt_hmi`,
  `hmi_launch`, `t022.conf`, `exit_tap.txt`, `evdev_caps`, plus the files earlier
  tasks left there. `mqtt_hmi.log` and `mqtt_hmi.log.1` remain for inspection.
- Nothing was installed as a service, no system file was touched, and the device
  was not rebooted.

## 12. Proposed next steps

1. If the owner wants the remaining two items closed, report `EXIT` while detached
   and the keyguard check; they are the only owner-only checks still open (they
   are not rows in the matrix, so the matrix has no `HUMAN VALIDATION REQUIRED`
   entry left).
2. Decide whether a second instance started by hand should also be refused. Doing
   that needs the HMI itself to acquire the lock, which conflicts with the
   launcher's inherited-fd design — worth a design note before code.
3. Repeat the unplug observation at least once on a different cable/port before
   treating it as a property of the platform rather than of one bench session.
