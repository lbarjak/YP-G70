# Boot research: conclusion

Closed 2026-12-16 by TASK-013. The question was whether this device could run a
native Linux kernel **without modifying internal flash**. Answer: **no**, not
through any path examined, and the reasoning is now documented rather than
pending.

Full evidence: `reports/TASK-010_sd_boot_research.md`,
`reports/TASK-011_bootloader_research.md`,
`reports/TASK-012_firmware_analysis.md`,
`reports/TASK-013_kexec_research.md`.

## Why each route is closed

| Route | Closed because | Evidence |
|---|---|---|
| SD card boot via the boot ROM | the primary boot device is latched from **soldered OM resistors**; MMC tries channel 0 (the eMMC) first and channel 2 (the card) only *after a failed first boot* | TASK-010/011, S5PC110 UM §6 |
| USB RAM boot via the boot ROM | the vendor manual states USB booting is "for system debugging and flash reprogramming, **not for normal booting**", selected by `OM[5:4]=2'b10`; on a healthy unit it needs a strap change or a broken BL1 | TASK-011/012, UM §6.1 + iROM strings |
| Stock SBL alternate boot | no documented external-media path; the SBL loads the OS image from internal partitions | TASK-011 |
| `kexec` from Android | `CONFIG_KEXEC` is not set — `kexec_load` is the `sys_ni_syscall` stub (same address, 68 aliases) — **and** it would need `CAP_SYS_BOOT`, which is not available | TASK-013 |
| Flashing a kernel or ROM | writes internal flash, which the goal excludes; needs the recovery gates of TASK-008 | TASK-008 |

The board-level bootloader binary was never obtained (no stock package is
anonymously reachable — TASK-012), so "no undocumented SBL mode exists" is a
statement about available evidence, not a proof. The two cheap ways to improve on
it are an owner-supplied `XXKPL/SER` package and a 619 Ω USB-ID UART log
(TASK-011 §10).

## What this means for the project

The product runs as an **Android-hosted native application**, which is what the
repository ships: an LVGL application drawing on `fb0` beside the framework, with
the corrected touch decoder, the MQTT relay HMI, and (since TASK-014) a 480×762
viewport that leaves the status bar alone.

The two remaining gaps, stated honestly:

- **Display ownership** is not obtainable from user space on this SoC generation;
  root would not change it either (TASK-008 §9).
- **Keep-awake** needs a companion `Activity` with `FLAG_KEEP_SCREEN_ON`; design
  complete, blocked only on installing Android SDK build-tools on the host
  (TASK-007 §9, TASK-013 §7).

No further boot investigation should be opened without new evidence (a package to
inspect, or a UART log).
