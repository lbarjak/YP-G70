# LVGL build environment

Everything needed to rebuild the on-device application from a clean checkout.

## Host requirements

| Component | Version used | Notes |
|---|---|---|
| Host OS | Ubuntu 26.04, x86_64 | |
| Cross compiler | `arm-linux-gnueabi-gcc` 15.2.0 | `gcc-arm-linux-gnueabi` / `binutils-arm-linux-gnueabi` |
| Cross libc | glibc 2.43 (`/usr/arm-linux-gnueabi`) | linked **statically** |
| `make`, `git`, `python3` | any recent | python3 only for `tools/raw_to_png.py` (stdlib only) |
| `adb` | 1.0.41 / 34.0.5-debian | only for deploy/run |

No packages need to be installed on the device, and nothing is compiled there.

## LVGL

| Item | Value |
|---|---|
| Project | LVGL — https://github.com/lvgl/lvgl |
| Version | **v9.2.2** |
| Commit | `7f07a129e8d77f4984fff8e623fd5be18ff42e74` |
| License | MIT (`third_party/lvgl/LICENCE.txt` after fetch) |
| Size of the fetched tree | ~200 MB (git history included) |
| Where it lives | `third_party/lvgl`, **not** committed (`.gitignore`) |

It is fetched by `scripts/fetch_lvgl.sh`, which clones with `--filter=blob:none
--no-checkout` and then fetches the pinned commit directly, so the checkout does
not depend on where a branch or tag happens to point today. The script fails
loudly if the resulting `HEAD` is not the pinned commit.

```
make fetch-lvgl          # idempotent; prints "already at v9.2.2 (<commit>)"
```

Bumping the pin is allowed, but then `make verify` must be re-run and the result
recorded in a report — v9.2.2 is the tree this project was measured with.

### Version reported by the running UI

The application prints `LVGL %d.%d.%d` from `LVGL_VERSION_MAJOR/MINOR/PATCH`
(compile-time macros from `lv_version.h`), so the panel itself shows which
library version is running.

## Why static glibc

The device has no `ld-linux.so`; Android only ships `/system/bin/linker` and
bionic libc, so a dynamically linked glibc binary cannot start. Static linking
with the host toolchain's glibc was measured to work on the 2.6.35.7 vendor
kernel (TASK-001 report, §6.2) — no musl/uClibc-ng detour was needed.

Cost: ~550 KB of glibc per binary. The application is 988 KB stripped, the
read-back tool 529 KB. `/data` has ~1 GB free.

## Build

```
make build          # fetch LVGL if missing, build build/lvgl_smoke + build/fbdump
make test           # host unit test of the evdev decoder
make deploy         # push both binaries to /data/local/tmp
make clean          # remove build/ (keeps third_party/)
make distclean      # also remove third_party/lvgl
```

`make build` fetches first and then re-enters make, because the LVGL source list
is only known after the fetch. Objects are cached in `build/obj/`; a full
rebuild takes ~40 s on the development host, an incremental one a few seconds.

Compile flags (see `Makefile`):

```
-march=armv7-a -marm -Os -static -fno-pie -no-pie -fno-stack-protector \
-Iconfig -Isrc -Ithird_party/lvgl -DLV_CONF_INCLUDE_SIMPLE
```

`-march=armv7-a` is what the SoC (S5PC110, Cortex-A8) supports; NEON/VFPv3 are
present but the project does not use them explicitly. `-static` is mandatory
(see above). `-fno-pie/-no-pie` and `-fno-stack-protector` avoid pulling in
relocations/`__stack_chk_fail` that a static no-libc-ish build on an old kernel
does not need.

## Configuration

`config/lv_conf.h` is deliberately short: only the settings this project cares
about are defined, everything else falls back to `lv_conf_internal.h` defaults.

| Setting | Value | Reason |
|---|---|---|
| `LV_COLOR_DEPTH` | 32 | s3cfb reports 32 bpp, BGRA in memory |
| `LV_MEM_SIZE` | 96 KB | MemFree on the device hovers around 15 MB |
| `LV_USE_STDLIB_MALLOC` | `LV_STDLIB_BUILTIN` | deterministic, no glibc heap fragmentation |
| `LV_DEF_REFR_PERIOD` | 30 ms | ~33 fps ceiling, plenty for this UI |
| `LV_USE_OS` | `LV_OS_NONE` | single-threaded superloop, no threads needed |
| `LV_USE_LINUX_FBDEV` / `LV_USE_EVDEV` | 0 | replaced by `src/fbdev_port.c` / `src/evdev_port.c` (see below) |
| `LV_FONT_*` | 14/20/28 | three sizes used by the UI |

### Why LVGL's own Linux drivers are not used

`lv_linux_fbdev` would work (it was the probe in TASK-001). The project needs
two things it does not expose:

1. **Ownership of the touch fd.** `EVIOCGRAB` takes the device away from every
   other client of the node, so the grabbing fd and the reading fd must be the
   same. LVGL opens its own fd internally.
2. **Event accounting for the report.** The status line and the exit summary
   show `abs/key/syn` counters that come from the same decoder the UI uses.

Hence `src/fbdev_port.c` (ioctl-discovered geometry, `mmap`, partial-buffer
flush) and `src/evdev_port.c` + `src/evdev_decode.c` (event decoding, unit
tested on the host).

## Licences

| Component | Licence | Notes |
|---|---|---|
| LVGL v9.2.2 | MIT | fetched, not vendored |
| glibc | LGPL-2.1+ | linked statically; static linking is permitted by LGPL §6 with relinkable objects — for this internal research artefact the binaries stay out of Git |
| Project sources (`src/`, `tools/`, `tests/`) | follow the repository | no third-party code copied in |

Binary artefacts are never committed (`.gitignore` covers `build/`, `*.raw`,
`third_party/`).

## Reproducing the measurement

```
make build && make test && make verify RUN_SECONDS=8
```

Expected: unit test `PASSED (0 failures)`, `fbdump: pixels=384000
nonblack=384000`, and `build/frame.png` showing the UI. Section "Test results"
of `reports/TASK-002_lvgl_smoke_test.md` records the exact output of the run
that was committed.
