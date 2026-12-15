# Worklog – TASK-002 (LVGL smoke application and visual validation)

Chronological record of what was done, in what order, and why. The user-facing
summary is `reports/TASK-002_lvgl_smoke_test.md`; this file keeps the reasoning
and the dead ends, so the same ground does not have to be covered twice.

## 1. Starting point

`git pull` on `feature/initial-assessment` fast-forwarded to `87950f8`, which
added `tasks/TASK-002.md`. Branch `feature/lvgl-smoke-test` created from there.

## 2. Version pin: dev commit → released tag

TASK-001 was verified against LVGL `933b2352` (v9.2.3-dev, branch head). A dev
commit is a poor pin: it is not a release and its tree can disappear. The tag
list showed `v9.2.2` = `7f07a129e8d77f4984fff8e623fd5be18ff42e74` as the newest
release, i.e. the parent line of what was tested. Decision: pin **v9.2.2** and
re-verify from that exact tree instead of trusting the earlier probe.

`scripts/fetch_lvgl.sh` clones with `--filter=blob:none --no-checkout` and then
fetches the commit by SHA, so a moved tag or branch cannot change the result. It
verifies `HEAD` afterwards and prints the version. Fetch takes 18 s.

## 3. Repository structure

```
Makefile                      build / test / deploy / run / run-timed / stop / verify / stats / png / clean
config/lv_conf.h              minimal LVGL config (only overrides)
scripts/fetch_lvgl.sh         pinned LVGL download
src/main.c                    UI, superloop, signals, pid file
src/fbdev_port.{c,h}          ioctl + mmap framebuffer port
src/evdev_port.{c,h}          event fd, EVIOCGRAB, LVGL indev glue
src/evdev_decode.{c,h}        dependency-free press/release state machine
tools/fbdump.c                reproducible read-back (raw or --stats)
tools/raw_to_png.py           stdlib-only BGRA → PNG (PIL is not installed)
tests/freestanding/…          TASK-001 probes via symlink + Makefile each
tests/probes/…                TASK-001 capability probes + one Makefile
tests/host/test_evdev_decode.c  host unit test
docs/lvgl-build.md            toolchain, pin, licences
docs/visual-test.md           exact start/stop commands for the human
third_party/lvgl              gitignored, fetched
```

`tests/freestanding/*/x.c` are symlinks to the untouched originals at the
repository root: the task requires the sources to stay unchanged *and* to be
buildable from `tests/`, and a second physical copy would eventually drift.

## 4. Build iterations (the actual failures)

1. `Makefile` had `build:` (phony) and `$(BUILD)` = `build` (directory rule).
   Make warned `overriding recipe for target 'build'` and only ran `mkdir -p`.
   Fixed by dropping the directory rule and creating directories inside the
   pattern rules.
2. `CC ?= arm-linux-gnueabi-gcc` lost to an exported `CC=cc` from the
   environment, producing `cc: error: unrecognized command-line option '-marm'`.
   Fixed by using a plain `:=` (command-line overrides still win) with a comment,
   because a silent fallback to the host compiler is the worst failure mode here.
3. `make_button(..., lv_obj_t *font_src, ...)` — LVGL fonts are `const lv_font_t *`;
   the incompatible-pointer error was fixed by correcting the parameter type.
4. After splitting the decoder out, `main.c` still read `ev->x`, `ev->ev_abs`;
   those moved to `ev->st`. Compile error made the rename obvious and safe.
5. Link line was ~4 kB of object paths in the log; now `@printf "link: …"`.

## 5. First device run (v9.2.2)

```
fbdev: driver=s3cfb visible=480x800 virtual=480x1600 bpp=32
fbdev: line_length=1920 smem_len=3072000 channels r=16 g=8 b=0 a=24
fbdev: mmap=0x40000000 len=3072000 draw_buf=0x402ee008 bytes=153600
evdev: node=/dev/input/event5 name=cytma340_input btn_touch=1 mt_x=1[0..479] mt_y=1[0..799]
evdev: exclusive grab acquired (EVIOCGRAB=1)
lvgl_smoke: rendering started
```

One warning: `draw_letter: glyph dsc. not found for U+2013`. The header used an
en dash (`–`) from the task description; the bundled Montserrat fonts are
ASCII-only. The glyph would have been invisible. Replaced with an ASCII hyphen
and noted in the code comment — the alternative (shipping a custom font range)
is not worth it for one character.

## 6. Verification without eyes

`make verify` runs the app for N seconds, then `fbdump --stats`, then writes
`build/frame.raw` (1 536 000 bytes) and `build/frame.png`.

```
fbdump: pixels=384000 nonblack=384000 ratio=1.0000 distinct<=64
fbdump: colour[0]=ff101820     (background)
```

384000 = 480 × 800 exactly, i.e. every visible pixel was written by LVGL.
The PNG was inspected visually: header, `LVGL 9.2.2 | s3cfb 480x800 bpp32`,
uptime, blue PRESS ME button, `presses: 0`, RESET/EXIT, status footer — all
legible, nothing clipped or shifted (a stride bug would show as a diagonal
skew).

## 7. Touch: what can and cannot be proven without a finger

Nobody is available to touch the panel during this session, and
`input keyevent`/`input tap` drive the framework, not `/dev/input/event5`, so
they never reach our grabbed fd (they would also prove nothing about the panel).
Measured reality: `abs=0 key=0 syn=0` in every headless run.

Therefore the decoder was extracted from the driver into `src/evdev_decode.c`
(no LVGL, no fds) and covered by `tests/host/test_evdev_decode.c`, which feeds
19 assertions of synthetic `input_event` records: BTN_TOUCH press/release,
duplicate press/release suppression, drag tracking, the `ABS_MT_TOUCH_MAJOR`
fallback path for panels without BTN_TOUCH, ignoring touch-major when BTN_TOUCH
exists, and coordinate clamping. Result: `PASSED (0 failures)`.

That verifies the *decoding*, not the *hardware*. Physical presses remain
HUMAN VALIDATION REQUIRED and the app's status line and its press/release log
lines are the evidence the human run produces.

## 8. Grab release on abnormal exit (tested, not assumed)

* Start the app in the background over ADB, read the pid file.
* `adb shell kill -9 <pid>` → process gone without running any cleanup.
* Run the capability probe: `EVIOCGRAB(1)=0`. The kernel dropped the grab when
  the process died, so a force-kill cannot leave the touchscreen locked.
* The pid file survives a `kill -9` (no `unlink`), which is the "stale pid file"
  the documentation warns about.

## 9. Android 2.3 `kill` quirk

`adb shell kill -TERM <pid>` exits 0 and does **nothing** on this image; the
process keeps running. That looked like a signal-handling bug for one cycle:
`dumpsys`-style forensics (pid file still present, process still in `ps`) and
then `kill -15 <pid>` worked and the app shut down cleanly
(`stopping (reason=signal/EXIT)`, `exclusive grab released`, `clean exit`).
`make stop` and `docs/visual-test.md` now use the numeric form and say why.

## 10. Device state at the end of the session

* `/data/local/tmp`: `lvgl_smoke`, `fbdump`, plus the pre-existing `hello`,
  `draw`, `mmap_test`, `lvgl_probe`, `green.raw`. All TASK-001 probe binaries
  and the smoke log were removed.
* No leftover `lvgl_smoke` process; touchscreen free (probe re-grabs cleanly).
* `/data/local/tmp/lvgl_smoke.pid` removed by the clean shutdown.
* The framebuffer still holds the last LVGL frame, so waking the panel shows the
  UI — deliberately, as the starting point of the human test.
