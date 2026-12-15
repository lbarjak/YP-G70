# Visual and touch test procedure (human required)

The application can be verified from the host for everything except two things:
whether the pixels are **visible on the panel**, and whether a **finger press**
reaches the UI. Both need a person in front of the device. This document is the
exact procedure, including how to stop the application when nothing works.

Prerequisites: device connected over ADB (`adb devices` shows it), branch
checked out, `make build` run once.

---

## 1. Start

```bash
cd ~/YP-G70
make deploy                 # push build/lvgl_smoke and build/fbdump
adb shell /data/local/tmp/lvgl_smoke --seconds 60
```

Recommended for the first look: a bounded run (`--seconds 60`) so the process
cannot be left behind. Wake the panel **first** (press the power key on the
device) — the application cannot wake it (see §5).

Alternative with the Makefile:

```bash
make run                    # runs until EXIT / Ctrl-C / emergency stop
make run-timed RUN_SECONDS=60
```

`make run` leaves the terminal attached to the remote process; `Ctrl-C` reaches
it as `SIGINT`, which is handled and results in a clean shutdown.

## 2. What should be on screen (480 × 800, dark background)

```
Samsung YP-G70 - Native Linux          <- header
LVGL 9.2.2  |  s3cfb  480x800 bpp32    <- library version + probed fb geometry
uptime: 00:00:12                        <- increments once per second
+----------------------------------+
|            PRESS ME              |    <- 360 x 220 blue button
+----------------------------------+
presses: 0                              <- increments per press
[ RESET ]                  [ EXIT ]
touch 240,260  abs=.. key=.. frm=..  grab:on
grab:on  contact:yes  btn_touch_events:no
```

## 3. What to check and report back

1. **Visibility** — is the UI crisp, correctly coloured, not shifted or
   torn/garbled? (A horizontally shifted image would mean a stride bug.)
2. **Uptime** — does the counter advance roughly once per second?
3. **PRESS ME** — does each touch increment `presses:` exactly once? Does the
   button show its pressed state while the finger is down?
4. **Touch coordinates** — the status line should track the finger. Touching
   near the top-left corner should read roughly `0,0`, near the bottom-right
   roughly `479,799`.
5. **RESET** — does the counter return to 0?
6. **EXIT** — does the application leave cleanly? The terminal should print
   `evdev: exclusive grab released` and `lvgl_smoke: clean exit, grab_was_held=1`.
7. **Touch protocol line** — `contact:yes` means contact arrived through
   `ABS_MT_TOUCH_MAJOR`, `btn_touch_events:no` means the panel advertised
   `BTN_TOUCH` but never emitted it (the TASK-003 finding). A press must show
   `PRESSURE`-free but working buttons; `presses:` must still count.
8. **Exclusivity** — with `exclusive grab: on`, touching the panel must *not*
   operate Android underneath (no launcher scrolling, no app opening).
9. **Android coexistence** — after `EXIT`, does the Android UI come back by
   itself, or does the last drawn frame stay until you touch the panel?

Anything from 1–9 that you cannot confirm stays **HUMAN VALIDATION REQUIRED** in
the report; nothing about the panel is claimed as verified without it.

## 4. Replay a recorded tap (no finger needed)

A real tap can be recorded with `getevent` and replayed through the same decoder
and the same LVGL event loop. This is how the TASK-003 fix was proven on the
device before any human retest:

```bash
adb push tests/traces/cypress_type_a_button_taps_generated.txt /data/local/tmp/button_taps.txt
adb shell /data/local/tmp/lvgl_smoke --seconds 5 --replay /data/local/tmp/button_taps.txt
# expect: replay: frame 1 press at (240,260) ... ui: PRESS ME #1 ... #2
```

Replay mode does not open the touchscreen and takes no `EVIOCGRAB` (there is
nothing to grab), so it is safe to run any time. Use it to check the UI logic;
it says nothing about the digitiser.

Recording a fresh trace for a bug report:

```bash
adb shell getevent -t /dev/input/event5     # tap the panel, Ctrl-C, save the text
```

## 5. Stop

### Normal
* tap **EXIT** on the device, or
* `Ctrl-C` in the `make run` terminal, or
* let `--seconds N` expire.

In all three cases the process prints the counters, releases `EVIOCGRAB`,
unmaps the framebuffer, removes the pid file, exits 0.

### Emergency stop over ADB (no terminal on the device, no buttons)

The application writes its PID to `/data/local/tmp/lvgl_smoke.pid` at start-up.

```bash
# preferred: package target, reads the pid file and sends SIGTERM
make stop

# equivalent by hand
PID=$(adb shell cat /data/local/tmp/lvgl_smoke.pid | tr -d '\r\n')
adb shell kill -15 "$PID"

# last resort, if the pid file is gone or the process ignores SIGTERM
adb shell ps                     # Android 2.3 has no pidof/grep: read the list
adb shell kill -9 <pid>
```

**Use the numeric signal.** Android 2.3's `kill` does not understand `-TERM`
and exits 0 without signalling anything — the process keeps running and it looks
like a hang. `kill -15` works (this cost one debugging cycle during TASK-002 and
is why `make stop` uses it).

**Why `kill -9` is safe here:** `EVIOCGRAB` is released by the kernel when the
last file descriptor for the device is closed, and the kernel closes every
descriptor when the process dies — including `SIGKILL`. A force-killed run can
therefore never leave the touchscreen locked to a dead process. The only
residue is a stale pid file, which the next start overwrites.

Verify that the touchscreen is free again: the Android UI must respond to touch.

## 6. Known limitations (measured, not assumed)

* **The panel must be awake before start.** `/sys/class/backlight/s5p_bl/brightness`
  is `system:system 0644`; the ADB shell user cannot write it, and
  `input keyevent 26/82` does not wake a blanked panel. The application leaves
  display power to the Android framework, as the project rules require.
* **The panel may dim/blank during a long run.** Android's power manager
  (`mDimDelay=20000`, `mScreenOffDelay=7000`, see `dumpsys power`) resets its
  idle timer on framework-visible input. While the app holds `EVIOCGRAB`, the
  framework sees no touches, so it may blank the panel mid-test. The app keeps
  running and its uptime/programme logs continue. Two workarounds:
  * short runs (≤ 30 s) right after waking the panel, or
  * `adb shell /data/local/tmp/lvgl_smoke --no-grab` — the framework still gets
    the touches (so the screen stays awake) and the app receives them too. The
    trade-off: touches also act on the Android UI behind the app.
* **Nothing is visible from the host.** Everything in §3 is a human
  observation; the host-side checks (`make verify`) only prove what is in the
  framebuffer memory, which is why both are recorded separately in the report.
