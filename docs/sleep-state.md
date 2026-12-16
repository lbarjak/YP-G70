# Sleep, screen power and the keyguard

What a native shell-uid process can actually observe on this device, what it costs,
and what the HMI does about it. Measured on the unit, read-only, no root.

## The three candidate signals

| Question | Interface | Cost per sample | Verdict |
|---|---|---|---|
| Is the panel lit? | `/sys/class/backlight/s5p_bl/brightness` (and `actual_brightness`) | **median 2.2 ms**, n=18 (no fork) | cheap enough to poll continuously |
| Screen/display state | `dumpsys power` → `mPowerState`, `mScreenOffTime` | **median 61.6 ms**, n=18 (fork + exec + parse) | too expensive to poll at 1 Hz |
| Is the keyguard up? | `dumpsys window` → the Keyguard window's `visible=` | **median 86.7 ms**, n=18 | only affordable on the resume path |

Numbers are from `tests/probes/sleep_state/sleep_probe`, which times each mechanism
around its own clock and prints one CSV row per sample.

### The trap that decides the design

`popen()` and `system()` **do not work** from a native binary on this image: both
hard-code `/bin/sh`, and this device only has `/system/bin/sh`. `popen()` returns
NULL immediately with nothing in `errno` to explain it — the first probe version
reported every `dumpsys` call as a failure for that reason. Any native program that
shells out must `execl("/system/bin/sh", "sh", "-c", …)` explicitly.

This also means the expensive signal is expensive *twice*: you pay for a fork/exec
and for the binder round trip inside `dumpsys`.

## What the HMI does (TASK-018)

A three-state lifecycle, implemented in `apps/hmi/hmi_lifecycle.c` as a pure state
machine and driven by `apps/hmi/screen_state.c`:

```
ACTIVE --screen off--> SUSPENDED      stops drawing, releases EVIOCGRAB,
ACTIVE --locked------> SUSPENDED      drops queued touches and the pending command
SUSPENDED --on+unlocked--> RESUMING   still no drawing, still no grab, still no commands
RESUMING --fresh state--> ACTIVE      regrabs, redraws, re-enables
RESUMING --off|locked--> SUSPENDED    fail closed again
```

Rules that make it fail closed rather than convenient:

- **A released grab is the point.** While the app holds `EVIOCGRAB`, the keyguard
  cannot receive the touches it needs to be unlocked. Releasing it on suspend is
  what keeps the device usable after a sleep.
- **Unknown is not permission.** An unreadable backlight or an unreadable keyguard
  keeps the app suspended. There is one documented exception: if the keyguard has
  never been observable at all on a platform, the screen state alone drives the
  machine and the log says so.
- **Nothing survives a suspension.** Queued touch events are drained, the decoder's
  half-frame is discarded, a queued command is cancelled, and every wired output is
  invalidated (`hmi_model_invalidate`) so that commands stay disabled until the
  relay publishes a **new** state.
- **No drawing while suspended**, including LVGL timers: the main loop idles at
  10 Hz instead of rendering, so the panel belongs to the keyguard or to the dark.

### The window that remains

Screen-off is detected by polling the backlight every **0.5 s**. Between the panel
going dark and the poll noticing it, the app may still hold the grab for up to
~0.5 s. That window is harmless in practice because a dark panel cannot deliver a
useful touch and the keyguard only appears *after* a sleep — but it is a window, and
it is stated rather than papered over.

The keyguard is polled **once per second, and only while the panel is on**. During a
lock that is ~90 ms/s (~9 % CPU) while the app is doing nothing else; while the
device is asleep the cost is the 2 ms brightness read twice a second.

What the lifecycle still cannot do: guarantee that the compositor and the keyguard
own the panel. It is a well-behaved co-tenant that gets out of the way — not an
owner. (TASK-007/008 established that ownership is not obtainable from user space on
this SoC generation.)

## Running it

**Opt-in, deliberately.** The lifecycle is off unless `--lifecycle` is passed, because
its transitions have not yet been validated on this device (see
`reports/TASK-018_sleep_investigation.md` §7): a detector that suspends wrongly leaves
a live process painting nothing, which looks exactly like a crash. Until an owner has
watched a sleep/wake cycle with it on, the default stays the previous behaviour.

```bash
# lifecycle enabled (opt-in): suspends on screen-off/lock
adb shell /data/local/tmp/mqtt_hmi --config /data/local/tmp/hmi.conf --lifecycle --seconds 900

# default: previous behaviour, keeps drawing and holding the grab through sleep
adb shell /data/local/tmp/mqtt_hmi --config /data/local/tmp/hmi.conf --seconds 900

# another panel, or a different kernel's backlight node
adb shell /data/local/tmp/mqtt_hmi --config /data/local/tmp/hmi.conf --bright /sys/class/backlight/other/brightness
```

Log lines to look for:

```
hmi: lifecycle=on bright=/sys/class/backlight/s5p_bl/brightness
hmi: lifecycle -> SUSPENDED (screen=off lock=unknown observable=1 fresh=0)
evdev: exclusive grab released
hmi: lifecycle -> RESUMING (screen=on lock=unlocked observable=1 fresh=0)
hmi: lifecycle -> ACTIVE (screen=on lock=unlocked observable=1 fresh=1)
evdev: exclusive grab acquired
```

## If it misfires

`--no-lifecycle` restores the previous behaviour exactly, and the simplest fallback
is to stop the HMI before the screen timeout and start it again after unlocking:

```bash
make stop-hmi
# unlock by hand
adb shell /data/local/tmp/mqtt_hmi --config /data/local/tmp/hmi.conf --seconds 900
```

That fallback needs no detection at all, which is why it is documented even though
the lifecycle exists: a mechanism that cannot be verified on the spot should always
have a way around it.
