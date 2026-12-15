# TASK-007 – Display Stabilization

- **Task ID:** TASK-007
- **Role:** Hermes Agent (implementation, measurement, documentation)
- **Supervisor:** ChatGPT (architecture, review)
- **Date:** 2026-12-15/16 (CET)
- **Device:** Samsung YP-G70, Android 2.3.6 (API 10), Linux 2.6.35.7, `armeabi-v7a`
- **Repository:** https://github.com/lbarjak/YP-G70
- **Branch:** `feature/display-stabilization` (from `feature/mqtt-hmi`, **not merged**)
- **Report commit:** `297ea96` (the commit that introduced this report; the
  follow-up commit only replaces this placeholder with the identifier)

## 1. Objective

Make the native framebuffer path produce coherent frames and correct page
writes, measure what that costs, and state plainly what it does **not** fix.
Display ownership is unresolved; this task is a mitigation study, not a
takeover.

Owner validation recorded afterwards (TASK-008): `reports/TASK-007_validation_addendum.md`
— the gate is now **closed** and the HMI shadow path was validated by the owner
(eight toggles, zero timeouts, shadow at 5 Hz, clean exit).

## 2. Safety gate

TASK-007 requires owner confirmation that real PLC MQTT command input is
disabled before any HMI or replay test. **The question was asked and was not
answered** (the request timed out). Consequences, applied strictly:

- **No HMI run on the device.** The HMI was modified (display flags only), built
  and linked, but never executed. Nothing was published by it.
- **No replay-driven test.** No touch trace was replayed.
- All device measurements below come from `apps/display_stab/`, a harness that
  opens no input device and does no networking at all.
- The plain smoke app was run without replay (4 s, no touch, no network) to check
  that the rewritten `fbdev_port.c` did not regress drawing.

No PLC, Node-RED or broker change was made; no demo session was used; no MQTT
session was opened in this task.

## 3. Human validation record (owner-reported, not agent-verified)

Recorded as given by the supervisor, because the agent cannot observe the panel:

- Physical test with the simulated relay: ON → OFF → ON, **zero timeouts**.
- Real PLC `Q2`: ON → OFF confirmed by the owner **and** by the HMI log.
- EXIT and the `EVIOCGRAB` release succeeded (the touchscreen returned to Android).
- After exit the **visible labels were stale** — the last native frame stayed on
  the panel in places, which is the defect this task addresses.
- Display ownership was left **unresolved**, as expected.

These are the owner's observations. They are not claimed as agent-verified.

## 4. Inspection: flush, stride, yoffset, page flips, invalidation

Read before changing anything (`src/fbdev_port.c`, `src/main.c`,
`reports/TASK-004_display_investigation.md`):

| Aspect | Finding |
|---|---|
| Flush path | LVGL `LV_DISPLAY_RENDER_MODE_PARTIAL`, 480 × 80 rows, flush callback copies the area row by row |
| Stride | destination stride taken from `FINFO.line_length` (1920), source stride computed from the area width — correct, but the row copy had no bounds handling for a shrunk window |
| yoffset | **ignored**: every flush wrote to `area->y1 + row`, i.e. always page 0, whatever the driver was scanning out |
| Page flips | `FBIOPAN_DISPLAY` never used (mutating ioctl, not approved); the driver exposes `yoffset` through `FBIOGET_VSCREENINFO` |
| LVGL invalidation | full-screen invalidate at start, then damage-only; a partial flush means the panel can show areas rendered at different times |
| Restoration | none; the app unmaps and closes, Android repaints only what it damages |

Measured on the device: `yres_virtual=1600` (two pages), `stride=1920`,
page = **1 536 000 bytes**, `yoffset=0` in **every** run of this task
(`page_switches=0`, `page_errors=0`). So the driver did not actually flip while
we ran: the yoffset handling below is latent-bug closure, not the cure for an
observed failure.

## 5. Implementation

### 5.1 `src/fbdev_page.{h,c}` (new)

Pure arithmetic, no LVGL, no ioctls — so it is unit tested on the host:

- `fbdev_page_count()` — pages exposed by the driver, never 0.
- `fbdev_page_offset()` — byte offset of the page named by `yoffset`, or
  `SIZE_MAX` when it is not a whole page inside the mapping (a half-page
  `yoffset`, one past the end, or more than `smem_len`). Callers must never guess.
- `fbdev_clip()` — rectangle clipping to the visible area.
- `fbdev_copy_rows()` — row copy with destination clipping, explicit source and
  destination strides.

### 5.2 `src/fbdev_port.{h,c}` (rewritten, API extended)

- Two modes: `FBDEV_MODE_DIRECT` (legacy, default) and `FBDEV_MODE_SHADOW`.
- `yoffset` is now honoured in **both** modes: the page offset is derived per
  flush/present, validated against `smem_len`, and a page change is counted.
  An unusable `yoffset` never triggers a write outside the mapping.
- Shadow mode: a 1.5 MB full-frame buffer; flushes composite into it;
  `fbdev_port_present()` copies the frame into the displayed page, honouring
  `--refresh` (0 = event driven). One memcpy per frame when
  `line_length == xres*4`, a row loop otherwise.
- Instrumentation: flush calls/bytes, presents/blits/skips, blit bytes, average
  and max blit time, page switches, page errors (`fbdev_port_stats()`).
- `fbdev_port_init()` kept as a wrapper so existing callers are unchanged; the
  smoke app therefore still runs in direct mode.

### 5.3 `apps/display_stab/` (new harness)

Renders a hostile pattern (full-width band sweeping the screen at 30 Hz, static
hairline grid every 40 px, counters) through the real LVGL pipeline and the real
port. Flags: `--mode direct|shadow`, `--refresh event|1|5|10`, `--seconds`,
`--buf-lines`, `--fb`, `--pidfile`. It prints wall time, loops, presents,
**process CPU** (from `/proc/self/stat`), blit average/max, frames per second and
the port counters. No network, no input device.

### 5.4 `apps/hmi/main.c` (additive only)

`--display direct|shadow` and `--refresh event|N` are passed to
`fbdev_port_init_ex()`, and `fbdev_port_present()` is called from the loop (a
no-op in direct mode). Default behaviour is unchanged; MQTT logic untouched.
**Device-tested: no** (safety gate, §2).

### 5.5 `Makefile`

`stab`, `deploy-stab`, `run-stab` (`SHADOW=0`, `HZ=N`, `SECONDS=N`),
`stop-stab`; the page unit test added to `test`; `PAGE_OBJ` added to the smoke,
HMI and harness link lines.

## 6. Measurements (device, 10 s runs)

Harness animation 30 Hz, panel bright and on during the artifact tests.

| mode | CPU (% of one core) | frames/s | blit avg | blit max | flush bytes |
|---|---|---|---|---|---|
| direct (legacy) | 32.1 | – | – | – | 38.9 MB |
| shadow, event driven | 60.2 | 25.1 | 14.0 ms | 37.9 ms | 33.0 MB |
| shadow, 10 Hz | 46.0 | 9.7 | 15.3 ms | 45.6 ms | 37.3 MB |
| shadow, 5 Hz | 38.3 | 4.9 | 15.7 ms | 42.2 ms | 37.6 MB |
| shadow, 1 Hz | 33.0 | 1.0 | 15.2 ms | 17.4 ms | 38.9 MB |

Reading:

- The blit dominates: 14–16 ms per 1.5 MB frame ⇒ ~95–110 MB/s, **not** memory
  bandwidth limited by the SoC but by contention — the very same copy measured
  **6.5 ms** as the first, isolated blit of a run.
- At 1 Hz shadow mode costs 0.9 pp CPU over the legacy path; at 25 Hz it doubles
  the CPU of the whole application.
- The 30 Hz, full-width moving band is deliberately expensive; the TASK-006 HMI
  at a 100 ms timer invalidates far less and is not representative.

## 7. Artifacts (readback evidence)

1. **Coherent frame after exit** (shadow, 5 Hz): a single blue band, hairline
   grid continuous across all 480 columns, legible labels, no Android content —
   pixels composed from one buffer.
2. **Mixed frame, 20 s later**: 228 of 800 rows changed; the changes were exactly
   the Android status bar (rows 0–37) and the lock-screen clock block
   (rows ~520–760), which appeared *inside* the harness frame. Rows 38–519 kept
   the harness content.
3. **Full takeover** (observed during a longer idle period, panel woken): the
   framework replaced the entire screen with the keyguard (status bar 21:15,
   "Swipe screen to unlock", clock, "Charged").

Evidence 2 and 3 are the measurement that matters: **the mitigation loses the
panel to the compositor**, region by region and eventually entirely. Full-frame
redraw fixes our own frames, not ownership.

Not measured: within-run tearing. A readback of the page takes ~14 ms itself, so
it cannot sample a ~15 ms frame atomically; any "tearing" it reported would be its
own. The coherence claim for shadow mode rests on construction (one memcpy from
one buffer), not on a sampled frame.

## 8. Test results

`make test`, host, after the changes:

```
PASSED (32 checks, 0 failures)   evdev decoder          (unchanged)
PASSED (65 checks, 0 failures)   HMI state model        (unchanged)
PASSED (29 checks, 0 failures)   framebuffer page math  (new)
```

The new suite covers: 2-page and 1-page devices, page offset 0 and 800
(1 536 000 bytes), rejection of a half-page yoffset, of an offset past the
virtual area and of a page that would not fit in mapped memory, clipping to the
last pixel, off-screen and inverted rectangles, row copies at the right/left/
bottom edges, zero-width areas, and per-row stride handling (the failure mode
where every row after the first is shifted).

Regression check on the device: smoke app, direct mode, 4 s —
`nonblack = 384 000 / 384 000` pixels, identical to the TASK-002 baseline.

| Item | Status |
|---|---|
| Page arithmetic, clipping, row copy | **VERIFIED** (host tests) |
| Coherent frame from shadow buffer | **VERIFIED** (device, readback §7.1) |
| CPU/redraw cost per mode and rate | **VERIFIED** (device, §6) |
| `yoffset` page selection | **VERIFIED** in the sense that it is now read, validated and used; no page flip was observed to exercise it (`page_switches=0`) |
| Existing smoke app unaffected | **VERIFIED** (device pixel count) |
| HMI with `--display shadow` | **NOT TESTED** — safety gate (§2) |
| Any MQTT/replay test | **NOT TESTED** — safety gate (§2) |
| Panel appearance, tearing as seen by a human | **HUMAN VALIDATION REQUIRED** |

## 9. APK feasibility study (design only — nothing built, nothing installed)

Goal: a minimal fullscreen companion `Activity` that removes the status bar,
holds the panel awake and can be finished to force a full redraw.

Host toolchain, checked: `adb` and `javac 25.0.5.1` exist; **`aapt`, `aapt2`,
`dx`, `d8`, `apksigner`, `zipalign` and `android.jar` are all absent**, and
`/usr/lib/android-sdk` contains only `platform-tools`. Device is API 10.

So an APK **cannot be produced on this host today**. Options, in order of cost:

1. Install the Android SDK command-line tools plus `build-tools;30.0.3` and
   `platforms;android-10` (needs package installation — **approval required**).
   Then: `d8 --min-api 10`, `aapt package`, `apksigner`, `adb install`.
   Risk: `d8` from a modern build-tools targeting API 10 still works for a
   trivial activity, but desugaring must be off.
2. Build with an older SDK (build-tools 25.x + platform-10), same flow, fewer
   version questions.
3. Hand-craft the APK (binary `AndroidManifest.xml` + a DEX by hand): rejected as
   disproportionate.

Design of the component itself (for when a toolchain exists):

- One `Activity`, `Theme.NoTitleBar.Fullscreen`, no content view; an opaque
  background so the compositor has something cheap to compose.
- `WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON` (or
  `SCREEN_BRIGHT_WAKE_LOCK`) held for the session — the only non-root way to keep
  the panel awake.
- Handover: the Activity is started, prints "ready" (log or a marker file in
  `/data/local/tmp`), the native HMI starts behind it and draws; on exit the
  Activity is finished, which forces the framework to repaint the screen — the
  clean, sanctioned counterpart to "restore a stale snapshot".
- Still not ownership: the compositor remains in charge of the panel; the win is
  that it stops drawing the status bar and stops dimming.

## 10. Files created or modified

Created: `src/fbdev_page.{h,c}`, `apps/display_stab/main.c`,
`tests/host/test_fbdev_page.c`, `docs/display.md`, this report.

Modified: `src/fbdev_port.{h,c}` (two modes, page handling, instrumentation),
`apps/hmi/main.c` (display CLI flags + present call, additive),
`Makefile` (harness targets, page object, new host test).

Unchanged: `src/main.c` (smoke UI), `config/lv_conf.h`, MQTT code and topics,
all probes, LVGL and MQTT-C pins.

## 11. Errors encountered and fixed

1. **Segfault in the harness**: `fbdev_port_init_ex()` (which calls
   `lv_display_create`) was called before `lv_init()`. Fixed by initialising LVGL
   first.
2. **Undefined `fbdev_page_*` at link time** for the smoke app and the HMI: the
   new object was only in the harness link line. Added `PAGE_OBJ` to all three.
3. **LVGL timers frozen** (`lv_timer_handler: It seems lv_tick_inc() is not
   called`): the harness had no tick source. Added `lv_tick_set_cb()` like the
   other applications. Before the fix a 10 s run produced 1 frame; the report
   numbers are all post-fix.
4. `pkill -x mqtt_relay_sim` in a previous task matched the shell running it;
   noted so it is not repeated.

## 12. Limitations

- No vsync, no page flip, no mode change: composition tearing is removed, scan-out
  tearing is not.
- The blit is slow because the framebuffer memory is shared with the display
  controller and the compositor; nothing in user space changes that.
- 1.5 MB extra RAM for shadow mode — roughly 10 % of the free memory measured in
  TASK-002. Direct mode is unaffected.
- Coherence is claimed by construction, not by sampling (see §7).
- HMI integration is compiled but not device-verified.
- Android's damage pattern was measured only while the panel was awake and the
  keyguard visible; it is not a general damage-rate model.

## 13. Human test commands (bounded runtime, emergency stop)

Display harness — no network, no input, safe at any time:

```bash
cd ~/YP-G70
make stab && make deploy-stab
make run-stab SECONDS=15             # shadow, event driven
make run-stab SECONDS=15 SHADOW=0    # legacy direct, for comparison
make run-stab SECONDS=20 HZ=5        # shadow, 5 Hz
make stop-stab                       # emergency stop (pid file)

# watch what the panel does after the app exits, without touching the device:
adb shell /data/local/tmp/fb_dump_half --rows-at 0 --rows 800 --out /data/local/tmp/f.raw
adb pull /data/local/tmp/f.raw build/f.raw && python3 tools/raw_to_png.py build/f.raw build/f.png
```

What the human should look for: one band, no broken grid lines, and whether
Android's status bar or clock appears over the pattern (it will).

HMI with shadow mode (needs the safety gate answered first):

```bash
make deploy-hmi
adb shell /data/local/tmp/mqtt_hmi --session <fresh> --display shadow --refresh 5 --seconds 60
make stop-hmi
```

## 14. Conclusions

1. The framebuffer port no longer ignores `yoffset`: page selection is derived
   from the driver, validated against the mapping, and counted. On this device the
   driver did not flip during our runs, so the change closes a latent bug rather
   than a live one.
2. Opt-in full-frame redraw from a coherent shadow buffer works and is cheap at
   low rates: **+0.9 pp CPU at 1 Hz, +6.2 pp at 5 Hz**, against **+28 pp at 25 Hz**.
3. The real cost is the 14–16 ms full-frame copy, in contention with scan-out and
   the compositor — not the rendering.
4. **Mitigation ≠ ownership.** Pixel evidence shows Android drawing its status bar
   and clock into our frame within 20 s, and replacing the whole screen when the
   keyguard composes. No amount of redrawing changes who owns the panel.
5. An APK-based companion is the only non-root path to fullscreen and keep-awake,
   and it is **blocked on toolchain installation**, not on design.

## 15. Proposed next steps

1. **Decide the ownership route:** approve the APK toolchain (option 1 or 2 in
   §9) or accept mitigation-only operation. This decision gates everything else.
2. If mitigation is accepted: wire `--display shadow --refresh 5` into the HMI
   default for the reference run and re-measure with the HMI's real invalidation
   pattern (expected far cheaper than the 30 Hz harness).
3. If the APK is approved: build the minimal activity of §9, no wake locks beyond
   `FLAG_KEEP_SCREEN_ON`, and measure the status bar and dimming effects.
4. Re-run the damage measurement with the panel awake over several minutes to
   turn the two spot observations of §7 into a rate.
5. Answer the safety gate so the HMI end-to-end run can be completed.

---

*Prepared by Hermes Agent. No root, no packages installed, no APK built or
installed, no input injection, no service changes, no framebuffer mode or pan
mutations, no power sysfs writes, no PLC/Node-RED/broker changes. Only fb0 was
mapped, within verified bounds; fb1–fb4 were never touched. Panel appearance and
touch behaviour remain HUMAN VALIDATION REQUIRED.*
