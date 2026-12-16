# Closed decisions

Things that are **finished, not pending**. Each entry says what was decided, on what
evidence, and what would reopen it. Nothing here needs more investigation.

## Native Linux boot — closed (TASK-013)

The device will not run a native kernel without flashing internal storage. The boot
ROM's primary source is soldered `OM` strapping, the SD slot is only a fallback after a
failed first boot, USB boot is vendor-documented as debug/reprogramming only, and
`kexec` is not compiled into the running kernel and would need `CAP_SYS_BOOT`.

Evidence: `reports/TASK-010…013`, `docs/boot-research-conclusion.md`.

Would reopen only with: an owner-supplied `XXKPL/SER` firmware package to inspect, or a
619 kΩ UART log from the bootloader banner.

## Companion APK for keep-awake — closed (TASK-020)

A minimal fullscreen `Activity` holding `SCREEN_BRIGHT_WAKE_LOCK` would keep the panel
awake. It was designed in TASK-007 §9 and never built, because it needs the Android SDK
build-tools, which this project deliberately avoids. **The owner closed it**: the HMI
accepts that Android's 10-minute timeout may blank the panel, and the documented
workaround is an explicit restart (or the opt-in sleep/lock lifecycle).

Consequence: this project will not add an APK, an SDK dependency, or any
`SCREEN_BRIGHT_WAKE_LOCK` path.

Would reopen only with: an explicit owner decision to bring the Android SDK into the
toolchain.

## Display ownership — not pursued (TASK-008)

Taking the panel from the compositor needs kernel work. User-space ownership was not
obtainable on this device; whether root would change that was never tested and is not
claimed. The project is a co-tenant by design.

Would reopen only with: a kernel-level project, which is a different engagement.

## Root — not pursued (TASK-009)

No root route is used or attempted; the public exploit class is statically closed on
this build, and root would not buy display ownership. See
`docs/root-and-recovery.md`.

## Sixteen outputs — implemented as slots, one wired (TASK-016/017)

The grid and the per-output models exist and are unit-tested; only Q2 talks to real
hardware. Wiring another output needs its real topic names from the owner — nothing in
this repository invents them.
