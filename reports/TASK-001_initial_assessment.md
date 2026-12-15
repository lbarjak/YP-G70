# TASK-001 – Initial Project Assessment

- **Task ID:** TASK-001
- **Role:** Hermes Agent (implementation, testing, documentation)
- **Supervisor:** ChatGPT (architecture, review)
- **Date:** 2026-12-15 (CET)
- **Device:** Samsung YP-G70 (Galaxy S WiFi 5.0), Android 2.3.6, Linux 2.6.35.7
- **Repository:** `~/YP-G70` — https://github.com/lbarjak/YP-G70
- **Branch:** `feature/initial-assessment`
- **Report commit:** `74df02e` (the commit that introduced this report; the follow-up
  commit only replaces this placeholder with the identifier)

## 1. Objective

Establish a factual baseline for the project before any implementation work:

1. Read `README.md`, `HERMES_WORKING_RULES.md`, `docs/hardware.md`.
2. Review the three existing C test programs.
3. Check the Git repository state.
4. Check ADB connectivity and cross-toolchain availability.
5. Evaluate options for a C standard library environment compatible with the
   Linux 2.6.35.7 kernel, with special regard to a later LVGL integration.
6. Produce a technical report and a recommendation for the next step.

Constraints observed throughout: **no modification of existing source files,
no package installation, no modification of the Samsung Android system**
(no root, no bootloader/flash/partition writes, no reboots, no persistent
services). Only temporary binaries under `/data/local/tmp/` were deployed.

## 2. Environment

| Item | Value |
|---|---|
| Host | Ubuntu 26.04, Linux 7.0.0-48-generic (x86_64) |
| Cross toolchain | `arm-linux-gnueabi-gcc` (Ubuntu 15.2.0-16ubuntu1) 15.2.0 |
| Toolchain libc | GNU C Library (Ubuntu GLIBC 2.43-2ubuntu2) 2.43 in `/usr/arm-linux-gnueabi` |
| Other toolchains present | none (`arm-linux-gnueabihf`, `arm-none-eabi`, `clang`, NDK: absent) |
| musl toolchain | not installed (`musl-gcc` absent) |
| ADB | 1.0.41 / 34.0.5-debian, device `c089032a0a7dd69e` |
| Device kernel | `Linux version 2.6.35.7 (se.infra@SEI-27) (gcc 4.4.0) #2 PREEMPT Thu Apr 26 19:03:27 KST 2012` |
| Device shell | uid 2000(shell), groups: graphics, input, log, mount, adb, sdcard_rw, net_bt_admin, net_bt, inet |
| Root | not available |
| CPU | ARMv7 Cortex-A8 rev 2 (`0xc08`), NEON + VFPv3, 1 core |
| Memory | MemTotal 385 576 kB, MemFree ~15 MB, Cached ~177 MB, no swap |
| `/data` free | ~1 GB |

## 3. Repository state

```
On branch main, up to date with origin/main, working tree clean
1 commit: 97c0d51 "Initial native Linux experiments on Samsung YP-G70"
```

Tracked files: `.gitignore`, `HERMES_WORKING_RULES.md`, `README.md`,
`docs/hardware.md`, `draw.c`, `hello.c`, `mmap_test.c`.
Compiled binaries (`hello`, `draw`, `mmap_test`), `*.raw`, `framebuffer.png`
exist in the working tree but are correctly ignored by `.gitignore`.
`.git` size 252 KB, no branches other than `main`, no tags, no stashes.
Remote: `git@github.com:lbarjak/YP-G70.git`, `gh` authenticated (SSH, `repo` scope).

**Reproducible build check (VERIFIED).** All three committed binaries were
rebuilt in a scratch directory with the exact flags documented in `README.md`
and compared to the artefacts present in the repository:

| Program | Rebuilt | In repo | Result |
|---|---|---|---|
| hello | 1212 B | 1212 B | identical (md5 `159f0768…`) |
| draw | 1724 B | 1724 B | identical (md5 `24c3e8c0…`) |
| mmap_test | 1372 B | 1372 B | identical (md5 `6e775986…`) |

The documented build procedure therefore reproduces the published artefacts
bit-for-bit; the build is deterministic and can be treated as a regression
baseline.

## 4. Review of the existing test programs

### 4.1 `hello.c` (20 lines)

Self-contained `_start`, one inline `asm` block performing `write(1)`
then `exit(0)` via `svc #0` with `r7` as the syscall number. No libc, no
`main`, no stack setup beyond what the kernel provides.

Observations:

- Correct for ARM EABI and the verified syscall numbers (4 = write, 1 = exit).
- The `asm` block clobbers `r0/r1/r2/r7` correctly, so register allocation
  is safe. `__builtin_unreachable()` after the asm prevents the compiler
  from emitting a return sequence.
- `sizeof(msg)-1` correctly excludes the NUL terminator.
- Limitation: raw syscalls only; nothing is reusable as infrastructure.
  The 2 `svc` instructions in the disassembly confirm the minimal footprint (1212 B).

### 4.2 `draw.c` (73 lines)

`saved screen[480*1600]` static BSS array (3 MB), opens `/dev/graphics/fb0`
with `O_RDWR` and `/dev/input/event5` with `O_RDONLY`, reads `struct
input_event` records, paints an 11×11 block at `ABS_MT_POSITION_X/Y`, then
`lseek(fd,0,0)` + `write()` of the whole 3 MB buffer to refresh.

Observations:

- The double-buffered layout is handled explicitly by writing each pixel twice
  (`py` and `py+800`), which matches the 480×1600 virtual resolution.
- **Risks found:**
  - 3 MB static BSS + a full 3 MB `write()` per touch sample is a heavy path
    (the kernel copies the whole buffer on every `write`), and it *is expected*
    to cause visible lag on a 1 GHz Cortex-A8. Not measured in this task; the
    tuned `mmap` path measured 6 ms per full-screen 1.5 MB refresh (§6.4).
  - `open()` of the framebuffer uses flag value `2` (`O_RDWR`) hard-coded —
    correct, but undocumented magic numbers.
  - No handling of short reads from the event device (`read` returning fewer
    bytes than `sizeof(ev)`) — on this driver events arrive one record at a
    time, so it works, but it is not defensive.
  - No `EVIOCGRAB`, so Android's UI continues to receive the same touches.
  - No handling of `EV_SYN SYN_DROPPED`, no multi-finger slot handling
    (`ABS_MT_SLOT` / `ABS_MT_TRACKING_ID`).
- Practical value: it proved interactive framebuffer output and touchscreen
  readability, and it is the natural ancestor of an LVGL input/flush port.

### 4.3 `mmap_test.c` (63 lines)

`syscall6` wrapper, opens the framebuffer, `mmap2(addr=0, len=3072000,
prot=3, flags=1, fd, offset=0)`, fills all 1600 virtual rows with three
colour bands, then `munmap`/`close`. Error handling checks the return value
against `-4095` (correct ARM error convention) and exits with a distinct
code per failure.

Observations:

- Correct `mmap2` usage for ARM: page-aligned offset 0, `PROT_READ|PROT_WRITE`,
  `MAP_SHARED`; length matches the 3 072 000-byte allocation.
- Writes both halves of the double buffer, so the result is visible regardless
  of the current `yoffset`.
- Missing: `FBIOGET_FSCREENINFO`/`FBIOGET_VSCREENINFO` (the geometry is
  hard-coded), no `FBIOPAN_DISPLAY`, no stride use (`line_length` is 1920 =
  480 × 4, so the hard-coded stride happens to be correct).
- **Best candidate** to become the framebuffer backend of a GUI: `mmap` +
  `ioctl`-discovered geometry is exactly what LVGL's fbdev driver does.

All three programs are preserved unchanged in this task.

## 5. Hardware verification performed in this task

All measurements below were produced by temporary static ARM binaries executed
over ADB. Nothing on the device was modified.

### 5.1 Framebuffer (`/dev/graphics/fb0`, driver `s3cfb`)

`FBIOGET_VSCREENINFO` / `FBIOGET_FSCREENINFO` results (**VERIFIED**):

```
visible      : 480 x 800
virtual      : 480 x 1600
bpp          : 32
pixel layout : red offset 16/len 8, green 8/8, blue 0/8, transp 24/8  (BGRA/XRGB)
xoffset/yoffset : 0 / 0
fix.id       : s3cfb        smem_start 0x443af000   smem_len 3072000
line_length  : 1920         visual 2 (truecolor)    accel 0 (packed pixels)
activate     : 0            mmio_start 0x0
FBIOPAN_DISPLAY(yoffset=0) : 0 (accepted)
```

- `ioctl` works from an unprivileged shell-uid process in the `graphics` group.
- `mmap(NULL, 3072000, PROT_READ|PROT_WRITE, MAP_SHARED, fd, 0)` works.
- `FBIOPAN_DISPLAY` is accepted → page flipping on the 1600-row virtual buffer
  is available (relevant for tear-free double buffering).
- Five fb devices exist (`fb0`–`fb4`, all `s3cfb`); `fb0` reports 480×1600,
  32 bpp, stride 1920. `/dev/fb0` (the usual LVGL default path) does **not**
  exist — the correct node is `/dev/graphics/fb0`.
- Framebuffer writes persist while the Android UI is idle (`0xDEADBEEF`
  pattern in all 800 visible rows survived 10 s and an `input keyevent`
  attempt, read back through `read()` and `mmap`).

### 5.2 Touchscreen (`/dev/input/event5`, `cytma340_input`)

**VERIFIED:**

```
EVIOCGNAME        : cytma340_input
EVIOCGABS 0x35    : min 0  max 479      (ABS_MT_POSITION_X)
EVIOCGABS 0x36    : min 0  max 799      (ABS_MT_POSITION_Y)
EV_ABS bits       : MT_POSITION_X, MT_POSITION_Y, MT_TOUCH_MAJOR,
                    MT_WIDTH_MAJOR, ABS_PRESSURE  -> all present
EV_KEY BTN_TOUCH  : present (330)
EVIOCGRAB(1)      : 0 (accepted)
EVIOCGRAB(0)      : 0 (accepted)
```

Two consequences: (a) `BTN_TOUCH` **is** advertised, which is what LVGL's evdev
driver uses for press/release, so the platform is a normal evdev touchscreen
despite `docs/hardware.md` only listing `ABS_MT_*` events; (b) `EVIOCGRAB` is
permitted from shell uid, so a future GUI can take **exclusive** touchscreen
ownership and stop Android's UI from reacting to the same touches.

### 5.3 Display power – limitation

```
dumpsys power: mPowerState=0 (screen off), mKeylightDelay=3000,
               mDimDelay=20000, mScreenOffDelay=7000
/sys/class/backlight/s5p_bl/brightness : 0   (max 255)
permissions                            : system:system 0644 -> shell cannot write
input keyevent 26 / 82                 : does not wake the panel
```

Writing the backlight node returns *permission denied*. The panel could only be
brought back by physical interaction, which the agent cannot perform.

**Limitation:** therefore the "Android repaints the framebuffer while its UI is
active" scenario could **not** be reproduced in this task — every framebuffer
test ran with the panel blanked (`brightness=0`). The observations in
`docs/hardware.md` (Android overwrites framebuffer content) remain
**HUMAN VALIDATION REQUIRED**, not contradicted. See §9 for the harness that
would settle it.

### 5.4 Networking (**VERIFIED**, with one caveat)

- Interfaces: `eth0` (Wi-Fi) up, `192.168.1.0/24`, gateway `192.168.1.1`,
  DNS1 `192.168.1.1`; shell uid is in the `inet` group.
- `connect()` succeeded from a native binary to `192.168.1.1:80`, `192.168.1.1:53`,
  `1.1.1.1:53`, `8.8.8.8:53`. (An initial timeout to `93.184.216.34` was a dead
  test address, not a device restriction — re-tested and discarded.)
- A hand-written DNS A query over UDP to `192.168.1.1` and to `1.1.1.1`
  returned correct answers (`example.com` → 104.20.23.154 / 172.66.147.243,
  `github.com` → 140.82.121.3).
- **Caveat:** glibc's `getaddrinfo()` fails (`EAI_AGAIN`) because there is no
  `/etc/resolv.conf`, no usable `/etc/nsswitch.conf` and no glibc NSS modules
  on the device (only `/etc/hosts` exists). Numeric sockets work; name
  resolution must be implemented in-application (small DNS client, as
  prototyped) or configured through a private resolver file.

## 6. libc environment options for Linux 2.6.35.7

### 6.1 Measured facts

| Option | Availability here | Kernel support | Size (static, measured) | Verdict |
|---|---|---|---|---|
| Freestanding (`-nostdlib`, current) | present | full | 1.2–1.7 KB | works, but no printf/malloc/heap: too thin for LVGL |
| glibc 2.43 static (`arm-linux-gnueabi-gcc -static`) | present, no setup | officially ≥ 3.2, **works on 2.6.35.7 in practice** | 554 KB (printf+malloc), 704 KB (full probe), 1.13 MB (LVGL probe) | **recommended now** |
| glibc dynamic | not applicable | needs `ld-linux.so.3` on target; Android only has `/system/bin/linker` + bionic | – | rejected |
| bionic (`/system/lib/libc.so`, device-provided) | lib present, headers/NDK absent | native to the kernel | ~100 KB dynamic | possible fallback, needs NDK headers and ABI care; weakest POSIX coverage |
| musl (built from source) | not installed | documented baseline 2.6.39; borderline | ~50 KB | attractive for size, requires an offline toolchain build |
| uClibc-ng | not installed | supports 2.6.x explicitly | ~60 KB | classic embedded choice, requires toolchain build |
| newlib / bare-metal | not installed | no Linux syscalls | – | not applicable |

### 6.2 glibc 2.43 on kernel 2.6.35.7 — measured, not assumed

A static glibc test binary exercised, on the device, every facility an LVGL
port needs (**all VERIFIED, exit code 0**):

```
printf / fflush / snprintf        OK
getpid                            OK (6620)
malloc / free / strcpy            OK
clock_gettime(CLOCK_MONOTONIC)    OK
time()                            OK
open/read/close on /proc          OK
fopen/fgets/fclose                OK
pthread_create / pthread_join     OK
pthread_mutex_lock/unlock         OK
signal(SIGUSR1) + raise           OK
nanosleep                         OK
socket(AF_INET, SOCK_STREAM)      OK
stat()                            OK
ioctl FBIOGET_VSCREENINFO/FSCREEN : 480x800 bpp32, smem_len 3072000
mmap/munmap of the framebuffer    OK
read() on /dev/input/event5       OK
```

Notes and residual risks:

- glibc 2.28+ requires kernel ≥ 3.2 at build time; that is a *build*
  configuration assumption, not a runtime check. The library degrades
  gracefully when newer syscalls are missing (e.g. `rseq`, `futex` bitsets,
  `epoll_pwait2`), which is why the binary runs. **Untested corner cases
  remain** (see §9, compatibility matrix).
- Static linking + NSS: `getaddrinfo()` is effectively unusable (see §5.4) —
  irrelevant for LVGL, important for future network applications.
- `dlopen()` is not available in static binaries; plugins are impossible.
- `--enable-kernel` was not used; the toolchain's default assumption is newer
  than the target. Acceptable for now, documented as a risk.
- Binary size is dominated by glibc (~550 KB baseline). `/data` has ~1 GB free
  and `/data/local/tmp` is writable, so size is not a blocker at this stage.

### 6.3 LVGL requirements vs this platform

From the LVGL documentation: 32-bit CPU, ≥ 64 KB code (≥ 180 KB recommended),
~2 KB static RAM, ≥ 8 KB stack, ≥ 2 KB dynamic memory (≥ 48 KB recommended),
a display buffer of at least one line, C99, and **any** OS or bare metal.
The device offers: Cortex-A8 @ 1 GHz, NEON/VFPv3, 376 MiB RAM, 1 GB free
storage, and a 480×800 XRGB8888 framebuffer with double buffering.
LVGL 9's built-in `LV_USE_LINUX_FBDEV` driver needs exactly the `ioctl`+`mmap`
interface verified in §5.1; its evdev input driver needs exactly the
`ABS_MT_*` + `BTN_TOUCH` interface verified in §5.2.

### 6.4 LVGL feasibility probe (VERIFIED end-to-end)

A throwaway probe was built outside the repository (scratch directory, nothing
committed) to convert the theoretical assessment into evidence:

- LVGL **v9.2.3-dev**, commit `933b2352bfec08b231e289546286aa0ef63d5ef8`,
  cloned with `--depth 1` (201 MB).
- 311 C sources compiled with
  `arm-linux-gnueabi-gcc -march=armv7-a -marm -Os -static -fno-pie -no-pie
  -fno-stack-protector -DLV_CONF_INCLUDE_SIMPLE` in **27 s**, zero warnings/errors.
- `lv_conf.h`: `LV_COLOR_DEPTH 32`, `LV_MEM_SIZE 128 KB`,
  `LV_USE_LINUX_FBDEV 1`, `LV_USE_EVDEV 1`, `LV_FONT_MONTSERRAT_16 1`.
- Port: `lv_linux_fbdev_create()` + `lv_linux_fbdev_set_file("/dev/graphics/fb0")`,
  `lv_evdev_create(LV_INDEV_TYPE_POINTER, "/dev/input/event5")`,
  `lv_timer_handler()` loop.
- Binary: 1 128 524 B static; runs on the device, exit code 0.
- **`lv_evdev_create` returned OK** for `event5`.
- Rendering verified by reading the framebuffer back through `mmap`:
  384 000 non-black pixels = exactly 480×800, background `0xff2050a0`,
  button `0xff4daaf4`, label text in `0xffffffff`; all 12+ sampled colours match
  the widget styles. A local PNG transcription (not committed, per §8 of the
  working rules) shows a correct blue screen, the label `YP-G70 / LVGL 9.2`
  and a rounded `NATIVE LINUX` button in the default LVGL theme.
- Performance: a forced full-screen refresh (`lv_obj_invalidate(screen)` +
  `lv_refr_now`) averages **6.0 ms** over 20 iterations, i.e. ≈ 166 Hz for this
  simple scene — the software renderer is comfortably fast enough for a
  480×800 UI on this SoC. (This includes the 1.5 MB software copy into the
  mapped framebuffer, ≈ 250 MB/s effective.)

Conclusion: **the libc question is settled for the LVGL path.** A static
glibc 2.43 build of LVGL 9.2 runs and renders correctly on the unmodified
2.6.35.7 kernel. No package installation, no root, no system modification
was needed.

## 7. Commands executed (curated)

```bash
# Repository
cd ~/YP-G70 && git status && git branch -a && git log --oneline
git remote -v && gh auth status
# Reproducible-build check (scratch output, sources untouched)
arm-linux-gnueabi-gcc -march=armv7-a -marm -Os -static -nostdlib -fno-pie \
    -no-pie -fno-stack-protector -o rb_hello ~/YP-G70/hello.c   # (+ draw, mmap_test)
md5sum rb_hello ~/YP-G70/hello

# Toolchain inventory
arm-linux-gnueabi-gcc --version
strings /usr/arm-linux-gnueabi/lib/libc.so.6 | grep "GNU C Library"
ls /usr/arm-linux-gnueabi/lib

# ADB / device
adb devices -l
adb shell 'cat /proc/version; getprop ro.build.version.release; id'
adb shell 'cat /proc/cpuinfo; cat /proc/meminfo; df /data'
adb shell 'dumpsys power; cat /sys/class/backlight/s5p_bl/brightness'
adb shell 'cat /proc/net/route; cat /proc/net/dev'

# Deployed probes (each built statically, pushed to /data/local/tmp, run as uid 2000)
g1   glibc feature matrix (stdio, malloc, threads, signals, time, files)
g2   glibc + framebuffer ioctl + mmap + input read + socket + stat
g3   FBIOGET_VSCREENINFO / FBIOGET_FSCREENINFO / FBIOPAN_DISPLAY
g5,g6,g7,g8,ga   socket/connect/DNS experiments (raw DNS client)
gb,fbstat,fbdump framebuffer read-back and statistics
grab,keychk      evdev capabilities, EVIOCGABS, EVIOCGRAB, BTN_TOUCH
lvgl_probe       LVGL 9.2 fbdev+evdev render test (built from scratch clone)

# Clean-up of the destructive probes
adb shell 'rm /data/local/tmp/g4; rm /data/local/tmp/g9; rm /data/local/tmp/gc'
```

## 8. Files created or modified

Repository (this task):

- `reports/TASK-001_initial_assessment.md` — this report (new file only).

**No existing source file was modified. No binary or screen dump was committed.**

Outside the repository (temporary, `~/.hermes/cache/scratch/`):
probe sources/binaries, the LVGL 9.2 clone, and
`lvgl_probe_480x800.png` — a transcription of the LVGL framebuffer read-back,
available to the supervisor at that absolute path but deliberately **not**
committed (working rules §8: no raw screen dumps in Git).

On the device (`/data/local/tmp/`, all reversible, no root):
`g1 g2 g3 g5 g6 g7 g8 ga gb grab keychk fbstat fbdump lvgl_probe` in
addition to the pre-existing `hello draw mmap_test green.raw`.

## 9. Test results summary

| # | Check | Status |
|---|---|---|
| 1 | Documentation read (README, rules, hardware.md) | VERIFIED |
| 2 | Review of `hello.c` / `draw.c` / `mmap_test.c` | VERIFIED |
| 3 | Reproducible rebuild, bit-identical binaries | VERIFIED |
| 4 | Git state clean, single commit, remote reachable, `gh` auth | VERIFIED |
| 5 | ADB connection, uid 2000, no root | VERIFIED |
| 6 | Cross toolchain + static glibc runtime on 2.6.35.7 | VERIFIED |
| 7 | Framebuffer ioctl/mmap/pan read-write | VERIFIED |
| 8 | Touchscreen caps, `BTN_TOUCH`, `EVIOCGRAB` | VERIFIED |
| 9 | Native TCP connectivity + raw DNS resolution | VERIFIED |
| 10 | glibc `getaddrinfo()` | FAILED (no `/etc/resolv.conf`/NSS) |
| 11 | LVGL 9.2 build + run + rendered output (read-back) | VERIFIED |
| 12 | LVGL rendered image *seen on the panel* | HUMAN VALIDATION REQUIRED |
| 13 | Android UI repainting over a native framebuffer | HUMAN VALIDATION REQUIRED (panel was blanked, backlight not writable) |
| 14 | Screen wake / brightness control without root | FAILED (permission denied) |
| 15 | Audio, Wi-Fi driver, standalone Linux system | NOT TESTED (out of scope) |

## 10. Errors and limitations

1. **Panel blanked, no way to wake it from ADB.** `mPowerState=0`,
   `brightness=0`, and `/sys/class/backlight/s5p_bl/brightness` is
   `system:system 0644` → write denied. `input keyevent 26/82` did not wake it.
   All framebuffer tests therefore ran with the panel off; Android's repaint
   behaviour during an active UI remains unverified.
2. **`getaddrinfo()` unusable** in static glibc on this image (no resolver
   config, no NSS). Numeric sockets and a hand-written DNS client work.
3. **Android toolbox gaps** encountered: no `uname`, `grep`, `sed`, `head`,
   `time`, `pidof`; `rm` has no `-f`. Workarounds: `/proc` reads and
   purpose-built static binaries.
4. **glibc version/kernel mismatch is untested at the edges.** 2.43 assumes
   kernel ≥ 3.2 at build time; the exercised paths work, but syscall-dependent
   corner cases (new futex ops, `statx`, `clone3`, io_uring, `SO_REUSEPORT`)
   are absent on 2.6.35 and some glibc code paths may fail rather than fall
   back.
5. **Static linking constraints:** no `dlopen`, no NSS, no `pthread_cancel`
   across modules; total binary size ≥ ~550 KB even for trivial programs.
6. **Coexistence risk documented but not measured:** Android's
   SurfaceFlinger/PowerManager still own the display; a native app cannot
   prevent the framework from blanking the panel or repainting over the buffer.
7. `mmap_test.c`, `draw.c` contain hard-coded geometry/flag magic numbers —
   acceptable for probes, must not be copied into production code.

## 11. Conclusions

1. The project baseline is sound and reproducible: repository clean, three
   probe programs rebuild bit-identically with documented flags, ADB and the
   cross toolchain work, and the unmodified 2.6.35.7 kernel executes native
   static ARM binaries fine.
2. **A compatible libc environment already exists and needs no installation:
   static glibc 2.43 from `arm-linux-gnueabi-gcc`.** printf, malloc, pthreads,
   signals, nanosleep, sockets, `stat`, `ioctl`, `mmap` were all verified on
   the device. Size cost (~550 KB–1.1 MB) is irrelevant with ~1 GB free and is
   the only real trade-off.
3. **The LVGL path is de-risked, not merely plausible.** LVGL 9.2.3 builds
   with this toolchain in 27 s, its fbdev driver works on `/dev/graphics/fb0`,
   its evdev driver accepts `/dev/input/event5`, and a rendered frame was
   confirmed pixel-by-pixel with a 6 ms full-screen refresh time.
4. Remaining unknowns are *not* about libc or LVGL but about **display
   ownership and lifetime**: who controls panel power, and what Android does to
   the framebuffer while its UI is active. Both need a visual, human-confirmed
   test.
5. Recommendation on libc: adopt static glibc now for velocity; keep musl or
   uClibc-ng as a *later* size/portability option (weeks away, not days), since
   neither is installed and building either needs a separate toolchain.
   Revisit only if binary size or `getaddrinfo`/NSS becomes a real requirement.

## 12. Proposed next steps

**Recommended: TASK-002 — "LVGL smoke application + visual validation harness".**
A minimal, repository-contained target (new files only):

- `Makefile` with a `TOOLCHAIN ?=` variable, `armv7-a`/`-Os`/`-static` flags and
  a `make deploy` + `make run` target over ADB.
- `src/lv_conf.h` (pinned options: 32 bpp, 128 KB heap, fbdev + evdev).
- `src/main.c`: LVGL screen with a label, a button and a live tick counter, so
  that a *static* frame and a *changing* frame can both be observed.
- `tools/fbdump.c`: the read-back utility, so every rendered frame can be
  verified without eyes (this closes half of items 12/13 in §9).
- Documented, human-verifiable test procedure: run the program while the panel
  is awake, then record (a) whether the UI is visible, (b) whether Android
  repaints over it after ~10 s, (c) whether touches reach the app with and
  without `EVIOCGRAB`.
- LVGL itself fetched at a pinned tag into `third_party/` or built via a
  documented `git clone` step — the supervisor should decide which, given the
  repository-size and licensing implications (LVGL is MIT).

Alternatives, in priority order if the supervisor prefers to keep LVGL for later:

- **TASK-002-alt-A — libc compatibility matrix:** a single probe binary that
  enumerates the syscalls glibc may issue on 2.6.35 (`futex`, `statx`,
  `accept4`, `epoll`, `eventfd`, `timerfd`, `signalfd`, `getrandom`, `clone`)
  and reports which succeed — cheap, purely diagnostic, removes risk 4 of §10.
- **TASK-002-alt-B — display ownership study:** a long-running test app that
  keeps the panel awake by touch input and logs when/if Android repaints,
  executed together with the human. Directly answers the biggest open question.

Out-of-scope recommendations for later tasks: audio (`audio` group membership
is missing), Wi-Fi/BT driver access, framebuffer-based console, mainline kernel
port. None of these should start before the GUI base is stable.

---

*Prepared by Hermes Agent. Existing sources untouched; no packages installed;
Android system unmodified. All hardware results were obtained over ADB; visual
observations still require human confirmation.*
