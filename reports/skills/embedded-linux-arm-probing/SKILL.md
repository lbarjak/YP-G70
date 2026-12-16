---
name: embedded-linux-arm-probing
description: "Use when probing embedded ARM Linux/Android devices."
version: 1.0.0
author: Hermes Agent
license: MIT
platforms: [linux]
metadata:
  hermes:
    tags: [embedded, arm, adb, cross-compile, framebuffer, evdev, legacy-kernel, android]
    category: software-development
    related_skills: [spike, systematic-debugging]
---

# Embedded ARM Linux probing

Class of work: getting native binaries onto ARM Linux/Android hardware (vendor
kernels, typically 2.6.x–3.x), measuring what the platform actually does, and
reporting it — over ADB, without root, without modifying the device.

## Boot chain and firmware (moved)

Native boot, bootloaders, OM straps, MMC boot channels, firmware provenance and
how to prove a kernel facility is compiled out: see
`references/boot-chain-and-firmware.md`. Short version: on S5PC110 the primary
boot source is resistor-strapped, MMC ch0 boots before ch2, USB boot is
debug/reprogramming only (`OM[5:4]=2'b10`), and an optional syscall that is not
compiled in shows up as a weak symbol aliased to `sys_ni_syscall`.

## When to Use

- A task says "make this run on the device" for ARM hardware with an old
  vendor kernel (2.6.x–3.x), typically Android with ADB access.
- You must assess feasibility (libc, GUI toolkit, networking, display
  ownership) before committing to an implementation path.
- You must verify framebuffer/touchscreen behaviour, measure render cost, or
  produce an evidence-backed status report for such a device.
- Not for: mainline-kernel ports, bootloader/flash work, or root-level system
  modification — those need separate approval and different procedures.

## 0. Ground Rules

- **Static linking first.** Android targets have no `ld-linux.so`, only
  `/system/bin/linker` + bionic, so a dynamically linked glibc binary cannot
  run. Build `-march=armv7-a -marm -Os -static -fno-pie -no-pie
  -fno-stack-protector` (add `-nostdlib` only for freestanding probes).
- **Deploy only to a writable non-system directory** (`/data/local/tmp/`),
  `chmod 755`, run as the shell user. No root, no partition writes, no
  bootloader/flash, no reboots, no persistent services unless the user
  explicitly approved it.
- **Never report a physical observation as verified.** You cannot see the
  panel or touch the screen. Label every result VERIFIED /
  HUMAN VALIDATION REQUIRED / FAILED / NOT TESTED.
- **A safety gate that goes unanswered is a NO, not a consent.** When a task says
  "ask the owner before running the app on the device", ask once via the
  question tool; if no answer arrives, fall back to the smallest thing that
  cannot act on the world — host unit tests plus a harness with no network and
  no input device — and mark every device-run item NOT TESTED. Do not
  reinterpret earlier silence as permission, and do not soften the label because
  the code was built and deployed: deployed is not executed.
- Keep the target sources untouched; build probes in a scratch dir so the
  repo working tree stays clean.

## 1. Baseline before writing code

1. Read the project docs (`README`, working rules, hardware notes) and note what
   is already claimed as verified — claims you re-measure become evidence;
   claims you cannot re-measure stay marked as human-validated.
2. `git status`, `git branch -a`, `git log --oneline`, `gh auth status`.
3. **Reproducible-build check:** rebuild every committed probe into a scratch
   directory with the flags documented in the README and compare (`md5sum`)
   against the artefact shipped in the repo. Bit-identical output proves the
   documented flags are the regression baseline; a mismatch means the
   documentation is stale. Use `-o scratch/name` so nothing lands in the tree.

## 2. Choose the libc by measurement, not by spec sheets

- A toolchain's documented minimum kernel is a *build-time* assumption, not a
  runtime check. glibc 2.43 (official minimum kernel 3.2) ran correctly on a
  2.6.35 vendor kernel. **Probe the exact facilities you need before building
  musl/uClibc-ng/newlib alternatives** — that detour costs hours and usually
  buys only binary size.
- Matrix worth running once per new target: `printf`, `snprintf`, `malloc`,
  `getpid`, `clock_gettime`, `time`, `open/read/write`, `fopen/fgets`,
  `pthread_create/join`, `pthread_mutex`, `signal`+`raise`, `nanosleep`,
  `socket`, `stat`, `ioctl`, `mmap/munmap`.
- Check what the target really ships: `/system/lib/libc.so`, `/system/bin/linker`,
  `/usr/<triple>/lib` on the host. Expected holes on old Android images:
  `getaddrinfo()` fails (no `/etc/resolv.conf`, no NSS modules) although
  numeric `connect()` works; `dlopen()` is impossible in static builds.
- Sizes to quote in the report: static glibc baseline ≈ 550 KB, a full libc
  feature probe ≈ 700 KB, a mid-size GUI library ≈ 1.1 MB. Compare against
  `df /data` before calling size a problem.

Deep tables (kernel-era syscall gaps, libc option trade-offs, Android toolbox
substitutions): `references/legacy-arm-linux-notes.md`.

## 3. Probe with binaries, not shell one-liners

Old Android `toolbox` has no `uname`, `grep`, `sed`, `head`, `time`, `pidof`,
and `rm` rejects `-f`. **`kill -TERM` is silently ignored** (exits 0, signal not
sent — use the numeric `kill -15`, or the process looks hung). Backgrounding a
binary from `adb shell` (`cmd &`) does not survive the shell exiting; start it as
a separate long-lived `adb shell` session instead of expecting a daemon. Anything you would express as a shell pipeline becomes a
tiny static C program that reads `/proc` and prints. Batch the whole cycle in
one command so a missing utility cannot strand you mid-sequence:

```bash
arm-linux-gnueabi-gcc -march=armv7-a -marm -Os -static -o probe probe.c && \
adb push probe /data/local/tmp/probe >/dev/null && \
adb shell 'chmod 755 /data/local/tmp/probe; /data/local/tmp/probe; echo EXIT=$?'
```

Print value + `errno` (`errno=%d (%s)`, `strerror`) — negative returns alone
are ambiguous, and a dead test IP or a stale address looks exactly like a
platform restriction. Retest with a known-good endpoint before writing a
blocker into the report.

## 4. Framebuffer

- **Discover the node; do not assume `/dev/fb0`.** Android with Samsung `s3cfb`
  exposes `/dev/graphics/fb0` (plus `fb1…fb4`) and no `/dev/fb0` at all. GUI
  libraries that default to `/dev/fb0` need the path overridden explicitly.
- Always `FBIOGET_VSCREENINFO` + `FBIOGET_FSCREENINFO`; never hard-code
  geometry. Record visible vs virtual `yres` (double buffering), `line_length`
  (real stride), `smem_len`, pixel component offsets (BGRA vs RGBA), `accel`.
- Access: `mmap(NULL, smem_len, PROT_READ|PROT_WRITE, MAP_SHARED, fd, 0)`.
  `FBIOPAN_DISPLAY` returning 0 means page flipping between the two virtual
  halves is available — the cheapest tear-free double buffering.
- **Verify writes by reading the buffer back** through a separate `open`+`read`
  or `read`-only `mmap`, never by trusting the drawing code's own return codes.
- Starter probe (ioctl + mmap + write + read-back + evdev caps/grab):
  `templates/fbdev_evdev_probe.c`.

## 5. Input (evdev)

- **Decode contact from observed events, never from the advertised capability.**
  A Cypress CYTMA340 on Android 2.3 reports `BTN_TOUCH` in `EVIOCGBIT` (bit 330)
  and then never emits an `EV_KEY` event: it is a Type A device whose only
  contact signal is `ABS_MT_TOUCH_MAJOR` (e.g. 0x0a down, 0x00 up), frames closed
  by `SYN_MT_REPORT` + `SYN_REPORT`. Gating the touch-major path on
  `have_btn_touch` silently disables all input while coordinates still update —
  the UI looks alive and no button ever fires. Gate on *seen events* instead, and
  commit state at `SYN_REPORT`.
- **Deliver one frame per read callback and set `data->continue_reading`** (LVGL 9)
  while more are queued. Draining the fd and reporting only the final state
  collapses press+release into "released" and eats every tap.
- **A test that encodes an assumption is worse than no test.** An assertion like
  "touch_major ignored when BTN_TOUCH exists" passed while the hardware was
  unusable. Commit the raw `getevent` trace as text and replay it in the unit
  test; also add a `--replay TRACE` mode to the on-device binary so a recorded
  tap can drive the real decoder + GUI loop and prove a click without a finger.
- **Size `EVIOCGBIT` buffers to the highest bit you query.** Bit `b` lives at
  `bits[b/8] >> (b%8)`. `BTN_TOUCH` is 330, so an `EV_KEY` query needs ≥ 42
  bytes (use 96) — a 16-byte buffer reads past the array and reports a false
  "device has no key events". Same trap for `ABS_MT_*` (53/54) and
  `ABS_PRESSURE`.
- Check `BTN_TOUCH` and the `ABS_MT_POSITION_X/Y` pair *before* promising GUI
  input support; many touch panels send only `ABS_MT_*` plus
  `ABS_MT_TOUCH_MAJOR` 0/non-0 as release/press.
- `EVIOCGABS` per axis gives min/max; if they match the display resolution, no
  coordinate scaling is needed.
- `EVIOCGRAB(1)` on the event fd gives exclusive ownership (works from the
  Android shell uid when it is in the `input` group) — that is how a native UI
  stops the vendor UI from also reacting to the same touches.

## 6. Verify rendering without eyes

1. Static program that streams the visible rectangle to stdout
   (`adb shell /data/local/tmp/fbdump > frame.raw`). `adb exec-out dd` on the
   fb node comes back empty on these images; a purpose-built reader works.
2. Transcribe locally with a plain byte loop (BGRA → RGB), then `PIL.Image.frombytes('RGB', ...)`.
   PIL has no `raw`/`BGRA` decoder, so convert the pixels yourself.
3. Pixel statistics (`count non-black`, unique colours, centre samples) are the
   hard evidence; the vision check on the PNG confirms text legibility and layout.
4. Never commit raw dumps or PNGs into the repo — hand the supervisor the
   absolute scratch path instead, and keep `.gitignore` covering `*.raw`.
5. Leave the device in a stated state: zero the visible buffer after a
   destructive pattern, or deliberately leave a bright test frame and tell the
   human to wake the panel and validate it.

## 6b. LVGL on a 2.6.x vendor kernel

- Pin a **release tag/commit**, not a branch head: a dev commit you probed once is
  not a reproducible baseline. Fetch it by SHA (`git clone --filter=blob:none
  --no-checkout` then `git fetch --depth 1 origin <sha>`) so a moved branch cannot
  change the build, and assert `HEAD == pin` in the script.
- Always pass the framebuffer node explicitly: LVGL defaults to `/dev/fb0`, which
  does not exist on these Samsung images (`/dev/graphics/fb0`).
- Ship your own port when the task needs `EVIOCGRAB`: it takes the device from
  every other client of the node, so the grabbing fd must be the same fd that is
  read — LVGL's evdev driver opens its own.
- Split the event decoder out of the driver (no LVGL, no fds) and unit test it on
  the host with synthetic `input_event` records. That is the only press/release
  evidence obtainable without a finger on the panel; `input tap`/`keyevent` go
  through InputManager and never reach `/dev/input/eventN`.
- `EVIOCGRAB` release on abnormal death needs no code: the kernel drops it when
  the last fd closes. Prove it once (`kill -9`, then re-grab from another
  process) instead of writing a watchdog.
- The bundled Montserrat fonts are ASCII-only: an en dash/typographic quote
  silently renders as nothing (only an LVGL warn line reveals it).

## 7. Display power and coexistence — the usual wall

- **Never trust framebuffer numbering as layer order.** A driver can register
  `fb0..fb4` where only fb0 has a window: check `smem_start`/`smem_len` from
  `FBIOGET_FSCREENINFO` per device, then `pread()` (fails `ENODEV` on
  unconfigured ones) and a `PROT_READ` mmap (garbage, e.g. ARM opcodes from
  phys 0). Unconfigured windows are not usable overlays; taking one needs
  kernel work.
- **Double buffering plus damage-only repaint means stale pixels.** With a
  480x1600 virtual buffer, dump both halves: the off-screen half often still
  holds your own earlier drawing mixed into the vendor UI. That is what users
  describe as "my UI shows through the lock screen" — not a transparent
  overlay.
- Identify the compositor by evidence: the vendor may ship
  `/system/bin/surfaceflinger` without running it (service answered by
  `system_server`). Check `ps`/`/proc/*/cmdline` before assuming a process.
- Restoration after your app exits is not automatic: the vendor UI repaints
  only what it marks dirty. Cheap non-root fixes are a snapshot of the visible
  buffer restored at exit (stale but complete) or a post-exit redraw nudge
  (`input keyevent 3`); the durable fix is a fullscreen companion activity
  holding `SCREEN_BRIGHT_WAKE_LOCK`.
- **Binary dumps: never through `adb shell`.** It merges stderr into stdout and
  can rewrite `0x0a` to `0x0d 0x0a`, shifting every pixel (a 1,536,000-byte
  frame arrived as 1,538,594 and looked like a banded, rainbow-corrupted screen
  — a convincing lie). Dump to a file on the device, then `adb pull`, and always
  assert the byte count.
- `opendir("/proc")` fails with `EINVAL` under static glibc 2.43 on this kernel
  while toolbox `ls /proc` works: enumerate with raw `SYS_getdents64` instead.
- `/sys/class/backlight/*/brightness` is typically `system:system 0644` → not
  writable as the shell user; `input keyevent 26/82` often does not wake a
  blanked panel. So "does the vendor UI repaint over my framebuffer" **cannot**
  be measured by the agent — write it up as a human-run test with an explicit
  procedure instead of guessing.
- Record `dumpsys power` output (`mPowerState`, `mDimDelay`, `mScreenOffDelay`).
  These bound how long a native UI can stay visible, and they explain why a
  framebuffer test run against a blanked panel sees zero repaints — do not
  report "writes persist" as "no coexistence problem".
- Measure render cost yourself so the report has numbers: loop
  `invalidate(screen)` + `refr_now()` and time it (a 480×800 32 bpp software
  refresh on a 1 GHz Cortex-A8 lands around 6 ms, ≈ 250 MB/s effective).

## 9. Framebuffer drawing on an Android-owned panel

- **`lv_init()` before the port creates a display.** `lv_display_create()` inside
  a port initialiser crashes with a segfault if LVGL is not up yet, and the crash
  looks like a framebuffer fault.
- **Install a tick source** (`lv_tick_set_cb()` in LVGL 9). Without it
  `lv_timer_handler()` still renders the initial frame and warns, so a run appears
  to work while timers never fire: a 10 s test produced one frame.
- **Honour `yoffset`, but never trust it.** Derive the page from
  `FBIOGET_VSCREENINFO`, require a whole page inside `smem_len`, fall back to page
  0 and count the event. Measure `page_switches` — on some devices the driver
  never flips, so the fix is latent-bug closure, not a live repair.
- **A full 480x800 frame copy costs 6.5 ms isolated and 14-16 ms sustained** on
  s3cfb: the blit is contention bound with scan-out and the compositor, not
  bandwidth bound. Budget accordingly: 1 Hz ≈ free, 5 Hz ≈ +6 % CPU, 25 Hz ≈ +28 %.
- **Coherent shadow buffer = mitigation, not ownership.** Android repaints only
  its own damaged regions (status bar rows 0-37, clock block) and can replace the
  whole screen when the keyguard composes. Prove it with a pixel diff between two
  readbacks 20 s apart rather than an opinion.
- **A readback cannot measure tearing.** Copying the page takes as long as the
  frame it is meant to sample; claim coherence from construction (one memcpy from
  one buffer), not from a captured frame.
- **Reserve the framework's strip instead of overwriting it.** The status bar is
the compositor's, and a native app that draws from row 0 will be repainted over
and will repaint over the bar. Give the toolkit a `xres x (yres - y_offset)`
surface (480x762 for a 38-row bar), shift every flush and full-frame blit down by
`y_offset`, and make the row-range helper refuse to name a row below it — then
hash rows 0-37 *and* 800-837 before/after a run to prove the strip stayed
untouched in **both** pages. Mirror the offset in the touch path.
- **A touch that leaves the surface must release, not vanish.** Dropping all
events outside the application area leaves a widget pressed for ever; the
mapping must (a) ignore a press that *starts* outside, (b) emit a release at the
boundary when an active press leaves, and (c) always deliver a release once a
press was delivered. Put that in a three-state struct with no LVGL or fds and
unit test it — it is arithmetic plus one flag, not a driver concern.
- **Shrink the shadow buffer with the surface**, not with the panel: `xres *
view_h * 4`. Copying the panel-sized frame including the reserved rows is how you
silently re-own the status bar.
- **Put every new object file in every link line** that uses the port — and in
both the app source list and the shared-object list. A new `fbdev_page.o` added
only for the new harness left the existing apps failing at link time; the same
happened again with `viewport.o` until it was added to `SRCS` *and*
`SHARED_OBJS`.

## 20. Networking and MQTT

- **Never publish from inside an MQTT-C publish callback.** `mqtt_sync()` holds a
  non-recursive client mutex while it invokes the callback, and `mqtt_publish()`
  takes the same mutex: the process freezes on the first inbound message and looks
  like a network stall. Set a flag in the callback, publish from the loop.
- **Keep the GUI thread off the socket.** For an LVGL app, give the network a
  worker thread with two bounded queues (commands out, events in) and a
  non-blocking PAL: reads return "nothing available", sends bounded by
  `poll()`. Then connect/send/keep-alive latency cannot stall rendering.
- **Put the topic namespace in one format constant**
  (`TOPIC_PREFIX "ypg70/test/hmi/%s"`) and build all topics from it. A missing
  prefix silently publishes outside the approved namespace and every symptom
  points at the network instead of the string.
- **A connection manager without a CONNACK flag**: MQTT-C exposes nothing for
  "connected", so pump `mqtt_sync()` for a bounded warm-up, treat a set
  `client.error` as refused, and let the first real message prove the session.
  `client.mq.curr_sz` is *free space*, not pending bytes.
- **Replay traces need a time axis.** Support an `@sleep <ms>` directive in the
  trace parser that advances the replay clock instead of sleeping the caller;
  that is how "wait for the connection, then tap the button" is automated.

- `getaddrinfo()` is dead on these images (no `/etc/resolv.conf`, no NSS) but
  numeric `connect()` works. Pick libraries accordingly: a client that resolves
  internally (Paho full C, libmosquitto) needs patching before its first byte;
  **MQTT-C (MIT)** takes a caller-owned socket and has no DNS, which is why it
  wins here over Paho embedded C (dual EPL/EDL, blocking-ish yield model) and
  wolfMQTT (GPL-3.0).
- Write your own tiny PAL: `sendall` bounded by a poll deadline, `recvall`
  returning 0 on `EAGAIN`. Then `mqtt_sync()` costs 1.4-2.9 ms on a 1 GHz
  Cortex-A8 and can be driven from a 50 ms GUI timer with no UI stall.
- Prove failure modes as well as success: closed port must fail in milliseconds
  (exit code != 0), unroutable address must hit the connect deadline. A probe
  that only ever reports success proves nothing.
- Keep test traffic explicitly isolated: unique client id and unique topic per
  run, never retained, and a documented topic prefix the user approved.

## 8b. Deliverable shape

This user's multi-agent projects (ChatGPT supervises, you implement):

- **Report language follows the task, not the chat.** Chat in Hungarian,
  report in English under `reports/` unless told otherwise.
- Report sections expected: task id, objective, environment versions, commands
  executed, files created/modified, a test matrix labelled VERIFIED /
  HUMAN VALIDATION REQUIRED / FAILED / NOT TESTED, errors and limitations,
  conclusions, proposed next steps, commit identifier.
- **Embedding the commit id:** commit the report, then a second tiny commit
  that replaces the placeholder with the first commit's hash and says so in its
  message. A commit cannot cite its own hash, and `--amend` moves it.
- Feature branch, push, no merge, no force-push. Commit the report only —
  never binaries or screen dumps.
- Finish the task, then stop and wait for supervisor approval. Do not start the
  next task on your own initiative.
