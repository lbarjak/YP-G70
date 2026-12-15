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
- [ ] Compatible C standard library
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
