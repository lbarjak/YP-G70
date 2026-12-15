# TASK-002 – Reproducible LVGL Application and Visual Validation

- **Task ID:** TASK-002
- **Role:** Hermes Agent (implementation, testing, documentation)
- **Supervisor:** ChatGPT (architecture, review)
- **Date:** 2026-12-15 (CET)
- **Device:** Samsung YP-G70 (Galaxy S WiFi 5.0), Android 2.3.6, Linux 2.6.35.7
- **Repository:** https://github.com/lbarjak/YP-G70
- **Branch:** `feature/lvgl-smoke-test` (created from `feature/initial-assessment`, not merged)
- **Report commit:** `fc6fa14` (the commit that introduced this report; the
  follow-up commit only replaces this placeholder with the identifier)

Baseline: TASK-001 report accepted, static glibc 2.43 approved, musl/uClibc-ng
explicitly not needed.

---

## 1. Objective

Turn the TASK-001 feasibility result into a reproducible, interactive
application:

1. Preserve the TASK-001 work (probes under `tests/`, original three programs
   untouched).
2. Make the LVGL build reproducible: pinned version, documented download and
   build procedure, no vendored LVGL tree, `Makefile` with `build`, `deploy`,
   `run`, `stop`, `clean`.
3. Build an English 480 × 800 UI: header, LVGL version, running uptime, large
   PRESS ME button with counter, RESET and EXIT.
4. Discover framebuffer parameters with `ioctl` (no hard-coded geometry), verify
   real touch events (not just the advertised `BTN_TOUCH` capability), hold
   `EVIOCGRAB` during the test and guarantee its release on every exit path.
5. Verify compilation, native execution and framebuffer content; provide a
   reproducible read-back tool; request the human for the physical test.

Constraints honoured: no root, no Android system modification, no system service
stopping, no firmware/partition writes, no display power-management bypass, no
package installation, no changes to the three original C programs.

## 2. Environment and versions

| Item | Value |
|---|---|
| Host | Ubuntu 26.04, x86_64 |
| Cross compiler | `arm-linux-gnueabi-gcc` 15.2.0 |
| Cross libc | glibc 2.43 (static link) |
| ADB | 1.0.41 / 34.0.5-debian, device `c089032a0a7dd69e` |
| Device kernel | `Linux 2.6.35.7 #2 PREEMPT` (s3cfb, cytma340) |
| Device uid | 2000(shell), groups include `graphics`, `input` |
| **LVGL** | **v9.2.2**, commit `7f07a129e8d77f4984fff8e623fd5be18ff42e74` |
| LVGL licence | MIT (fetched, not vendored) |
| Application size | 988 248 B stripped (static) |
| Read-back tool size | 529 416 B stripped (static) |

Version pin rationale: TASK-001 was measured against `933b2352` (v9.2.3-dev).
A development branch head is not a reproducible pin, so the newest **release**
on the same line, v9.2.2, was pinned instead and the build was re-verified from
that exact tree. `scripts/fetch_lvgl.sh` fetches the commit by SHA
(`--filter=blob:none --no-checkout`), then asserts `HEAD` equals the pin, so a
moved tag cannot silently change the build.

## 3. Deliverables

| Path | Purpose |
|---|---|
| `Makefile` | `build`, `test`, `deploy`, `run`, `run-timed`, `stop`, `verify`, `stats`, `png`, `clean`, `distclean`, `fetch-lvgl` |
| `scripts/fetch_lvgl.sh` | reproducible LVGL v9.2.2 download, verifies the commit |
| `config/lv_conf.h` | LVGL configuration: 32 bpp, 96 KB heap, no OS, own drivers |
| `src/main.c` | UI, superloop, signal handling, pid file, CLI |
| `src/fbdev_port.c/.h` | framebuffer: `FBIOGET_VSCREENINFO`/`FSCREENINFO`, `mmap`, partial-buffer flush honouring `line_length` |
| `src/evdev_port.c/.h` | event fd, capability probe, `EVIOCGRAB`, LVGL pointer indev |
| `src/evdev_decode.c/.h` | dependency-free press/release state machine |
| `tools/fbdump.c` | reproducible read-back, raw or `--stats`, always `O_RDONLY` |
| `tools/raw_to_png.py` | BGRA → PNG using only the Python standard library |
| `tests/freestanding/{hello,draw,mmap_test}/` | TASK-001 probes: symlink to the unchanged originals + build recipe for each |
| `tests/probes/{glibc_matrix,fb_ioctl,evdev_caps,net_dns}/` | TASK-001 capability probes + one Makefile |
| `tests/host/test_evdev_decode.c` | 19-assertion host unit test of the touch decoder |
| `tests/README.md` | map of `tests/`, symlink rationale, reproducibility checks |
| `docs/lvgl-build.md` | toolchain, LVGL pin, licences, flags, configuration rationale |
| `docs/visual-test.md` | **exact start/stop commands** for the human test |
| `docs/worklog.md` | chronological record, including the dead ends |
| `reports/assets/task-002_ui_480x800.png` | the rendered frame (no personal data), published with the supervisor's permission |
| `.gitignore` | `build/`, `third_party/`, `*.raw`, `*.pid`, `*.png.tmp` |

The three original test programs (`hello.c`, `draw.c`, `mmap_test.c`) are
unmodified: `git diff origin/main -- hello.c draw.c mmap_test.c` is empty.
`tests/freestanding/*/<name>.c` are symlinks to them, so `tests/` can build the
probes without a second, drift-prone copy.

### Design decisions

- **Own framebuffer port instead of `LV_USE_LINUX_FBDEV`.** The task requires
  the parameters to be discovered via `ioctl`, and the flush must honour
  `line_length` from `FBIOGET_FSCREENINFO` rather than the resolution.
- **Own evdev port instead of LVGL's evdev driver.** `EVIOCGRAB` takes the device
  away from every other client *of that node*, so the grabbing fd and the
  reading fd must be the same one — LVGL opens its own internally. Owning the fd
  also gives the event counters that the status line and the report use.
- **Decoder split out of the driver** (`src/evdev_decode.c`): it has no LVGL and
  no file-descriptor dependencies, so it is unit-tested on the host. That is the
  only way to verify the press/release logic without a finger on the panel.
- **Partial render buffer** 480 × 80 (153 600 B) instead of full-screen
  (1 536 000 B): MemFree on the device hovers around 15 MB.
- **Single-threaded superloop** (`LV_USE_OS LV_OS_NONE`, `lv_tick_set_cb` backed
  by `clock_gettime(CLOCK_MONOTONIC)`): no threads, no locking, nothing to leak.
- **Static glibc**: the device has no `ld-linux.so`, only Android's linker.

## 4. Commands executed

```bash
# repository
cd ~/YP-G70 && git pull && git checkout -b feature/lvgl-smoke-test
./scripts/fetch_lvgl.sh                     # -> v9.2.2 7f07a129e8d77f4984fff8e623fd5be18ff42e74

# build (from a clean tree)
make clean && make build                    # 28 s, 311 LVGL C files + 4 project files
# reproducibility: fresh clone of the branch -> make build && make test  (50 s, same sizes)
make test                                   # host unit test: PASSED (0 failures)

# TASK-001 probes still reproduce bit-identically
make -C tests/freestanding/hello            # 1212 B  159f0768d986f322e4272b6b3c3c0dfd
make -C tests/freestanding/draw             # 1724 B  24c3e8c040e1007ea4c5bad559abca71
make -C tests/freestanding/mmap_test        # 1372 B  6e775986fb7695782f75d069ce874c7b
make -C tests/probes                        # 6 capability probes -> build/probes/

# device: automated verification
make verify RUN_SECONDS=10                  # run 10 s, frame stats, raw dump, PNG
adb shell /data/local/tmp/fbdump --stats
adb shell /data/local/tmp/lvgl_smoke --seconds 6
adb shell /data/local/tmp/lvgl_smoke --help

# device: teardown paths
adb shell cat /data/local/tmp/lvgl_smoke.pid
make stop                                   # SIGTERM (-15) -> clean exit
adb shell kill -9 <pid>                     # abnormal exit, then:
adb shell /data/local/tmp/evdev_caps        # EVIOCGRAB(1)=0 -> device was free

# TASK-001 probes re-run on the device (regression of the baseline)
adb shell /data/local/tmp/fb_ioctl
adb shell /data/local/tmp/btn_touch_caps
adb shell /data/local/tmp/glibc_matrix
```

## 5. Test results

### 5.1 Automated, host-side and device-side (**VERIFIED**)

| # | Check | Evidence |
|---|---|---|
| 1 | Clean build from scratch, pinned LVGL | `make clean && make build` → 28 s (50 s from a fresh clone, LVGL fetch included), 988 248 B app, byte-identical on every build |
| 2 | Host unit test of the touch decoder | `PASSED (0 failures)`, 19 assertions |
| 3 | TASK-001 probes still reproduce | md5 of all three probes unchanged (`1212/1724/1372 B`) |
| 4 | Native execution on the device | `lvgl_smoke: rendering started`, exit code 0 |
| 5 | Framebuffer discovered by `ioctl`, not hard-coded | `s3cfb 480x800 virtual 480x1600 bpp32 line_length=1920 smem_len=3072000 r=16 g=8 b=0 a=24` |
| 6 | Full-screen render | `fbdump: pixels=384000 nonblack=384000 ratio=1.0000` (= 480 × 800) |
| 7 | UI content correct | `build/frame.png` / `reports/assets/task-002_ui_480x800.png`: header, `LVGL 9.2.2 \| s3cfb 480x800 bpp32`, uptime `00:00:10`, PRESS ME, `presses: 0`, RESET/EXIT, status footer — legible, no skew or clipping |
| 8 | `EVIOCGRAB` acquired during the run | `evdev: exclusive grab acquired (EVIOCGRAB=1)` |
| 9 | Grab released on normal exit (timeout) | `evdev: exclusive grab released`, `clean exit, grab_was_held=1` |
| 10 | Grab released on SIGTERM | `make stop` → `stopping (reason=signal/EXIT)` → `exclusive grab released`; pid file removed |
| 11 | Grab released on SIGKILL | after `kill -9`, a fresh process gets `EVIOCGRAB(1)=0` |
| 12 | Pid file lifecycle | written at start, removed on clean exit, survives `kill -9` (documented) |
| 13 | Touch device capability probe | `cytma340_input`, `mt_x=1[0..479]`, `mt_y=1[0..799]`, `btn_touch=1` |
| 14 | TASK-001 baseline unchanged on the device | `fb_ioctl`, `btn_touch_caps`, `glibc_matrix` reproduce the TASK-001 outputs |

### 5.2 Physical behaviour (**HUMAN VALIDATION REQUIRED**)

Nobody was available to put a finger on the panel during this session, and
synthetic events cannot be injected: `input keyevent`/`input tap` go through
Android's InputManager and never reach `/dev/input/event5` (verified: every
headless run ended with `events abs=0 key=0 syn=0`). Consequently:

| # | Check | Status |
|---|---|---|
| 15 | UI visible and correctly coloured on the panel | HUMAN VALIDATION REQUIRED |
| 16 | Uptime counter advances once per second | HUMAN VALIDATION REQUIRED |
| 17 | PRESS ME increments `presses` exactly once per touch | HUMAN VALIDATION REQUIRED (decoder logic VERIFIED by unit test 2) |
| 18 | Touch coordinates track the finger, 0..479 / 0..799 | HUMAN VALIDATION REQUIRED |
| 19 | RESET clears the counter | HUMAN VALIDATION REQUIRED (callback logic straightforward, unobserved) |
| 20 | EXIT leaves the app cleanly from the UI | HUMAN VALIDATION REQUIRED |
| 21 | With grab on, Android does not react to the same touches | HUMAN VALIDATION REQUIRED |
| 22 | Android repaint behaviour after the app exits | HUMAN VALIDATION REQUIRED |

The task explicitly asks that the *advertised* `BTN_TOUCH` capability alone is
not treated as proof. It is not: §5.2 rows 17–18 stay unverified until the human
run, and the app logs every `press`/`release` transition with coordinates so the
run produces the evidence directly.

### 5.3 Failed / not tested

| # | Check | Status |
|---|---|---|
| 23 | `adb shell kill -TERM <pid>` | **FAILED** (Android quirk, see 6.2) — replaced by `kill -15` |
| 24 | Second character set: en dash `U+2013` in the header | **FAILED** (glyph missing in Montserrat, see 6.1) — replaced by ASCII hyphen |
| 25 | Waking the panel / setting brightness from ADB | **FAILED** (unchanged from TASK-001: `system:system 0644`) |
| 26 | Audio, Wi-Fi driver, mainline kernel | NOT TESTED (out of scope) |

## 6. Errors and limitations

### 6.1 Missing glyph for the en dash

`LV_LOG_LEVEL_WARN` surfaced
`draw_letter: lv_draw_letter: glyph dsc. not found for U+2013`. The bundled
Montserrat fonts are ASCII-only, so the en dash from the task description would
have rendered as nothing. The header now uses an ASCII hyphen and the code says
why. Shipping a custom font range for one character was not worth 20 kB.

### 6.2 `kill -TERM` is silently ignored on Android 2.3

`adb shell kill -TERM <pid>` exits 0 without delivering a signal; the process
keeps running, which looks exactly like a hung or signal-broken application.
`kill -15 <pid>` works. `make stop` and `docs/visual-test.md` use the numeric
form and document the trap.

### 6.3 Display power is out of reach (carried over from TASK-001)

`/sys/class/backlight/s5p_bl/brightness` is `system:system 0644`, so the ADB
shell user cannot wake or dim the panel, and `input keyevent 26/82` does not
wake a blanked one. The application therefore cannot guarantee that the panel
stays on: Android's power manager (`mDimDelay=20000`, `mScreenOffDelay=7000`)
resets its idle timer on framework-visible input, and while `EVIOCGRAB` is held
the framework sees no touches. Consequence for the human test: short runs right
after waking the panel, or `--no-grab` (framework stays awake, but touches also
act on the Android UI underneath). Both are documented; the permission boundary
was not bypassed, per the task constraints.

### 6.4 The physical layer stays unverified by design

Framebuffer read-back proves what is in memory, not what the panel shows; the
unit test proves the decoder, not the digitiser. The report keeps these apart.

### 6.5 Reproducibility cost

`third_party/lvgl` is ~200 MB and needs network access on the first build. It is
gitignored on purpose (the task forbids vendoring it). A fully offline build
would need a cached tarball; not implemented, because the pin plus the fetch
script is sufficient for a reproducible result.

## 7. Physical test procedure (for the human)

Full detail in `docs/visual-test.md`; the short form:

**Start**

```bash
cd ~/YP-G70
make deploy                                     # or: make build first
adb shell /data/local/tmp/lvgl_smoke --seconds 60
# interactive, terminal attached:
make run
```

Wake the panel **before** starting (the app cannot wake it).
Expected screen: `Samsung YP-G70 - Native Linux` / `LVGL 9.2.2 | s3cfb 480x800
bpp32` / `uptime: 00:00:12` / large blue `PRESS ME` / `presses: 0` /
`[ RESET ] [ EXIT ]` / `touch x,y abs=.. key=.. syn=.. grab:on`.

**Stop**

```bash
# normal: EXIT button, Ctrl-C in the `make run` terminal, or --seconds expiry
make stop                                       # ADB emergency stop (SIGTERM -15)
# last resort:
adb shell ps                                    # no pidof/grep on 2.3: read the list
adb shell kill -9 <pid>                         # safe: kernel drops EVIOCGRAB on death
```

After any exit, the touchscreen must respond to Android again (verify by touch).

## 8. Conclusions

1. The LVGL path is not a prototype anymore: a pinned, reproducible build
   (v9.2.2, 28 s from clean), a 988 KB static binary, and a full 480 × 800 frame
   proven by read-back on the unmodified 2.6.35.7 kernel.
2. Framebuffer and input handling are owned by the project, which is what made
   the `EVIOCGRAB` requirement solvable: the grab and the read share one fd, and
   the release was verified on the timeout, SIGTERM and SIGKILL paths — the last
   one guaranteed by the kernel, not by the application.
3. The touch decoding is unit-tested (19 assertions); the digitiser itself and
   the panel are still human-validated. No hardware result was reported as
   verified without an observation.
4. Two real platform traps were found and are now documented in code and docs:
   the ASCII-only default fonts, and Android 2.3's silent `kill -TERM`.
5. The remaining risk is unchanged and external: display power and Android's
   repaint behaviour during an active UI. It needs a human run, not more code.

## 9. Proposed next steps

**TASK-003 (recommended): human visual validation and coexistence study.**
Run the procedure in §7, record the eight observations, then repeat with
`--no-grab` and with a 60 s run to see whether Android repaints over the app or
blanks the panel. Output: a short report section replacing rows 15–22 of §5.2
with actual observations, plus (if repaint or blanking occurs) a decision on how
a long-running UI is supposed to coexist with the framework — the two candidate
directions being (a) accept the framework and repaint on demand, or (b) later
investigate a minimal launch path that keeps the panel awake within the rules.

Alternatives, if the supervisor prefers code before further hardware time:

- **Input hardening:** multi-finger slots (`ABS_MT_SLOT`/`ABS_MT_TRACKING_ID`),
  `SYN_DROPPED` resynchronisation, and press cancel on disabled display — all
  unit-testable on the host with the existing harness.
- **UI performance budget:** measure per-widget redraw cost with the uptime timer
  running, and pin `LV_DEF_REFR_PERIOD` with data instead of a 33 fps guess.

Explicitly out of scope until then: audio, networking UI, mainline kernel.

## 10. Files created or modified

Created: `Makefile`, `scripts/fetch_lvgl.sh`, `config/lv_conf.h`,
`src/{main.c,fbdev_port.c,fbdev_port.h,evdev_port.c,evdev_port.h,evdev_decode.c,evdev_decode.h}`,
`tools/{fbdump.c,raw_to_png.py}`,
`tests/freestanding/{hello,draw,mmap_test}/{Makefile,<symlink>}`,
`tests/probes/{glibc_matrix,fb_ioctl,evdev_caps,net_dns}/*.c`,
`tests/probes/Makefile`, `tests/host/test_evdev_decode.c`, `tests/README.md`,
`docs/{lvgl-build.md,visual-test.md,worklog.md}`,
`reports/assets/task-002_ui_480x800.png`, this report.

Modified: `.gitignore` (build/, third_party/, pid files), `README.md` (LVGL
section, libc item ticked).

Unchanged: `hello.c`, `draw.c`, `mmap_test.c`, `docs/hardware.md`,
`HERMES_WORKING_RULES.md`, `reports/TASK-001_initial_assessment.md`.

---

*Prepared by Hermes Agent. Original sources untouched, no packages installed,
Android system unmodified, display power management not bypassed. All panel and
touchscreen results remain HUMAN VALIDATION REQUIRED until the run in §7.*
