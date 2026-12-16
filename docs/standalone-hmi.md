# Standalone HMI operation (TASK-022)

Running the relay HMI **without a live ADB session**: the process starts, confirms
that it is up, prints its pid and writes its log, and keeps running after the
`adb shell` that started it has gone. Everything stays under `/data/local/tmp`;
nothing is installed as a service and nothing survives a reboot.

```bash
make start-hmi                 # start detached (uses /data/local/tmp/hmi.conf)
make status-hmi                # RUNNING pid=… uptime=… / STOPPED / STALE
make log-hmi                   # last 30 lines of the detached log
make stop-hmi                  # SIGTERM, identity-checked, waits for the exit
```

`HMI_ARGS` adds HMI flags:

```bash
make start-hmi HMI_ARGS="--lifecycle --verbose-net"
```

Device side, the same three commands are one binary:

```bash
adb shell /data/local/tmp/hmi_launch start   -- [HMI ARGS...]
adb shell /data/local/tmp/hmi_launch status
adb shell /data/local/tmp/hmi_launch stop
```

## Why a launcher at all

Measured on this device (see the probe `tests/probes/pid_life/pid_life.c` and
`reports/TASK-022_standalone_hmi.md`):

- `setsid`, `nohup`, `busybox` and `start-stop-daemon` **do not exist**; there is
  no `test`/`[` builtin in the shell either.
- A process merely backgrounded from `adb shell` (`cmd &`) **dies with the
  shell**: the probe's heartbeat stops at the moment the shell exits, and the pid
  never re-parents to 1.
- The same process calling `setsid()` survives, re-parents to init (`ppid=1`) and
  gets a session of its own.
- `adb shell` hands the shell **extra inherited descriptors** - on this image the
  controlling pty is also open at fd 16 - and a detached child that keeps one of
  them open makes the `adb shell` client hang waiting for EOF even though the
  shell has exited. `hmi_launch` closes every descriptor above 2 except the lock.

So the detachment has to happen in a process, and `hmi_launch` is that process:
`fork` → `setsid()` → `stdin=/dev/null`, `stdout/stderr=log file` → `execv`.

## What the launcher guarantees

| Question | Mechanism |
|---|---|
| "Is an instance running?" | a **lock file** (`/data/local/tmp/mqtt_hmi.lock`) held with `flock()` by the HMI itself, inherited across `exec`. The kernel drops it when the process dies, however it dies. |
| "Which process is that, and is it still mine?" | a **record** (`/data/local/tmp/mqtt_hmi.run`): pid, `/proc/<pid>/stat` start time (field 22) and `argv[0]`. Both must match before any signal is sent. |
| "Did it actually start?" | a **ready file** (`/data/local/tmp/mqtt_hmi.ready`) written by the HMI after its first frame; the launcher waits up to `--timeout` (10 s) for it and otherwise reports the child's exit status plus the last log lines. |
| "What happened while nobody looked?" | the **log** (`/data/local/tmp/mqtt_hmi.log`, appended, rotated once at 1 MiB to `.log.1`). The HMI still prints exactly what it printed when run in a terminal. |

Duplicate prevention is two independent layers, and both are needed:

- `start` refuses when the lock is held (`already running pid=…`, exit 2);
- `stop` refuses to signal anything that the record does not identify exactly
  (`pid N is a different process - refusing to touch it`, exit 3). A recycled pid,
  a forged record or a stale file can never become a `kill()`.

A stale record (the process is gone, the lock is free) is reported by `status`
(exit 3) and cleaned by either `start` or `stop`.

## State files under /data/local/tmp

| File | Written by | Meaning |
|---|---|---|
| `mqtt_hmi.run` | launcher | ownership record; `v1 pid=… start=… began=… exe=… log=… ready=…` |
| `mqtt_hmi.lock` | launcher (file), HMI (holder) | kernel-backed "an instance exists" |
| `mqtt_hmi.ready` | HMI | `ready pid=…`, written after the first frame, removed on clean exit |
| `mqtt_hmi.log` | HMI (stdout/stderr) | the run log; `.log.1` is the previous run |
| `mqtt_hmi.pid` | HMI | unchanged from previous tasks; the legacy `stop-hmi` still uses it |

## Exit codes

| Code | Meaning |
|---|---|
| 0 | success (started / running / stopped) |
| 1 | not running (status, stop) |
| 2 | already running - second instance refused |
| 3 | refused: identity mismatch, unowned lock, stale record, unverifiable pid |
| 4 | startup failed (the child exited; its code and the log tail are printed) |
| 5 | usage |
| 6 | start not confirmed within the timeout, or stop did not exit in time |

`make start-hmi` / `make stop-hmi` propagate the launcher's exit code: on this
image `adb shell` itself **always returns 0**, so the recipe echoes `$?` from
inside the device shell and parses it. A failed start is a failed make target.

## Limitations

- **`adb shell` going away is not `USB unplugged`** - but the owner has now
  unplugged the cable on the bench and the HMI kept working, kept its Wi-Fi link
  and kept controlling Q2 (2026-12-16, see below). One observation, one cable, one
  device: evidence, not a platform guarantee.
- **Wi-Fi is required** for MQTT: the device has no network over USB here
  (`eth0` = the Wi-Fi interface, `192.168.1.189`). If Wi-Fi drops, the HMI keeps
  running and reconnects; the panel shows `OFFLINE` and refuses commands.
- **A direct start bypasses duplicate prevention.** Running
  `adb shell /data/local/tmp/mqtt_hmi …` by hand does not take the lock, so the
  launcher's refusal cannot see it. Use `hmi_launch` (or `make start-hmi`).
- **No persistence.** Nothing restarts the HMI after a reboot, a crash or Android
  killing the app for memory. That is out of scope by task definition; why no
  legitimate boot trigger exists on this stock, non-root image — and what a
  home-screen icon would and would not buy — is measured in
  `reports/TASK-023_android_launcher_research.md`.
- The lock, record and ready file live in `/data/local/tmp`: they are only as
  durable as that directory (its contents do survive reboots on this image, but
  the launcher treats a lock-free record as stale either way).
- Display ownership is unchanged: the HMI is still a co-tenant on the panel
  (`docs/display.md`), and Android may still blank the screen after 10 minutes
  (`docs/closed-decisions.md`).

## Owner validation (physical, 2026-12-16)

**Observed by the owner after a physical USB unplug:** the HMI kept running, the
PLC's `Q2` relay could be switched from the panel, and the final confirmed state
shown on the screen was correct. Steps 1-2 of the list below are therefore closed;
steps 3-5 (`EXIT` while detached, reconnect/history, keyguard) have not been
reported and stay open.

The agent cannot do any of these; each produces evidence the launcher cannot.

1. **Wi-Fi operation without ADB** — closed 2026-12-16 (owner observation)
   ```bash
   make start-hmi                     # note the printed pid
   make stop-hmi                      # then start again and unplug the USB cable
   ```
   Watch the panel: the grid, `Q2` and the link line must keep working, and the
   simulator's state changes must keep arriving with the cable out.
2. **Unplug survival** — closed 2026-12-16 (owner observation: HMI kept working, Q2 switched, final confirmed state correct)
   With the HMI started and the USB cable removed for at least five minutes, the
   panel must still show a live `ONLINE` link line with fresh state. Nothing on
   the panel should freeze or go gray.
3. **EXIT while detached**
   Tap `EXIT` on the panel with the cable unplugged. The panel returns to the
   framework; the process ends. Reconnect the cable and confirm with
   `make status-hmi` that nothing is left running (the record will be reported as
   stale until the next `start`, which cleans it).
4. **Reconnect**
   Plug the cable back in, run `make status-hmi` and `make log-hmi`; the log must
   show the authenticated history of the detached run, ending in `clean exit`.
5. **Touchscreen is not held by a dead process**
   After 1-3, lock and unlock the device: the keyguard must receive taps normally
   (`EVIOCGRAB` was released with the process).

Report anything unexpected to the project owner; this document is not a safety
certification.
