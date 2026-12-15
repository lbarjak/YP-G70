# TASK-014 – Native HMI Viewport and Lifecycle

- **Task ID:** TASK-014
- **Role:** Hermes Agent (implementation, testing, documentation)
- **Supervisor:** ChatGPT (architecture, review)
- **Date:** 2026-12-16 (CET)
- **Device:** Samsung YP-G70, `GINGERBREAD.XXKPL`, 480×800 panel, kernel 2.6.35.7
- **Repository:** https://github.com/lbarjak/YP-G70
- **Branch:** `feature/hmi-viewport` (from `feature/kexec-research`, **not merged**)
- **Report commit:** `5665a51` (the commit that introduced this report; the
  follow-up commit only replaces this placeholder with the identifier)

## 1. Objective and what this task decided

Keep the Android status bar instead of fighting it: render into a **480 × 762**
surface offset by 38 panel rows, map touch coordinates accordingly, never write
the strip in either framebuffer page, and make the coherent shadow redraw at 5 Hz
the default. Also close the boot research in the documentation (TASK-013) so that
branch of work stops attracting effort.

## 2. Safety gate — asked, not answered

TASK-014 requires owner confirmation that the real Q2 MQTT command node is
disabled **before any HMI device run or replay**. The question was asked; it timed
out without an answer. Therefore, strictly:

- **No HMI run on the device.** The HMI was built and deployed to
  `/data/local/tmp`, but never executed.
- **No replay test.** No trace was replayed.
- Device evidence below comes from the **display-only harness**
  (`apps/display_stab`, no network, no input device) and from one plain smoke-app
  run without replay (4 s, no touch, no network).
- No MQTT session was opened at all in this task, so no production topic or PLC
  could be touched.

## 3. Implementation

### 3.1 `src/viewport.{c,h}` (new)

Pure arithmetic plus a small touch state machine, free of LVGL and ioctls:

| Function | Contract |
|---|---|
| `viewport_init(v, w, h, y_offset)` | clamps `y_offset` into `[0, h-1]`, derives the surface height |
| `viewport_inside / map_y / map_x` | inside test and panel→surface mapping with clamping |
| `viewport_touch(...)` | press/leave/release decision, including the boundary release |
| `viewport_rows(...)` | panel row range for a logical flush rectangle; **never returns a row below `y_offset`** |
| `viewport_max_rows(...)` | surface height, for assertions |

### 3.2 `src/fbdev_port.{c,h}`

- New `y_offset`, `view_h`, `guard_blocks` and an embedded `struct viewport`.
- `fbdev_port_init_ex(..., y_offset)`; `fbdev_port_init_viewport()` and the old
  `fbdev_port_init()` kept as wrappers so the smoke app is untouched
  (`y_offset = 0`).
- `lv_display_create(xres, yres - y_offset)` → LVGL sees 480×762.
- Flush: the destination row is `y_offset + area->y1`; a rectangle that yields no
  visible rows is refused and counted.
- Shadow buffer sized for the surface (`xres × view_h × 4` = 1 462 080 B instead
  of 1 536 000 B).
- Present: blits rows `[y_offset, yres)` of the *displayed* page only, after the
  existing `yoffset` read, with a bounds check against the mapping.

### 3.3 `src/evdev_port.{c,h}`

- `evdev_port_set_statusbar(p, y_offset)` builds the viewport from the panel's
  own `EVIOCGABS` bounds.
- `read_cb()` routes every touch through `viewport_touch()`: a press that starts in
  the strip is dropped, a press dragged out is released at the boundary, and a
  release is always delivered once a press was — the "stuck button" failure is
  structurally impossible.
- `y_offset = 0` keeps the raw panel mapping (legacy behaviour).

### 3.4 Applications

- `apps/hmi/main.c`: defaults are now `--display shadow --refresh 5
  --statusbar 38`; `--statusbar N` (0…200) is new, `--display`/`--refresh` keep
  working, and `evdev_port_set_statusbar()` is called between port init and indev
  attach.
- `apps/display_stab/main.c`: `--statusbar N` so the display-only harness can
  exercise the viewport without touching the HMI.

### 3.5 Build and tests

`src/viewport.c` added to `SRCS` and `SHARED_OBJS`; new host test target
`build/test_viewport` wired into `make test`.

## 4. Host tests — VERIFIED

```
PASSED (32 checks, 0 failures)   evdev decoder            (unchanged)
PASSED (65 checks, 0 failures)   HMI state model          (unchanged)
PASSED (29 checks, 0 failures)   framebuffer page math    (unchanged)
PASSED (41 checks, 0 failures)   viewport                 (new)
```

The new suite covers exactly what the task named:

| Requirement | Checks |
|---|---|
| clipping | flush rectangles at the top, bottom, above and below the surface; a swept invariant over 1 000+ rectangles asserting `first_row >= 38` and `first_row + count <= 800` |
| coordinate mapping | panel 38 → surface 0, panel 799 → surface 761, strip and off-panel values clamp, x mapping 0/479/negative/overflow |
| boundary release | press inside then drag into the strip → release at surface row 0; drag off the left edge → release at x 0; release far from the press point still delivered; press in the strip never becomes a press; double press is idempotent |
| regression | the three existing suites still pass unchanged |

## 5. Device evidence — display-only, VERIFIED

Panel awake; harness run as `--mode shadow --refresh 5 --statusbar 38`.

```
display_stab: mode=shadow refresh=limited seconds=8 statusbar=38 view=480x762
fbdev: present calls=812 blits=39 skips=773 bytes=57058560
fbdev: page_switches=0 page_errors=0 guard_blocks=0
fbdev: viewport=y_offset 38 view_h=762 panel_h=800
display_stab: clean exit
```

- **39–40 blits in 8 s** at 5 Hz, `guard_blocks = 0` in every run.
- **The strip is untouched, in both pages.** Per-row hashes of panel rows 0–37
  and 800–837, taken before and after two runs: `38/38` rows sampled each time,
  **0 changed**. Repeating the run left them unchanged again.
- **`page_switches=1`** was observed in one run — the first real page flip in this
  project — and the blit followed it (no writes into the invisible page).
- **Visual confirmation** (framebuffer read-back of the visible page): the Android
  status bar is intact at rows 0–37 (battery 100 %, USB, vibrate, Wi-Fi, 22:49),
  and the harness content — border, title, `tick 36`, `phase 36`, grid, blue band
  — starts at row 38 with no overlap or corruption at the boundary.

Regression: the smoke app (`y_offset = 0`, full panel) still paints
`nonblack = 384 000 / 384 000` pixels, identical to the TASK-002 baseline.

## 6. NOT TESTED — blocked by the safety gate

| Item | Status |
|---|---|
| HMI on the device with the new defaults | **NOT TESTED** — gate unanswered |
| Touch mapping on the panel (`--statusbar 38` path) | **NOT TESTED** on device; the logic is host-tested (41 checks) and shared with the HMI |
| Boundary release with a real finger | **NOT TESTED** (host-tested only) |
| Replay-driven tap coordinates | **NOT TESTED** |
| Exit and wake behaviour | **HUMAN VALIDATION REQUIRED** (§8) |
| Physical appearance, status bar coexistence as seen by a human | **HUMAN VALIDATION REQUIRED** |

I will not claim any of these as verified.

## 7. MQTT semantics — unchanged

No file under `apps/hmi/hmi_net.c`, `hmi_model.c` or `hmi_pal.c` was modified.
Topics, payloads (`true`/`false`, `ON`/`OFF`, `online`/`offline`), QoS, the
non-retained rule, the pending timeout and the "state only from a state message"
rule are exactly as delivered in TASK-006. The default session remains unique per
run (`s<epoch>`); no production topic is referenced anywhere in the code.

## 8. Owner test commands (bounded runtime, emergency stop)

```bash
cd ~/YP-G70
make hmi && make sim && make deploy-hmi

# terminal 1 — host relay simulator, isolated session, never a production topic
./build/mqtt_relay_sim --session vp14 --state OFF --heartbeat 2 --verbose

# terminal 2 — device, 120 s bounded, defaults: shadow, 5 Hz, 38-row strip
adb shell /data/local/tmp/mqtt_hmi --session vp14 --seconds 120

# emergency stop at any time
make stop-hmi
```

**Wake test** (the 10-minute Android timeout is accepted as-is; no power settings
are touched and no wake input is injected):

```bash
adb shell /data/local/tmp/mqtt_hmi --session vp14 --seconds 900   # 15 min bound
# 1. leave the device idle until the panel sleeps (~10 min)
# 2. wake it with the power button
# 3. expected: the app is still running, its last frame is on screen below the
#    status bar, the status bar itself is intact and belongs to Android
# 4. stop with: make stop-hmi      (or tap EXIT)
```

**Exit test:**

```bash
adb shell /data/local/tmp/mqtt_hmi --session vp14 --seconds 120
# tap EXIT on the panel, then read the log tail:
#   expected: hmi: EXIT pressed -> hmi: stopping ... -> hmi: clean exit
# after exit some Android regions may stay stale until Android repaints them
# (TASK-004 finding); pressing Home forces a full redraw. This is expected,
# not a regression, and no snapshot is restored on purpose.
```

What to look for, in one sentence each: the status bar must never be overwritten
by the app; the app's own content must start immediately below it; a finger dragged
from the app area into the strip must release whatever it touched.

## 9. Exit and wake: what the code does today

- Shutdown order is unchanged: stop the network worker (which publishes nothing),
  then the input port (releases `EVIOCGRAB`), then the display. `--seconds` and
  `Ctrl-C`/EXIT all take the same path.
- On wake, the app has kept running the whole time (TASK-007 finding: the app
  keeps drawing while the panel is off). With the viewport in place those writes
  can no longer land in the status-bar rows, which is the failure mode this task
  removes.
- Nothing is restored from a snapshot on exit, by design: that would fight the
  compositor and reintroduce stale content (TASK-007 §7).

## 10. Documentation updates

- `docs/display.md` — new "Viewport" section: the 38-row reservation, the
  480×762 surface, the write guarantee, the touch rules, the defaults and the
  measured evidence.
- `docs/boot-research-conclusion.md` — **closes the boot research** (TASK-010…013)
  with the per-route reasons and the two cheap ways to reopen it (a firmware
  package, a 619 Ω UART log).
- `README.md` — points at both.
- `tests/README.md` — the new viewport test.

## 11. Limitations and uncertainty

- The strip invariance is proven by (a) construction — `viewport_rows()` cannot
  return a row below `y_offset`, and the present path refuses to blit a page slice
  that would exceed the mapping — and (b) device hashes over two runs. It is not
  proven against every possible page-flip interleaving, because flips were rare
  (one observed).
- `page_switches=1` shows flips do happen, so the `yoffset` handling added in
  TASK-007 is load-bearing, not theoretical.
- Hash comparison of the strip cannot distinguish "our app did not write it" from
  "Android repainted the identical content"; on this build the status bar clock
  only repaints on the minute, and the runs were seconds long.
- The HMI path (touch + network + viewport together) remains unexercised on the
  device until the gate is answered.
- `--statusbar` accepts 0…200; the default 38 is measured for this firmware's
  status bar, not derived from a framework API (none exists for a native app).

## 12. Commands executed

```bash
git checkout -b feature/hmi-viewport
make build hmi stab sim test
adb push build/display_stab /data/local/tmp/display_stab && adb shell chmod 755 …
adb shell '/data/local/tmp/display_stab --mode shadow --refresh 5 --statusbar 38 --seconds 8'
adb shell '/data/local/tmp/fb_dump_half --rows-at 0   --rows 38  --hashes'   # before/after
adb shell '/data/local/tmp/fb_dump_half --rows-at 800 --rows 38  --hashes'   # other page
adb shell '/data/local/tmp/fb_dump_half --rows-at 0 --rows 800 --out /data/local/tmp/vp.raw'
adb shell '/data/local/tmp/lvgl_smoke --seconds 3'                            # regression
```

No HMI execution, no replay, no MQTT connection, no root, no firmware, no system
change, no package installation, no reboot.

## 13. Conclusions

1. The viewport works: LVGL renders 480×762 starting at panel row 38, the
   framebuffer writes are offset, the shadow blit writes only the application
   rows of the displayed page, and the strip stayed byte-identical across runs in
   both pages while the harness drew below it.
2. The touch side is a tested state machine rather than an if-statement: presses in
   the strip are rejected, a press dragged out is released at the boundary, and a
   release is never swallowed — the class of bug that leaves a button stuck.
3. Shadow redraw at 5 Hz is now the HMI default, with the old flags intact and the
   smoke app's full-screen behaviour preserved (`nonblack 384000/384000`).
4. Everything that needs a finger or a network is still unverified, and is listed
   as such: the safety gate was asked and not answered, so the HMI never ran.
5. The boot research is closed in the documentation, as instructed, with the
   reasoning attached instead of an open-ended "maybe later".

---

*Prepared by Hermes Agent. No HMI device run or replay (safety gate unanswered), no
MQTT connection, no root, no firmware, no system change, no package installation,
no reboot, no PLC interaction. Physical touch, exit and wake behaviour remain
HUMAN VALIDATION REQUIRED.*
