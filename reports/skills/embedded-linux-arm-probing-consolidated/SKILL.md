---
name: embedded-linux-arm-probing
description: "Use when probing embedded ARM Linux/Android devices."
version: 2.0.2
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

Getting native binaries onto ARM Linux/Android hardware with a vendor kernel
(typically 2.6.x–3.x), measuring what the platform actually does, and reporting it
— over ADB, without root, without modifying the device.

**Evidence tags.** Every claim in this skill carries one, and a claim without a tag
is a hypothesis. Keep the distinction in reports too; it is the difference between a
finding and a guess.

| Tag | Means |
|---|---|
| `[V]` | **verified** — measured on a named device, reproducible with the commands given |
| `[O]` | **human observation** — the owner said it works; the agent could not see it |
| `[H]` | **hypothesis** — plausible, untested; say so before anyone builds on it |
| `[P]` | **project policy** — a rule of the engagement, not a fact about hardware |
| `[N]` | **not tested** — explicitly unverified, with the reason |

## 0. Ground rules `[P]`

- **Static linking first.** Android targets have no `ld-linux.so`, only
  `/system/bin/linker` + bionic, so a dynamically linked glibc binary cannot run.
  `-march=armv7-a -marm -Os -static -fno-pie -no-pie`.
- **Do not disable the stack protector by default.** Add `-fno-stack-protector` (and
  `-nostdlib`) only for freestanding probes that have no libc; a normal static
  libc application keeps the toolchain default. The older blanket flag was wrong.
- **Deploy only to a writable non-system directory** (`/data/local/tmp/`), `chmod
  755`, run as shell uid. No root, no partition writes, no bootloader/flash work, no
  reboots, no persistent services unless the user approved it explicitly.
- **Never report a physical observation as verified.** You cannot see the panel or
  touch the screen. Label results, and let the owner close the loop.
- **A safety gate that goes unanswered is a NO.** Ask once; if no answer arrives, fall
  back to the smallest thing that cannot act on the world (host tests, a harness with
  no network and no input device) and mark device items `[N]`. Deployed is not
  executed, and silence is not consent.
- **Never replay input against a live actuator.** A recorded tap replay is a test
  tool: it may drive a decoder, a widget tree or a simulator, never a topic that
  moves real hardware. Physical switching belongs to the owner.
- **Configuration is not authorisation.** A topic written in a config file says where
  a message would go, not that anyone may send it.
- **Keep the repo clean:** no raw frame dumps, no binaries, no credentials. Approved,
  sanitised screenshots may be published; raw dumps never.

## 1. Baseline before writing code `[P]`

1. Read the project docs (README, working rules, hardware notes) and note what is
   already claimed verified — claims you re-measure become evidence; claims you cannot
   re-measure stay human-validated.
2. `git status`, `git branch -a`, `git log --oneline`, `gh auth status`.
3. **Reproducible-build check:** rebuild every committed probe into a scratch dir with
   the documented flags and compare (`md5sum`) against the shipped artefact.
   Bit-identical output proves the documented flags are the baseline; a mismatch means
   the documentation is stale.
4. **Deploy and verify, every time.** `adb push` skips a file whose size and mtime
   match the remote copy — and static binaries often come out the same size twice in a
   row, so a stale build can look current (`[V]`, this project: 1 119 372 bytes every
   build, push silently skipped). Delete first, push, then check:

   ```bash
   adb shell rm /data/local/tmp/app            # toolbox rm rejects -f
   adb push build/app /data/local/tmp/app      # must print "1 file pushed"
   adb shell ls -l /data/local/tmp/app         # size must match the local file
   ```

## 2. Choose the libc by measurement, not by spec sheets

- A toolchain's documented minimum kernel is a *build-time* assumption; glibc
  `--enable-kernel` only changes which fallbacks are compiled in. Static glibc 2.43
  ran correctly on a 2.6.35 vendor kernel `[V]` — probe the facilities you need
  before switching to musl/uClibc-ng/newlib, a detour that usually buys only size.
- Matrix worth running once per target: `printf`, `snprintf`, `malloc`, `getpid`,
  `clock_gettime`, `time`, `open/read/write`, `fopen/fgets`,
  `pthread_create/join`, `pthread_mutex`, `signal`+`raise`, `nanosleep`, `socket`,
  `stat`, `ioctl`, `mmap/munmap`.
- **Name-failure, not folklore.** `getaddrinfo()` failed on **this image** `[V]`: no
  `/etc/resolv.conf`, no `/etc/nsswitch.conf`, no NSS modules. Beyond that image, a
  *static* binary cannot load NSS plugins at runtime (same reason as `dlopen`), which
  is a property of static linking rather than of Android `[V]`. Numeric `connect()`
  and `inet_pton()` work. Check the resolver files before writing a blocker, and do
  not generalise one image's gap into "DNS is dead on Android".
- **Do not design a static binary around `dlopen()`.** A statically linked process
  carries no dynamic loader, so there is nothing to load a shared object into — that is
  a structural argument `[H]`, not a measurement: **we never attempted it here** `[N]`.
  If you need plugins, ship a dynamically linked binary against Android's linker
  (`bionic`) instead, and verify load behaviour on the target before building on it.
  Link your code in when the answer is "no".
- Sizes to quote: static glibc baseline ≈ 550 KB, libc feature probe ≈ 700 KB, a
  mid-size GUI library ≈ 1.1 MB. Compare with `df /data` before calling size a
  problem.

Depth (kernel-era syscall gaps, libc trade-offs, toolbox substitutions, a DNS
recipe without a resolver file): `references/legacy-arm-linux-notes.md`.

## 3. Probe with binaries, not shell one-liners

Old Android `toolbox` is missing `uname`, `grep`, `sed`, `head`, `pidof`; `rm`
rejects `-f` (and answers "Read-only file system", which is about the flag, not the
volume) `[V]`. **`kill -TERM` is silently ignored** — use `kill -15` or the process
looks hung `[V]`. Backgrounding with `cmd &` from `adb shell` does not survive the
shell exiting; keep a separate long-lived session instead.

Anything you would express as a shell pipeline becomes a tiny static C program that
reads `/proc` and prints. Batch the whole cycle so a missing utility cannot strand
you:

```bash
arm-linux-gnueabi-gcc -march=armv7-a -marm -Os -static -fno-pie -no-pie \
    -o probe probe.c && \
adb push probe /data/local/tmp/probe >/dev/null && \
adb shell 'chmod 755 /data/local/tmp/probe; /data/local/tmp/probe; echo EXIT=$?'
```

Print value **and** `errno` (`errno=%d (%s)`); a negative return alone is ambiguous,
and a dead test endpoint looks exactly like a platform restriction.

**`popen()` and `system()` do not work from a native binary here** `[V]`: both
hard-code `/bin/sh`, and this image has only `/system/bin/sh`, so `popen()` returns
NULL with nothing useful in `errno`. If you must shell out, name the interpreter:

```c
execl("/system/bin/sh", "sh", "-c", cmd, (char *)NULL);
```

## 4. Framebuffer

- **Discover the node; do not assume `/dev/fb0`.** Samsung `s3cfb` exposes
  `/dev/graphics/fb0` (plus `fb1…fb4`) and no `/dev/fb0` `[V]`. GUI libraries that
  default to `/dev/fb0` need the path overridden.
- Always `FBIOGET_VSCREENINFO` + `FBIOGET_FSCREENINFO`; never hard-code geometry.
  Record visible vs virtual `yres`, `line_length` (real stride), `smem_len`, pixel
  component offsets (BGRA vs RGBA), `accel`.
- **Do not mmap an unconfigured window.** A driver can register `fb0..fb4` where only
  fb0 has memory: check `smem_start`/`smem_len` first, `pread()` (fails `ENODEV` on
  the unconfigured ones) and treat anything with `smem_len == 0` as unusable. Mapping
  it anyway returns garbage — ARM opcodes from physical 0 were read that way `[V]`.
- **`FBIOPAN_DISPLAY` returning 0 does not prove a page flip happened**, and even a
  flip proves nothing about tearing. It means the driver accepted the request. Read
  `yoffset` back and count changes over time if you need to know `[V]`: on this
  device the driver never flipped until a much later build, and the acceptance was
  constant. Claim coherence from construction (one memcpy from one buffer), never from
  a captured frame.
- **Verify writes through an independent path**: `pread()` on the fd, not the same
  mapping the drawing code used.
- **Never zero or restore Android's framebuffer on exit.** The panel is the
  framework's; writing a remembered snapshot back "to be tidy" fights the compositor
  and reintroduces stale content. Leave your frame, or stop drawing and let the
  framework repaint — `[P]`, decided after trying the alternative.
- Starter probe (ioctls, mmap with the smem guard, read-back via `pread`, evdev
  caps/grab): `templates/fbdev_evdev_probe.c`.

## 5. Input (evdev)

- **Decode contact from observed events, never from advertised capability.** A
  Cypress CYTMA340 on Android 2.3 advertises `BTN_TOUCH` (bit 330) and never emits
  `EV_KEY`: it is a Type A device whose only contact signal is `ABS_MT_TOUCH_MAJOR`
  (0x0a down, 0x00 up), frames closed by `SYN_MT_REPORT` + `SYN_REPORT` `[V]`.
  Gating on `have_btn_touch` disables all input while coordinates still update — the
  UI looks alive and nothing fires. Gate on *seen* events, commit at `SYN_REPORT`.
- **Deliver one frame per read callback and set `data->continue_reading`** (LVGL 9)
  while more are queued; draining the fd collapses press+release into "released".
- **Size `EVIOCGBIT` buffers to the highest bit you query** (`BTN_TOUCH` is 330, so
  `EV_KEY` needs ≥ 42 bytes; use 96). A short buffer indexes out of bounds and
  reports a confident "no key events" `[V]`.
- `EVIOCGRAB(1)` gives exclusive access from the shell uid when it is in the `input`
  group; the kernel drops it when the last fd closes, so abnormal death needs no
  watchdog. **Holding it while the keyguard is up takes the touchscreen away from the
  lock screen** — release it on sleep/lock (§8).
- `EVIOCGABS` per axis gives min/max; if they match the display, no scaling needed.
- **Replay traces are test scaffolding, not a remote control**: a `--replay` mode may
  drive a decoder, a widget tree or a simulator; it must never drive a topic that
  moves real hardware `[P]`.

## 6. Seeing without eyes

1. Dump on the device, pull the file: `adb shell '/data/local/tmp/fbdump --out /data/local/tmp/f.raw'`
   then `adb pull`. **Never pipe binary through `adb shell`** — it merges stderr into
   stdout and can rewrite `0x0a` as `0x0d 0x0a`; a 1 536 000-byte frame arrived as
   1 538 594 and looked like a rainbow-corrupted panel `[V]`. Always assert the byte
   count.
2. Convert on the host. `PIL` is usually available; `Image.frombytes('RGBA', size,
   raw, 'raw', 'BGRA')` decodes the s3cfb byte order directly `[V]`. Keep a
   standard-library converter (`zlib` + filter bytes) for hosts without PIL.
3. **Pixel statistics are the hard evidence** (non-black count, unique colours, centre
   samples); the vision check on the PNG confirms legibility and layout.
4. Raw dumps and PNGs never go into the repo — scratch dir, path in the report.
   Approved, sanitised screenshots may be published with the report `[P]`.
5. Leave the device in a stated state and say what it is: a bright test frame the
   human can wake the panel and look at, or nothing drawn. Do not "restore" the
   framework's screen (§4).

## 7. Display coexistence — the usual wall

- **Framebuffer numbering is not layer order.** Check `smem_start`/`smem_len` per
  device (§4); unconfigured windows are not overlays, and taking one needs kernel work.
- **Double buffering plus damage-only repaint leaves stale pixels.** With a 480×1600
  virtual buffer, dump both halves: the off-screen half often holds your own earlier
  drawing mixed into the vendor UI `[V]`. That is what users describe as "my UI shows
  through the lock screen" — not a transparent overlay.
- Identify the compositor by evidence: the vendor may ship
  `/system/bin/surfaceflinger` without running it (service answered by
  `system_server`); check `ps`/`/proc/*/cmdline`.
- **Reserve the framework's strip instead of overwriting it.** Give the toolkit a
  `xres × (yres − y_offset)` surface (480×762 for a 38-row status bar), shift every
  flush and full-frame blit down by `y_offset`, and make the row-range helper refuse
  to name a row below it. Prove it by hashing the strip rows in **both** pages before
  and after a run `[V]`. Shrink the shadow buffer with the surface, not the panel.
- **A touch that leaves the surface must release, not vanish.** Ignore a press that
  starts outside, emit a release at the boundary when an active press leaves, and
  always deliver a release once a press was delivered. That is arithmetic plus one
  flag in a struct with no LVGL and no fds — unit test it.
- **A full 480×800 frame copy costs 6.5 ms isolated and 14–16 ms sustained** on s3cfb
  `[V]`; the *reason* (contention with scan-out rather than bandwidth) is a hypothesis
  `[H]`. Budget: 1 Hz ≈ free, 5 Hz ≈ +6 % CPU, 25 Hz ≈ +28 % `[V]`.
- **Display ownership was not obtainable from user space** on this device `[V]`:
  the compositor keeps the panel whatever a native app writes. Whether *root* would
  change that was never tested `[N]` — do not reassert it as fact, and do not plan a
  feature that depends on either answer. Behave as a co-tenant.
- **Put every new object file in every link line** that uses the port — both the app
  source list and the shared-object list. A `viewport.o` added to one and not the
  other fails at link time with an error that points at the wrong place `[V]`.

## 8. Sleep, screen power and the keyguard

Measured on this device `[V]`; treat the numbers as an order of magnitude, the method
as the transferable part. **The costs are wall-clock time, not CPU time.** A `dumpsys`
call is mostly waiting on the service, so what it really does is block the caller —
quote it as latency, never as load. How much CPU the call itself consumes was not
measured `[N]`.

| Question | Interface | Median wall time | Note |
|---|---|---|---|
| panel lit? | `/sys/class/backlight/<drv>/brightness` | **≈2 ms**, 18 samples | no fork; `shell` can read |
| display state | `dumpsys power` → `mPowerState` | **≈62 ms** | fork + exec + binder |
| keyguard up? | `dumpsys window` → `Keyguard … visible=` | **≈87 ms** | the expensive one |

- **`/bin/sh` does not exist** on this image; only `/system/bin/sh`. `popen()`,
  `system()` and anything that assumes the POSIX path fail instantly and silently
  `[V]` (§3).
- **`mPowerState` is not the lock state.** Screen on with the keyguard up is a normal,
  separate condition: derive it from the Keyguard window's `visible` flag, or you will
  treat a locked screen as usable `[V]`.
- Poll the cheap signal continuously, the expensive one only where it gates something
  (the resume path). Polling `dumpsys` at 1 Hz costs 6–15 % CPU for a signal that
  changes twice an hour.
- **Any polling detector has a window.** Screen-off noticed at 2 Hz means up to 0.5 s
  where the app still holds the grab and the panel is dark; at 1 Hz for the keyguard,
  up to a second of wrong state. State the window in the report instead of claiming
  safety, and give the operator a way to bypass the whole mechanism.
- A fail-closed lifecycle that follows from this: `ACTIVE → SUSPENDED` on screen-off
  **or** lock (release `EVIOCGRAB`, drop queued input, cancel a queued command,
  invalidate confirmed state, stop presenting), `SUSPENDED → RESUMING` only when the
  screen is on *and* the keyguard is provably gone, and `RESUMING → ACTIVE` only after
  **new** feedback. Unit-test the machine exhaustively; wire nothing into it that the
  machine cannot see.
- **Keep the toolkit's timers running while suspended.** They are what pumps network
  events into the state machine; skipping them for "no drawing" deadlocks the resume
  path `[V]` (found on hardware, not in tests). Skip *presenting*, not pumping.
- These transitions are hard to verify: an idle panel may never sleep on its own
  (10 minutes of sampling, no transition `[N]`), and forcing it needs input injection
  or a power-setting change. Design for human validation and ship the feature opt-in.

## 9. Networking and MQTT

- **Never publish from inside an MQTT-C publish callback.** `mqtt_sync()` holds a
  non-recursive client mutex while it invokes the callback and `mqtt_publish()` takes
  the same one: the process freezes on the first inbound message and looks like a
  network stall. Set a flag, publish from the loop `[V]`.
- **Keep the GUI thread off the socket.** A worker thread with two bounded queues
  (commands out, events in) and a non-blocking PAL; then connect/send latency cannot
  stall rendering.
- **Topics belong to configuration, not to string building.** Derive nothing from a
  session name at runtime: validate an explicit list of exact topics, subscribe only
  those, route inbound messages by exact match, and refuse wildcards `[V]`. A missing
  prefix silently publishes outside the approved namespace and every symptom points at
  the network instead of the string.
- **No optimistic state.** The display shows what the actuator last reported, never
  what a command asked for. A tap produces `WAIT`; the confirmation produces `ON` or
  `OFF`; a timeout leaves the last confirmed state alone and says `TIMEOUT`.
- **No replay after a reconnect:** clear the command queue on every connect/disconnect.
- Prove failure modes, not just success: closed port fails in milliseconds, unroutable
  address hits the connect deadline. Test traffic gets a unique client id and a topic
  prefix the owner approved, never retained.

## 10. Deliverable shape `[P]`

- **Report language follows the task, not the chat.** Chat in Hungarian (this user),
  report in English under `reports/`.
- Sections: task id, objective, environment versions, commands executed, files
  touched, a test matrix labelled `[V]`/`[O]`/`[H]`/`[N]`, errors and limitations,
  conclusions, next steps, commit id.
- **Embedding the commit id:** commit the report, then a tiny second commit that
  replaces the placeholder with the first commit's hash and says so. A commit cannot
  cite its own hash and `--amend` moves it.
- Feature branch, push, no merge, no force-push. Commit reports and sources, never
  binaries or raw dumps.
- Finish, then stop and wait; do not start the next task on your own initiative.
- **Re-read your own instructions before following them.** This project shipped a
  `rm -f` deployment line that the same skill had documented as broken months
  earlier: the knowledge existed, the habit did not. When a procedure is written down,
  execute it from the written form, not from memory `[P]`.

## References

- `references/legacy-arm-linux-notes.md` — libc options, syscall-era gaps, toolbox
  substitutions, DNS without a resolver file.
- `references/s5pc110-device-notes.md` — the dated, device-specific facts this skill
  was grown from (S5PC110 / Android 2.3.6 / s3cfb): nodes, geometry, timings, power
  management values, boot chain summary.
- `references/boot-chain-and-firmware.md` — boot chain, firmware provenance,
  identifying a vendor backport statically, proving a kernel facility is compiled out.
- `templates/fbdev_evdev_probe.c` — combined framebuffer + evdev probe with the
  guards described above.
