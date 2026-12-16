# TASK-018 – Sleep and Lockscreen Coexistence

- **Task ID:** TASK-018
- **Role:** Hermes Agent (investigation, implementation, documentation)
- **Date:** 2026-12-16 (CET)
- **Device:** Samsung YP-G70, `GINGERBREAD.XXKPL`, 480×800 panel
- **Repository:** https://github.com/lbarjak/YP-G70
- **Branch:** `feature/sleep-investigation` (from `feature/configurable-hmi`, **not merged**)
- **Report commit:** `8c2dff1` (the commit that introduced this report; the
  follow-up commit only replaces this placeholder with the identifier)

## 1. Owner validation recorded (TASK-017)

| Statement | Status |
|---|---|
| Real Q2 works through the config-driven HMI | owner-validated |
| `adb push` succeeded | confirmed on the device in this task as well |
| Android `toolbox rm` **rejects `-f`**, despite the TASK-017 deployment instructions | **my error** — corrected here and in `make deploy-hmi` |
| Q2 Command stays enabled; unloaded experimental relay only | recorded, honoured |
| No other outputs, no automated real switching, no input injection | honoured in every run |
| A solution is not mandatory; experimental | recorded, and it shaped the default chosen in §7 |

The deployment instruction is now verified rather than assumed:

```bash
adb shell rm /data/local/tmp/mqtt_hmi     # toolbox rm has no -f; plain rm exits 0
adb push build/mqtt_hmi /data/local/tmp/mqtt_hmi    # must print "1 file pushed"
adb shell ls -l /data/local/tmp/mqtt_hmi            # size must match the local file
```

`make deploy-hmi` does exactly this (delete, push, show the remote size). The TASK-017
report and `docs/hmi-config.md` were corrected in the same commit.

## 2. The question

Can a native, shell-uid, non-root process on **this** device tell these apart —
cheaply and reliably enough to gate an application?

1. panel off (asleep),
2. panel on but **locked** (keyguard up),
3. panel on and **unlocked**.

## 3. What is observable, and what it costs

Measured with `tests/probes/sleep_state/sleep_probe`, which times each mechanism
around its own monotonic clock and prints one CSV row per sample.

| Question | Interface | Cost per sample | Reached from shell uid? |
|---|---|---|---|
| panel lit? | `/sys/class/backlight/s5p_bl/brightness` | **median 2.2 ms** (1.96–2.71, n=18), no fork | yes (world-readable, `172` while awake) |
| display state | `dumpsys power` → `mPowerState=3`, `mScreenOffTime` | **median 61.6 ms** (37.5–87.2, n=18) | yes |
| keyguard | `dumpsys window` → `Keyguard … visible=false` | **median 86.7 ms** (75.1–163.6, n=18) | yes |

Both `dumpsys` routes work and give the fields needed: `mPowerState` distinguishes
`SCREEN_ON`/`SCREEN_BRIGHT` from off, and the Keyguard window's `visible` flag is the
lock signal (`false` while unlocked, observed repeatedly).

### 3.1 The finding that decides the design

**`popen()` and `system()` do not work from a native binary on this image.** They
hard-code `/bin/sh`, and this device has only `/system/bin/sh`, so `popen()` returns
NULL immediately, with nothing useful in `errno`. The first probe version therefore
reported every `dumpsys` call as a failure.

Any native program that shells out here must name the interpreter:

```c
execl("/system/bin/sh", "sh", "-c", cmd, (char *)NULL);
```

Verified: `/bin/sh` → `No such file or directory`; `/system/bin/sh` exists and is
executable. This is why the expensive signals are expensive *twice* — fork/exec plus
the binder round trip.

### 3.2 Cost conclusion

Polling `dumpsys` at 1 Hz would cost 40–150 ms per second, i.e. 4–15 % CPU for a
signal that changes twice an hour. The backlight read is three orders of magnitude
cheaper. So: **screen state by sysfs at 2 Hz, keyguard by dumpsys only when the panel
is on and only on the resume path (1 Hz, bounded).**

## 4. What the HMI does about it — the lifecycle

`apps/hmi/hmi_lifecycle.c` is a pure state machine (no syscalls, no LVGL), driven by
`apps/hmi/screen_state.c` (observation, rate limiting, timing stats):

```
ACTIVE    --screen off-----> SUSPENDED   no draw, no grab, no commands,
ACTIVE    --locked----------> SUSPENDED   queued touches dropped, pending
SUSPENDED --on + unlocked---> RESUMING   command cancelled, states invalidated
RESUMING  --fresh state-----> ACTIVE     regrab, redraw, re-enable
RESUMING  --off or locked---> SUSPENDED
```

Invariants, all enforced in one `apply()` so no path can forget one:

- drawing, grabbing and commanding are **only** possible in `ACTIVE`;
- `SUSPENDED` can never jump to `ACTIVE` — it must pass through `RESUMING`;
- `RESUMING` requires a usable screen *and* (where observable) an unlocked keyguard,
  and stays there until a **new** state message arrives;
- an unreadable keyguard is `UNKNOWN`, which is treated as not usable;
- a pending command never survives a suspension (`hmi_net_cancel_command()`);
- every wired output is invalidated on suspension (`hmi_model_invalidate()`), so the
  buttons come back UNKNOWN and the model demands fresh confirmed feedback.

### 4.1 The window that remains

- Screen-off is noticed within **≤ 0.5 s** (2 Hz poll). For that window the app may
  still hold `EVIOCGRAB` while the panel is dark. Harmless in practice — a dark panel
  cannot deliver a useful touch, and the keyguard only appears *after* a sleep — but
  it is a window, and calling it safe would be dishonest.
- Keyguard polling at 1 Hz while locked: ~90 ms/s of CPU, only during the lock.
- **The app still cannot own the display.** It is a co-tenant that gets out of the
  way; TASK-007/008 established that ownership is not obtainable from user space on
  this SoC generation.

## 5. A deadlock found on the device, not in the tests

First device run with the lifecycle on hung in `RESUMING` forever. Cause: I had
skipped `lv_timer_handler()` while suspended to save CPU — but the LVGL timer is what
pumps network events into the state machine, so the fresh state that ends `RESUMING`
could never arrive. Fix: keep the timers running and stop only **presenting** the
frame. The host tests could not have caught this: the machine was correct, the wiring
around it was not. Recorded because "the tests pass" is not the same as "the loop is
right".

## 6. Host tests — VERIFIED

```
PASSED (32) (65) (29) (41) (41) (61) (72) (31)     372 checks, 0 failures
```

`tests/host/test_lifecycle.c` (31 checks) covers: start suspended; resume only through
`RESUMING`; suspend on screen-off; suspend on a lock seen without a screen-off; abort
`RESUMING` on a new sleep or lock; no pending command survives; the documented
screen-only fallback; idempotency; and an exhaustive sweep of all **144**
combinations asserting that nothing is permitted outside `ACTIVE`, that `ACTIVE`
implies a usable screen, and that `RESUMING` can never be skipped.

## 7. Device evidence

**7.1 The lifecycle works for the on-path — VERIFIED**

```
evdev: exclusive grab acquired (EVIOCGRAB=1)          # port init, as before
hmi: lifecycle=on bright=/sys/class/backlight/s5p_bl/brightness
hmi: lifecycle -> RESUMING (screen=on lock=unlocked observable=1 fresh=0)
evdev: exclusive grab released                        # nothing held until proven
hmi: STATE "ON"                                       # first confirmation
hmi: lifecycle -> ACTIVE (screen=on lock=unlocked observable=1 fresh=1)
evdev: exclusive grab acquired
```

So on the real device: the backlight is readable, the keyguard is observable
(`observable=1`), `RESUMING` gates on fresh feedback, and the grab is released and
re-acquired exactly around that transition. `tx=0` in every run — no command was
published at any point.

**7.2 The old behaviour is untouched — VERIFIED**

Without the flag: `hmi: lifecycle=off`, grab taken at init, no transitions, drawing
as before. The config-driven HMI of TASK-017 is unchanged by default.

**7.3 What is NOT verified — and why**

| Item | Status |
|---|---|
| Suspend on the panel actually going dark | **NOT TESTED** |
| Suspend on the keyguard appearing | **NOT TESTED** |
| Wake → unlock → resume | **NOT TESTED** |
| `brightness == 0` while asleep | **NOT TESTED** |

Reason: 18 idle samples over 6 minutes (20 s apart) never saw the panel sleep —
brightness stayed `172`, `mPowerState=3`, `Keyguard visible=false`, while
`mScreenOffTime` climbed from 397 s to 740 s, i.e. well past the nominal 600 s
setting. The sampler was stopped once that pattern was unambiguous. Putting the panel to sleep
would require either injecting input or changing power settings, both of which this
task forbids. So the transitions are **designed and host-tested, not observed**.

This is also why the lifecycle is **opt-in** (below): an unverified detector that
suspends wrongly leaves a live process painting nothing, which looks exactly like a
crash.

## 8. Decision: opt-in, with a fallback that needs no detection

- `--lifecycle` enables it; the default is the previous behaviour.
- Documented fallback if the owner prefers none of it: stop the HMI before the screen
  timeout and restart after unlocking.
  ```bash
  make stop-hmi
  # unlock by hand
  adb shell /data/local/tmp/mqtt_hmi --config /data/local/tmp/hmi.conf --seconds 900
  ```

## 9. Owner verification procedure (2 minutes, no tooling needed)

```bash
adb shell 'cat /sys/class/backlight/s5p_bl/brightness'      # ~172 awake, expect 0 asleep
adb shell /data/local/tmp/mqtt_hmi --config /data/local/tmp/hmi.conf --lifecycle --seconds 600
```

1. Press the power button to sleep the device; wait 5 s.
2. Press it again to wake it; unlock by hand.
3. Watch the log for:
   `lifecycle -> SUSPENDED (screen=off …)` → `evdev: exclusive grab released`,
   then `lifecycle -> RESUMING (screen=on lock=unlocked …)` →
   `lifecycle -> ACTIVE …` → `evdev: exclusive grab acquired`.

Expected: during the lock the panel is Android's, not ours; after unlocking the HMI
redraws only after the relay speaks again, and the buttons are UNKNOWN until then.
If anything looks wrong, `--no-lifecycle` is not needed — just omit `--lifecycle`.

## 10. Files

```
apps/hmi/hmi_lifecycle.{c,h}   new: pure state machine (phase, gate, discards)
apps/hmi/screen_state.{c,h}    new: sysfs brightness + rate-limited keyguard read
apps/hmi/main.c                --lifecycle (opt-in), --bright, lifecycle_tick()
apps/hmi/hmi_model.{c,h}       hmi_model_invalidate()
apps/hmi/hmi_outputs.{c,h}     hmi_outputs_invalidate_all()
apps/hmi/hmi_net.{c,h}         hmi_net_cancel_command()
src/evdev_port.{c,h}           runtime EVIOCGRAB, queued-input discard
tests/probes/sleep_state/sleep_probe.c   measurement harness
tests/host/test_lifecycle.c    31 checks
docs/sleep-state.md            the measured story, the window, the fallback
Makefile, tests/README.md, docs/hmi-config.md, reports/TASK-017_*.md
```

## 11. Conclusions

1. A cheap, reliable **screen-on signal exists**: a 2 ms sysfs read, three orders of
   magnitude cheaper than `dumpsys`, readable from a shell-uid native process.
2. A **keyguard signal exists but is expensive** (84–156 ms per query) and must be
   rationed; it is affordable exactly where it matters — the resume path.
3. `popen()`/`system()` are **unusable** here because `/bin/sh` is absent; the
   interpreter has to be named explicitly.
4. The lifecycle is implemented, host-tested against 144 state combinations, and its
   on-path (`RESUMING → ACTIVE`) is verified on the device — but its **trigger
   transitions are not**, because the panel would not sleep during observation and
   the ways to force it are forbidden by the task.
5. Therefore it ships **opt-in**, with a fallback that needs no detection, rather
   than as a default that could dark the panel for reasons nobody can see.
6. A real deadlock (LVGL timers needed to feed the machine while suspended) was found
   on hardware and fixed — the kind of bug that only a device run exposes.

---

*Prepared by Hermes Agent. No root, no APK install, no power-setting change, no
reboot, no lockscreen bypass, no input injection, no automated command publishing
(`tx=0` throughout), no PLC or Node-RED change. Screen/keyguard transitions remain
HUMAN VALIDATION REQUIRED.*
