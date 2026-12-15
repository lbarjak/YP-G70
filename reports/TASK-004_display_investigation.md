# TASK-004 – Display Ownership Investigation

- **Task ID:** TASK-004
- **Role:** Hermes Agent (investigation, documentation)
- **Supervisor:** ChatGPT (architecture, review)
- **Date:** 2026-12-15 (CET)
- **Device:** Samsung YP-G70 (Galaxy S WiFi 5.0), Android 2.3.6, Linux 2.6.35.7
- **Repository:** https://github.com/lbarjak/YP-G70
- **Branch:** `feature/display-investigation` (from `feature/touch-decoder-fix`, not merged)
- **Report commit:** `61c1d5d` (the commit that introduced this report; the
  follow-up commit only replaces this placeholder with the identifier)

Baseline: TASK-003 is complete and physically validated; the human validation
record is in `reports/TASK-003_validation_addendum.md`.

## 1. Objective and constraints

Investigation only. Understand who owns the display on this device, why a
native framebuffer application coexists with Android the way it does, and what
non-root options exist for (a) fullscreen display ownership, (b) restoring the
Android UI afterwards, (c) keeping the panel awake.

Constraints honoured in this task: **no framebuffer writes, no mutating ioctls,
no input injection, no Android service changes, no APK installation, no root, no
firmware, no reboot, no system-file changes, no power changes.** Only read-only
probes were run, all of them built from sources committed under `tests/probes/`.
Where data was unavailable, it is reported as unavailable rather than obtained
by bypassing a permission. The application implementation was not modified.

## 2. Method

Read-only probes (sources + build instructions committed):

| Probe | What it does |
|---|---|
| `tests/probes/fb_map/fb_map.c` | per-device `O_RDONLY` open, `FBIOGET_VSCREENINFO`/`FSCREENINFO`, `pread` samples, `PROT_READ` `mmap` probe, sysfs attributes, memory-window overlap analysis |
| `tests/probes/fb_dump_half/fb_dump_half.c` | dumps a chosen 800-row half (or per-row hashes) to a device file for `adb pull`; needed because the panel is double buffered |
| `tests/probes/proc_scan/proc_scan.c` | enumerates `/proc/<pid>/{cmdline,status}` via raw `getdents64` |
| (not re-run) `tests/probes/fb_ioctl/fb_ioctl.c` | issues `FBIOPAN_DISPLAY`, i.e. a mutating ioctl — deliberately **not** executed in this task |
| (not re-run) `tests/probes/evdev_caps/*` | takes `EVIOCGRAB`, i.e. changes input ownership — deliberately **not** executed in this task |

Plus read-only Android introspection: `dumpsys SurfaceFlinger`, `dumpsys power`,
`ps`, sysfs (`/sys/class/graphics/fb*`, `/sys/class/lcd`, `/sys/class/backlight`,
`/sys/power`, `/proc/interrupts`, `/proc/fb`).

## 3. Framebuffer map: fb0 is a buffer, fb1–fb4 are not

Measured with `fb_map` (full output: `build/investigation/`, gitignored):

| Device | mode / owner | smem_start | smem_len | geometry | usable |
|---|---|---|---|---|---|
| `/dev/graphics/fb0` | 0660 root:graphics | `0x443af000` | 3 072 000 | 480×800 visible, 480×1600 virtual, 32 bpp, stride 1920 | **yes** |
| `/dev/graphics/fb1` | 0660 root:graphics | `0x0` | 3 072 000 | same as fb0 | **no** |
| `/dev/graphics/fb2` | 0660 root:graphics | `0x0` | 3 072 000 | same | **no** |
| `/dev/graphics/fb3` | 0660 root:graphics | `0x0` | 3 072 000 | same | **no** |
| `/dev/graphics/fb4` | 0660 root:graphics | `0x0` | 3 072 000 | same | **no** |

Evidence that fb1–fb4 have no backing memory:

- `FBIOGET_FSCREENINFO` reports `smem_start=0` for all four.
- `pread()` on them fails with `errno=19 (ENODEV)`, while fb0 returns data.
- `mmap(PROT_READ, 4096)` on fb1–fb4 *succeeds* but the first bytes are
  `2a 00 00 ea` = `0xEA00002A`, an ARM branch instruction — this is not pixel
  data. The mapping does not correspond to framebuffer memory at all.

So the five device nodes are driver registrations, and only device 0 has a
window configured. **Framebuffer numbering must not be read as layer order**:
fb1–fb4 are not overlays in use, they are resident-but-unconfigured windows of
`s3cfb` (the SoC display controller has five windows, and the companion
`/dev/video0`, `/dev/video1` FIMC devices — mode 0660 system:camera, shell is not
a member — are the other consumers of those windows). Any plan that "draws on
fb1 as an overlay above Android" is therefore not viable on this firmware
without kernel/driver work, which is out of scope.

All five report the same geometry and `id=s3cfb`, and `/proc/fb` lists
`0..4 s3cfb`, which is exactly how a default-initialised multi-window driver
looks from user space.

## 4. Who owns fb0, and how composition actually works

`dumpsys SurfaceFlinger` (verbatim excerpts, layer geometry in device pixels):

| Layer | z | pos | size | notes |
|---|---|---|---|---|
| `StatusBar` | 81000 | (0,0) | 480×38 | `visibleRegionScreen [0,0,480,38]` |
| `StatusBarExpanded` | 51005 | (0,−800) | 480×724 | off-screen until pulled down |
| `ImageWallpaper` | 51010 | (0,0) | 480×800 | `visibleRegionScreen [0,38,480,800]` |
| `com.sec.android.app.twlauncher…Launcher` | 21020 | (0,0) | 480×800 | the home screen |
| `DimSurface` | 21024 | (0,0) | 480×800 | `alpha=0x00` (inactive) |
| Keyguard | 141000 | (0,38) | 480×762 | lock screen, below the status bar |

Facts:

1. **Everything is composited into fb0.** There is no separate status-bar
   overlay device, and `/dev/dri` does not exist (no DRM/KMS), so there is no
   scanout path other than fb0.
2. **There is no separate SurfaceFlinger process, although the binary exists.**
   `/system/bin/surfaceflinger` is present (5456 B, root:shell 0755) but appears
   neither in `ps` nor in any `/proc/*/cmdline` — `proc_scan` lists 94 processes,
   and the only plausible owners are `zygote` (76), `system_server` (115) and
   `mediaserver` (77) — while the binder service still answers
   `dumpsys SurfaceFlinger`. The compositor therefore runs inside
   `system_server` (uid `system`) on this firmware. *Inference:* it is a thread
   of `system_server`; the evidence is the unstarted binary plus the responding
   service.
3. **The status bar is 38 px and is a normal layer** — this matches the human
   observation "LVGL UI visible except the Android status bar" exactly: the bar
   is drawn on top of whatever is in fb0, and the wall paper layer's visible
   region starts at y=38.
4. **The panel is double buffered.** fb0's virtual height is 1600 = 2 × 800, and
   the kernel exposes `pan` (`0,0` at the time of measurement) plus
   `FBIOPAN_DISPLAY`. Measured content of the two halves while Android was idle
   and the panel blanked:
   - rows 0–799 (the displayed half, `yoffset=0`): a **complete, clean Android
     launcher** including the status bar (clock 18:27, battery, wifi).
   - rows 800–1599 (the other buffer): the same launcher **plus our LVGL header
     text `Samsung YP-G70 - Native Linux`** at the top.
   That is direct evidence of *stale content in the off-screen buffer*. The
   mechanism (inference, consistent with everything else measured here) is
   damage-based composition: Android repaints only the regions it marks dirty,
   so pixels a native application wrote earlier survive in whichever buffer was
   not covered by a later update, and become visible on the next flip. This explains the human observation from
   TASK-002/003 that the locked screen showed "Android with the LVGL dynamic
   fields overlaid" — it is buffer staleness, not a transparent overlay.
5. `s3cfb` is actively used: `/proc/interrupts` shows IRQ 97 `s3cfb, s3cfb`
   with ~68 000 counts.

Consequences for a native application:

- Writing to fb0 fights the compositor. Android wins wherever it draws (status
  bar clock, launcher updates, keyguard); the native app wins wherever Android
  has no damage — including, currently, the whole screen most of the time.
- Because of double buffering and damage-only repaint, mixed frames are normal
  (`half1` above). The composite is not atomic from the app's point of view.

## 5. Current application behaviour (code inspection only, nothing changed)

`src/fbdev_port.c` / `src/main.c`, as committed in TASK-003:

| Behaviour | Detail |
|---|---|
| Display ownership | none — opens `/dev/graphics/fb0` `O_RDWR`, `mmap` `MAP_SHARED`, draws into it |
| `yoffset` handling | **not honoured**: the flush copies to rows `area->y1 + row` of the mapping, i.e. always the first 800-row half, while the kernel may be displaying the other half (`yoffset`) |
| Page flip | never requested (`FBIOPAN_DISPLAY` unused) |
| Restoration on exit | **none**: the last rendered frame stays in fb0; the app only `munmap`s and closes |
| Panel power | not touched (correctly — no permission, and out of policy) |
| Blanking | app keeps running and keeps drawing while the panel is off |

So the "partial Android UI after EXIT" the human saw is expected: the app leaves
its frame in both halves; Android repaints only the regions it damages; the rest
stays as the app left it until something forces a full redraw (the Home button
did exactly that, which is why the whole UI came back).

`yoffset` is a latent bug for the day Android starts flipping: writes would land
in the invisible buffer. Not fixed here (application changes are out of scope
for this task) — proposed as a follow-up.

## 6. Display blanking and power management (framework-owned, shell-locked)

Measured:

```
dumpsys power:  mPowerState=0  mScreenOffReason=3  mUserActivityAllowed=false
                mScreenOffTimeoutSetting=30000  mDimDelay=20000
                mScreenOffDelay=7000  mStayOnConditions=0
                mPreventScreenOn=false
```

| Control | Path | Mode / owner | shell (uid 2000) |
|---|---|---|---|
| Backlight brightness | `/sys/class/backlight/s5p_bl/brightness` | 0644 system:system | read yes, **write denied** |
| LCD power | `/sys/class/lcd/s5p_lcd/lcd_power` | 0660 radio:system | **denied** |
| Kernel wake lock | `/sys/power/wake_lock` | 0660 radio:system | **denied** |
| Kernel suspend state | `/sys/power/state` | 0660 radio:system | **denied** |
| fb0 sysfs (`blank`, `pan`, `rotate`, `mode`) | `/sys/class/graphics/fb0/*` | 0644 root:root | read yes, **write denied** |
| `input keyevent 26/82` to wake | — | — | accepted but panel stays blank (TASK-001) |

Conclusion: the panel is owned end-to-end by the Android framework. A native
binary cannot wake it, dim it, hold a wake lock, or change pixel format. Any
"keep the panel awake" solution has to go through an Android component (or a
policy change we are not allowed to make).

## 7. Data that was unavailable

- `/sys/devices/platform/s3cfb*` — the platform device directory does not exist
  (only `/sys/devices/platform/s3cfb` as a device name in the platform list), so
  there is no sysfs window-configuration interface to inspect.
- No `dmesg` access without root — driver negotiation and `s3cfb` window
  configuration at boot cannot be read.
- No DRM/KMS, no `fbcon` usage, no HWC (Android 2.3), no `surfaceflinger` process
  to inspect.
- The *rate* at which Android damages fb0 could not be measured: it requires an
  awake panel, which the agent cannot bring up (see §6). This is the one
  measurement the next human-assisted session should produce.
- Whether the bootloader/panel supports a "self-refresh" or a second scanout
  path: not visible from user space, not investigated further (kernel work).

## 8. Safe non-root options

Scored for: does it give fullscreen ownership, does it restore the Android UI,
does it keep the panel awake, and what does it cost.

| # | Option | Ownership | Restore | Keep awake | Cost / risk |
|---|---|---|---|---|---|
| A | **Status quo + self-healing repaint**: app keeps a shadow buffer, compares with fb0 and repaints differences | partial (loses wherever Android draws) | no | no | no privilege needed; 6 ms per full 480×800 frame measured in TASK-002, so ~18 % of one 1 GHz core at 30 fps; visible fights with the status bar |
| B | **Companion APK**: fullscreen activity (`Theme.NoTitleBar.Fullscreen`) holding `SCREEN_BRIGHT_WAKE_LOCK`, which the native app runs "behind" | high (status bar gone, framework idle) | **yes** — finishing the activity forces a full redraw | **yes** (wake lock) | needs an APK built and installed (no Android SDK on the host today), plus a handover protocol between APK and native process |
| C | **Snapshot & restore**: copy fb0's visible half out at start, copy it back at exit | no | partial — restores a *stale but complete-looking* Android frame | no | two 1.5 MB copies; stale by construction; Android may repaint over it immediately |
| D | **Post-exit UI nudge**: after the app exits, ask Android for a full redraw (`input keyevent 3` / `am start` HOME) | no | **yes**, quickly | no | it is input injection / activity start — a side effect on the user's UI state; needs approval, and `am`/`input` exist on the device (verified present) |
| E | **Own an overlay window** (fb1–fb4) | would be full | n/a | n/a | **rejected**: fb1–fb4 have no memory window (`smem_start=0`, `pread` ENODEV, garbage mapping) and are FIMC-owned; needs kernel work |
| F | Kill/freeze the compositor or disable the status bar service | full | n/a | no | **rejected**: root / system-service changes, forbidden |

### Recommendation

1. **Short term (cheap, safe): D + C.** A forced redraw after exit (D) fixes the
   "partial UI" complaint; a snapshot (C) is a fallback that works even if no
   Android transition is triggered. Both are small, local, and reversible.
2. **Medium term (correct solution): B.** A minimal companion activity is the
   only option that solves all three problems (fullscreen, wake lock, clean
   restore) without root, because display power and the status bar are owned by
   the framework. It also removes the double-buffer staleness problem, since the
   framework would be told to show our surface instead of us painting over its
   buffer.
3. **Keep A as the degraded mode** when no APK is present.
4. **E and F stay rejected**; nothing in this firmware exposes a second scanout
   window or an unprivileged way to take the display.

## 9. Proposed incremental experiments (each needs approval)

| # | Experiment | Type | Why |
|---|---|---|---|
| E1 | Measure Android's damage rate: with the panel awake, read fb0's visible half every 100 ms for 60 s, log rows that changed and observed `yoffset` flips | read-only, needs a human to wake the panel | quantifies how much A can win, and whether flipping actually happens |
| E2 | Implement C (snapshot/restore) in a scratch copy of the app, measure the visual result after exit | small write experiment | cheapest fix for the reported complaint |
| E3 | Try D (`input keyevent 3` after exit) and record whether the UI returns fully | input injection, one keypress | validates the D path before making it a documented step |
| E4 | Fix `yoffset` handling in `fbdev_port.c` (draw into the displayed half or pin the buffer) | application change | latent bug that will bite the moment Android flips |
| E5 | Assess a minimal companion APK: check whether a build toolchain can be produced on the host, define the APK ↔ native handover (start, wake lock, fullscreen, exit) | investigation + toolchain | prerequisite for option B, the only real solution |

E1 is the natural next step: it is read-only, needs only a human to keep the
panel awake for a minute, and it decides how much effort B deserves.

## 10. Methodological pitfall found (relevant to future measurements)

Binary framebuffer dumps transferred with `adb shell <cmd> > file` can be
**silently corrupted**: `adb shell` merges the remote stderr into stdout and, in
some invocations, rewrites every `0x0a` byte to `0x0d 0x0a`. During this task a
1 536 000-byte frame arrived as 1 538 594 bytes (2 594 inserted `0x0d` bytes) and
the resulting image looked like a heavily banded, rainbow-striped Android screen
— a convincing but completely false artefact, produced by a byte shift in the
pixel stream.

Rule adopted: dump to a file **on the device**, then `adb pull`. `fb_dump_half`
now has `--out PATH` for exactly this. All frame images referenced in this
report were produced that way and are exactly 1 536 000 bytes. The earlier PNGs
in TASK-002/003 happen to have been clean (verified by exact size), but the
method was luck, not design.

## 11. Findings summary (evidence vs inference)

**Evidence (measured):**

- fb0 is the only configured framebuffer; fb1–fb4 have `smem_start=0`,
  `pread` returns `ENODEV`, and their `mmap` does not contain pixels.
- fb0: 480×800 visible / 480×1600 virtual, 32 bpp BGRA, stride 1920, 3 072 000 B
  at `0x443af000`; IRQ 97 active.
- The compositor's layers are 480×38 (`StatusBar`), 480×800 (`Launcher`,
  wallpaper, dim), 480×762 (`Keyguard`), all composited into fb0.
- No `surfaceflinger` process exists on this firmware; the service is answered
  by `system_server`.
- The off-screen half of fb0 still contained our LVGL header text while the
  displayed half was a clean launcher → damage-only repaint + double buffering.
- Display power controls (backlight, `lcd_power`, `wake_lock`, `state`, fb sysfs)
  are not writable by the shell user.
- `am` and `input` binaries exist and are executable by the shell user.
- `adb shell` can corrupt binary transfers by CRLF expansion.

**Inference (clearly marked):**

- The compositor runs as a thread of `system_server`.
- fb1–fb4 correspond to the display controller's other windows, normally driven
  by FIMC for video overlays.
- The human's "locked screen with LVGL fields overlaid" observation is stale
  buffer content rather than a transparent overlay.
- A companion fullscreen activity with a wake lock would resolve ownership,
  restoration and blanking simultaneously — this is a design hypothesis, not a
  measurement.

## 12. Files created or modified

Created: `tests/probes/fb_map/fb_map.c`, `tests/probes/fb_dump_half/fb_dump_half.c`,
`tests/probes/proc_scan/proc_scan.c`, `reports/TASK-003_validation_addendum.md`,
this report.

Modified: `tests/probes/Makefile` (three new probe targets), `tests/README.md`
(probe list).

Unchanged: all application sources (`src/`), LVGL pin, `docs/`, the three
original C programs. No framebuffer writes, no mutating ioctls, no input
injection, no service changes, no power changes.

## 13. Conclusions

1. The display has exactly one owner that matters: the Android compositor, which
   writes into fb0 with damage-based updates and double buffering. A native
   application can only *borrow* the buffer.
2. The five framebuffer nodes are misleading: only fb0 is real. There is no
   unprivileged overlay path on this firmware.
3. Partial restoration after exit is fully explained by damage-only repaint; the
   Home button forces the full redraw that the app never asks for.
4. Without root, panel power and the status bar belong to the framework, so the
   durable solution has to involve an Android component (option B). Cheap
   mitigations (C, D) and a repair of the `yoffset` assumption (E4) come first.
5. One real bug was found by inspection and left unfixed on purpose: the app
   ignores `yoffset` and would draw into the invisible buffer after a flip.

## 14. Proposed next steps

1. Approve **E1** (read-only damage-rate measurement, one human minute on the
   panel) and **E3** (a single Home keypress after exit) — both directly settle
   the two open questions with almost no risk.
2. Then decide between the cheap route (C + D + E4) and the correct route (B,
   companion APK, E5).
3. Keep the `yoffset` fix (E4) on the application backlog regardless of the
   chosen route; it is a correctness issue independent of ownership.

---

*Prepared by Hermes Agent. Investigation only: no framebuffer writes, no
mutating ioctls, no input injection, no service, power or system changes. Where a
control was not readable or writable, that is reported instead of bypassed.*
