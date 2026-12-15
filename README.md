# Samsung YP-G70 – Native Linux Revival

Giving obsolete Android hardware a second life.

## Motivation

Many older Android devices become obsolete because of
software limitations rather than hardware failures.

This project explores how to reuse such devices as
native Linux application platforms, initially without
replacing their original kernel or rooting them.

The Samsung Galaxy S WiFi 5.0 (YP-G70) is our first
reference device.

## Hardware

| Component | Specification |
|---|---|
| Device | Samsung YP-G70 |
| SoC | Samsung S5PC110 Hummingbird |
| CPU | ARM Cortex-A8, 1 GHz |
| Architecture | ARMv7-A |
| RAM | 512 MB nominal, 376.5 MiB visible |
| Display | 5-inch, 480 x 800 |
| Framebuffer | 32-bit BGRA, double buffered |
| Touchscreen | Cypress CYTMA340 |
| Internal storage | 8 GB |
| External storage | microSD |
| Wireless | Wi-Fi, Bluetooth |
| Original OS | Android 2.3.6 |
| Linux kernel | 2.6.35.7 |

## Verified achievements

- [x] ADB communication
- [x] Hardware discovery
- [x] Native ARM executable
- [x] Direct Linux system calls
- [x] Framebuffer read access
- [x] Framebuffer write access
- [x] Memory-mapped framebuffer access
- [x] Touchscreen event access
- [x] Interactive drawing application
- [x] Operation without root privileges
- [x] Compatible C standard library (static glibc 2.43)
- [ ] LVGL integration
- [ ] Independent graphical environment
- [ ] Network applications
- [ ] Standalone Linux system

## Proof of concept

The initial experiments use freestanding C programs
without libc, Java or the Android SDK.

| Source | Purpose |
|---|---|
| hello.c | Native ARM execution |
| draw.c | Interactive touchscreen drawing |
| mmap_test.c | Memory-mapped framebuffer and RGB test |

## LVGL smoke application

`src/main.c` is an interactive LVGL application built on top of the verified
framebuffer and touchscreen access: header, library version, running uptime,
a large PRESS ME button with a press counter, RESET and EXIT.

    make build          # fetch LVGL v9.2.2 (pinned) and build statically
    make test           # host unit test of the touch event decoder
    make verify         # run on the device 8 s and read the frame back
    make run            # run interactively (Ctrl-C = clean shutdown)

Layout of the work:

| Path | Content |
|---|---|
| `src/` | application, framebuffer port, evdev port, event decoder |
| `config/lv_conf.h` | LVGL configuration |
| `scripts/fetch_lvgl.sh` | reproducible LVGL download at a pinned commit |
| `tools/` | framebuffer read-back and raw-to-PNG transcription |
| `tests/` | freestanding probes (TASK-001), capability probes, host unit test |
| `docs/lvgl-build.md` | toolchain, LVGL pin, licences, build details |
| `docs/visual-test.md` | exact start/stop commands for the human verification |

The panel and the touchscreen can only be confirmed by a person; see
`docs/visual-test.md`. Everything else is verified from the host by reading the
framebuffer back and by unit tests.

## Relay HMI application

`apps/hmi/` is a separate native application for one simulated relay (`Q2`):
LVGL UI on the framebuffer, MQTT over Wi-Fi, confirmed-state-only display.

    make hmi            # device binary (static ARM)
    make sim            # host-side relay simulator
    ./build/mqtt_relay_sim --session demo --state OFF --heartbeat 2
    make deploy-hmi && adb shell /data/local/tmp/mqtt_hmi --session demo

Topics live under `ypg70/test/hmi/<session>/{set,state,availability}`; controls
stay disabled until a fresh confirmed state arrives; no command is ever replayed.
See `docs/hmi.md`.

## Display behaviour

The panel is owned by the Android compositor, which keeps drawing over whatever
a native app puts into fb0. The framebuffer port writes either directly (default)
or, with `--display shadow`, through a coherent full-frame shadow buffer presented
at a bounded rate. Costs, page handling and the measured Android takeover are in
`docs/display.md`.

    make stab && make deploy-stab
    make run-stab SECONDS=15          # shadow mode, bounded runtime
    make run-stab SHADOW=0            # legacy direct mode
    make stop-stab

## Boot research (closed)

Native Linux boot without flashing internal flash was investigated across
TASK-010…013 and is closed: the boot ROM's primary source is resistor-strapped,
the SD slot is only a fallback channel, USB boot is debug-only by vendor
documentation, and `kexec` is not compiled into the running kernel and would need
root. See `docs/boot-research-conclusion.md`.

## Root, variants and recovery

Rooting is not assumed and not attempted. The device is an 8 GB international
YP-G70 on the official XXKPL 2.3.6 build; the exploit routes are almost certainly
patched in that build, and root would not buy display ownership in any case.
Identity, variants, download mode, firmware provenance and the approval-gated plan
are in `docs/root-and-recovery.md` and `reports/TASK-008_root_research.md`.

## Development environment

- Ubuntu 26.04
- GCC ARM cross-compiler 15.2.0
- ADB

Example build:

    arm-linux-gnueabi-gcc \
        -march=armv7-a -marm \
        -Os -static -nostdlib -fno-pie -no-pie \
        -fno-stack-protector \
        -o hello hello.c

Deployment:

    adb push hello /data/local/tmp/hello
    adb shell chmod 755 /data/local/tmp/hello
    adb shell /data/local/tmp/hello

## Potential applications

- Home automation control panels
- MPD music controllers
- Embedded graphical interfaces
- Network monitoring terminals
- Educational Linux development platforms

## Long-term vision

Develop a reusable methodology for converting obsolete
Android devices into useful native Linux application
platforms.

Generalization will follow practical experience with
multiple devices rather than premature abstraction.

## Development methodology

This project is developed through human and AI
collaboration.

- Human: project direction and hardware validation
- ChatGPT: architecture, supervision and code review
- Hermes Agent: implementation, testing and documentation

## Safety

The original firmware and kernel remain unchanged
during the initial development phase.

Rooting, bootloader modifications and partition writes
require explicit approval.
