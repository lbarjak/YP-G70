# TASK-003 – Cypress Type A Touch Decoder Correction

- **Task ID:** TASK-003
- **Role:** Hermes Agent (implementation, testing, documentation)
- **Supervisor:** ChatGPT (architecture, review)
- **Date:** 2026-12-15 (CET)
- **Device:** Samsung YP-G70 (Galaxy S WiFi 5.0), Android 2.3.6, Linux 2.6.35.7
- **Repository:** https://github.com/lbarjak/YP-G70
- **Branch:** `feature/touch-decoder-fix` (from `feature/lvgl-smoke-test`, not merged)
- **Report commit:** `5a40f97` (the commit that introduced this report; the
  follow-up commit only replaces this placeholder with the identifier)

## 1. Objective

The human run of TASK-002 confirmed the display and event delivery but reported
that **LVGL buttons do not respond**, with a `getevent` trace showing no
`BTN_TOUCH` events at all. Objective: correct the touch decoder for this Cypress
Type A device, prove the correction with regression tests and a device-level
replay, keep genuine `BTN_TOUCH` devices working, and request the human button
test — without claiming physical verification that has not happened.

Scope kept: no display ownership, power management, root, firmware, system
services or system files touched; no unrelated changes.

## 2. Human observations (supervisor-provided)

- Unlocked screen shows the LVGL UI except the Android status bar.
- Locked screen shows Android with the LVGL dynamic fields drawn over it.
- Coordinates and event counters change on touch; Android does not react while
  grabbed (so `EVIOCGRAB` works).
- **LVGL buttons do not respond.**
- Physical rendering and event delivery: verified. Button interaction: **not**
  verified.

## 3. The trace and the root cause

Verbatim capture, one single tap, application stopped (committed as
`tests/traces/cypress_type_a_single_tap.txt`):

```
0003 0035 000000ba      ABS_MT_POSITION_X = 186
0003 0036 00000255      ABS_MT_POSITION_Y = 597
0003 0032 000001cb      ABS_MT_WIDTH_MAJOR
0003 0030 0000000a      ABS_MT_TOUCH_MAJOR = 10   <- finger down
0000 0002 00000000      SYN_MT_REPORT
0000 0000 00000000      SYN_REPORT
0003 0035 000000ba
0003 0036 00000255
0003 0032 000001cb
0003 0030 00000000      ABS_MT_TOUCH_MAJOR = 0    <- finger up
0000 0002 00000000      SYN_MT_REPORT
0000 0000 00000000      SYN_REPORT
```

Two facts follow:

1. The device is a **Type A** touchscreen: no `ABS_MT_SLOT`, no
   `ABS_MT_TRACKING_ID`, one contact per frame, contact reported through
   `ABS_MT_TOUCH_MAJOR`, frames closed by `SYN_MT_REPORT` + `SYN_REPORT`.
2. The driver **advertises `BTN_TOUCH` (EVIOCGBIT bit 330 is set — measured in
   TASK-001) but never emits a single `EV_KEY` event**.

Root cause in TASK-002's decoder:

```c
} else if (ev->code == ABS_MT_TOUCH_MAJOR || ev->code == ABS_PRESSURE) {
    if (!s->have_btn_touch) {          /* <- gate */
        ... set pressed ...
    }
}
```

`have_btn_touch` came from `EVIOCGBIT`, i.e. from the *advertised* capability.
Because the panel advertises `BTN_TOUCH`, the only contact source that actually
works was disabled, and `EV_KEY/BTN_TOUCH` never arrived either: the state
machine stayed permanently released. Coordinates and counters still updated
(hence the human saw them move), but no click was ever generated.

Worse, the TASK-002 host test **encoded the bug**: it asserted
`"touch_major ignored when BTN_TOUCH exists"`. A passing test suite proved
nothing about the device. That assertion is now replaced.

## 4. Implementation

### 4.1 Contact resolution (`src/evdev_decode.c`)

State is committed **once per frame, at `SYN_REPORT`**, so a frame is handled
atomically even when it is drained in the middle of a faster loop.

```
per frame:
  BTN_TOUCH event present      -> it decides
  else contact present         -> if BTN_TOUCH was ever seen in the stream:
                                     contact == 0 releases (anti-stuck), never presses
                                  else (Type A, this device):
                                     contact > 0 presses, contact == 0 releases
  else                         -> unchanged
```

- The decision uses **observed events** (`observed_btn_touch`), never the
  advertised capability — exactly what the task requires.
- Genuine `BTN_TOUCH` devices keep working: as soon as one `BTN_TOUCH` event is
  seen, `BTN_TOUCH` owns the state and a stray non-zero contact cannot create a
  phantom press.
- A zero contact still releases in a hybrid stream, so a device that sends
  `BTN_TOUCH=1` on press and only `TOUCH_MAJOR=0` on release cannot get stuck.
- `SYN_MT_REPORT` is counted but does not commit; only `SYN_REPORT` does.

### 4.2 No lost taps (`src/evdev_port.c`)

`read_cb()` drains the whole fd in one call. A tap is press-frame + release-frame
arriving microseconds apart, so a naive "report the final state" implementation
would report `RELEASED` and the click would vanish. Implemented:

- the decoder pushes every committed frame into a 16-entry ring buffer;
- `read_cb()` delivers **one frame per call** and sets
  `data->continue_reading = evdev_frames_pending(...) > 0`, so LVGL immediately
  calls back while frames remain;
- overflow (consumer too slow) drops the **oldest** frame, never the newest
  contact, and is counted (`queue_overflow`).

`continue_reading` is honoured by LVGL 9.2 (`lv_indev_data_t::continue_reading`),
which is what makes a burst of taps produce distinct clicks instead of one.

### 4.3 Replay mode for device-level verification (`src/evdev_replay.c`)

Added `--replay FILE`: the app drives the *same* decoder and the *same* LVGL
event loop from a recorded `getevent` trace instead of the device, at 8 ms per
event, without opening `/dev/input/event5` and without taking `EVIOCGRAB`.
It is a verification aid, documented as such; it is not used in normal runs.

This turns "the unit test passes" into "this recorded tap actually activates
this button on the device" — see §5.3.

### 4.4 UI diagnostics

The status line and the new hint line now expose what the decoder sees:
`touch x,y abs=.. key=.. frm=.. grab:on` and
`grab:on contact:yes btn_touch_events:no`. During the failed TASK-002 run both
the capability and the reality looked identical; now the difference is on
screen.

## 5. Tests and results

### 5.1 Host unit test (VERIFIED)

`make test` → **PASSED (32 checks, 0 failures)**. New and changed coverage:

| Group | What is asserted |
|---|---|
| Verbatim trace replay | 12 events parsed, `observed_btn_touch == 0` (capability lies), contact via `TOUCH_MAJOR`, 2 frames committed, 1 press + 1 release, position `(186,597)`, consumer sees press then release |
| Movement while held | no extra presses, position follows the drag, every intermediate frame preserved in the queue |
| Rapid taps | 3 taps in one drain → 3 presses, 6 frames delivered in press/release order, none collapsed |
| Spurious release | release without a press is ignored |
| Genuine `BTN_TOUCH` | press/release via `BTN_TOUCH`, contact cannot press once `BTN_TOUCH` is in use, `observed_btn_touch` recorded |
| Hybrid safety | zero contact releases even with `BTN_TOUCH` in use |
| Queue overflow | capped at 16, overflow counted, newest frame survives |
| Clamping / unrelated | ADS bounds clamp, non-contact codes ignored |

The old assertion that encoded the bug is gone.

### 5.2 Build and static behaviour (VERIFIED)

- `make build` clean, 1 053 792 B static binary (was 988 248 B; +65 kB for the
  replay parser and diagnostics), no warnings.
- Normal device run (`--seconds 4`): capability probe, `EVIOCGRAB(1)` acquired,
  clean exit, `exclusive grab released`, `grab_was_held=1`, no leftover process.

### 5.3 Device-level replay (VERIFIED, logic only)

Two synthesized taps at the PRESS ME centre `(240,260)`, same protocol shape as
the capture (`tests/traces/cypress_type_a_button_taps_generated.txt`):

```
evdev: REPLAY mode from /data/local/tmp/button_taps.txt (device not opened, no grab)
replay: frame 1 press at (240,260)
replay: frame 2 release at (240,260)
ui: PRESS ME #1
replay: frame 3 press at (240,260)
replay: frame 4 release at (240,260)
ui: PRESS ME #2
lvgl_smoke: stopping (reason=timeout), presses=2
evdev: events abs=16 key=0 syn=8 frames=4 presses=2 releases=2 queue_overflow=0
```

Framebuffer read-back after that run shows `presses: 2` and
`grab:off contact:yes btn_touch_events:no`; the button is rendered normally, not
stuck pressed. Replaying the **verbatim** capture instead gives
`press 1/release 1` at `(186,597)` and `presses=0` — correct, because that point
is not on a button.

### 5.4 Physical test (HUMAN VALIDATION REQUIRED)

| # | Check | Status |
|---|---|---|
| 1 | Buttons react to a real finger | HUMAN VALIDATION REQUIRED |
| 2 | Press counter increments once per tap | HUMAN VALIDATION REQUIRED (logic proven by §5.3) |
| 3 | Coordinates match the touch point | HUMAN VALIDATION REQUIRED |
| 4 | `contact:yes btn_touch_events:no` on a real tap | HUMAN VALIDATION REQUIRED (predicted by the trace) |
| 5 | RESET / EXIT from the UI | HUMAN VALIDATION REQUIRED |

## 6. Errors and limitations

1. **The TASK-002 test suite asserted the buggy behaviour** ("touch_major
   ignored when BTN_TOUCH exists"). This is the main process lesson: a test that
   encodes an assumption from the capability set can lock in a defect. It is
   replaced by trace-driven tests.
2. **Single-finger only.** Type A has no tracking IDs, so this decoder tracks
   one contact per frame; a second finger overwrites the first. No pinch, no
   gesture, no real multi-touch release logic. Documented, not implemented — the
   task explicitly keeps the scope single-finger.
3. **Contact is a scalar, not a state machine.** Cypress reports contact as
   `ABS_MT_TOUCH_MAJOR` (10 while down). The decoder treats "non-zero" as
   contact, so a driver glitch that emits a non-zero value without a real touch
   would show as a press. Nothing better is available without tracking IDs.
4. **`ABS_MT_WIDTH_MAJOR` is ignored** (it is constant `0x1cb` in the trace and
   carries no contact information).
5. **Replay mode bypasses the hardware.** It proves decoder + LVGL integration,
   not the digitiser; it also does not exercise `EVIOCGRAB`, because it never
   opens the device. Keep the two apart when reading the results.
6. **Queue depth 16** bounds how many frames can be pending between two LVGL
   read callbacks. At 8 ms/event replay pacing and 30 ms refresh that is far
   more than enough; with a much faster real stream, overflow is counted rather
   than silent.
7. **Locked-screen overlay** (Android UI visible under the LVGL fields when
   locked) is a display-ownership phenomenon from TASK-002, out of scope here
   and unchanged.

## 7. Files created or modified

Created: `src/evdev_replay.c`, `src/evdev_replay.h`,
`tests/traces/cypress_type_a_single_tap.txt` (verbatim capture),
`tests/traces/cypress_type_a_button_taps_generated.txt` (synthesized),
this report.

Modified: `src/evdev_decode.c`, `src/evdev_decode.h` (Type A contact resolution,
frame commit at `SYN_REPORT`, frame queue), `src/evdev_port.c`,
`src/evdev_port.h` (one frame per callback + `continue_reading`, replay mode,
capability-vs-reality diagnostics), `src/main.c` (`--replay`, status/hint lines),
`Makefile` (new source), `tests/host/test_evdev_decode.c` (rewritten, 32 checks),
`tests/README.md`, `docs/visual-test.md` (replay section, new status line).

Unchanged: `hello.c`, `draw.c`, `mmap_test.c`, display/power code, LVGL pin.

## 8. Human test command

```bash
cd ~/YP-G70 && make deploy
adb shell /data/local/tmp/lvgl_smoke --seconds 120
```

Then tap **PRESS ME** a few times, tap **RESET**, tap **EXIT**. Expected:
`presses:` increments once per tap, the button highlights while the finger is
down, the bottom lines show `contact:yes  btn_touch_events:no`, and EXIT prints
`evdev: exclusive grab released` / `lvgl_smoke: clean exit, grab_was_held=1`.

Emergency stop (unchanged): `make stop`, or `adb shell kill -9 <pid>`.

## 9. Conclusions

1. The reported failure had a single, provable cause: the decoder trusted the
   advertised `BTN_TOUCH` capability and therefore ignored the only contact
   source this Cypress panel actually sends.
2. The fix is verified at three levels: the verbatim trace in a host unit test
   (32 checks), a device-level replay that produces real LVGL clicks and a
   framebuffer showing `presses: 2`, and a normal device run with clean grab
   handling. What remains unverified is the digitiser itself — the human tap.
3. Genuine `BTN_TOUCH` devices are preserved, and the hybrid case cannot stick.
4. Test discipline improved: the suite is now driven by a recorded byte
   sequence from the hardware instead of by an assumption about capabilities.

## 10. Proposed next steps

- **Human retest** (§8) to replace §5.4 rows 1–5 with observations.
- If the retest passes, the natural follow-up is what TASK-002 already flagged:
  display ownership/coexistence (the locked-screen overlay), now measured
  against a working UI.
- Multi-touch remains explicitly out of scope until a device that needs it
  appears; the Type A limitation is documented in the decoder.

---

*Prepared by Hermes Agent. No root, no system modification, no display or power
management changes. Physical button behaviour is not claimed as verified.*
