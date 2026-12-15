# TASK-010 – microSD and RAM Boot Feasibility

- **Task ID:** TASK-010
- **Role:** Hermes Agent (research, documentation)
- **Supervisor:** ChatGPT (architecture, review)
- **Date:** 2026-12-16 (CET)
- **Device:** Samsung YP-G70 (international, 8 GB), `GINGERBREAD.XXKPL`, Android 2.3.6, kernel 2.6.35.7, S5PC110
- **Repository:** https://github.com/lbarjak/YP-G70
- **Branch:** `feature/sd-boot-research` (from `feature/root-compatibility`, **not merged**)
- **Report commit:** `78e07f0` (the commit that introduced this report; the
  follow-up commit only replaces this placeholder with the identifier)

**Research only.** No boot-mode entry, no reboot, no disassembly, no pin
manipulation, no partition reads or writes, no SD writes, no exploit execution,
no flashing, no package installation, no system changes, no PLC interaction.
Every device interaction below is a read-only query (`getprop`, `ls`, `/sys`,
`/proc`), and nothing was written to the device or to the microSD card.

## 1. Goal

Is a **native, minimal Linux boot without modifying internal flash** reachable on
this board — from the microSD card, or by loading a boot payload into RAM over
USB? And if the SoC can do it, can *this board*?

## 2. Verified device facts (read-only)

```
$ adb shell ls -l /sys/class/mmc_host/
mmc0 -> .../s3c-sdhci.0/mmc_host/mmc0
mmc1 -> .../s3c-sdhci.2/mmc_host/mmc1
mmc2 -> .../s3c-sdhci.3/mmc_host/mmc2

$ adb shell ls -l /sys/block/mmcblk0 /sys/block/mmcblk1
mmcblk0 -> .../s3c-sdhci.0/mmc_host/mmc0/mmc0:0001/block/mmcblk0   (SEM08G, type MMC)
mmcblk1 -> .../s3c-sdhci.2/mmc_host/mmc1/mmc1:aaaa/block/mmcblk1   (SL08G,  type SD)
```

| Controller (platform device) | SoC channel | Device | Role |
|---|---|---|---|
| `s3c-sdhci.0` | HSMMC **0** | `mmcblk0` = **SEM08G** eMMC, 7 757 824 KiB | internal flash, boot device |
| `s3c-sdhci.2` | HSMMC **2** | `mmcblk1` = **SL08G** SD card, 7 761 920 KiB | **microSD slot** (mounted at `/mnt/sdcard/external_sd`) |
| `s3c-sdhci.3` | HSMMC **3** | SDIO `mmc2:0001` vendor `0x02d0` device `0x4329` | **BCM4329** Wi-Fi/BT/FM |

Further verified: `MemTotal 385 576 kB`, `MemFree ~12.8 MB` (memory is tight);
`/proc/cmdline` is not readable by shell on this build; no `/system/lib/modules`
(the kernel is monolithic); `/vendor/firmware/` contains `nvram_net.txt`,
`bcm4329.hcd`, `samsung_mfc_fw.bin` but **not** `fw_bcm4329.bin`.

The mapping matters more than it looks: the microSD slot is on **HSMMC channel
2**, which is exactly the channel the S5PC110 boot ROM uses for its *secondary*
MMC boot. That is the single most favourable fact found in this task — and §4
explains why it is still not enough.

## 3. The boot ROM (BL0) and its channels — primary documentation

The S5PC110 has no "boot from raw media" path: the internal 64 KB ROM (iROM)
always runs first, reads the **OM[5:0]** pins and loads a first-stage loader
(**BL1**) from the selected device. Sourced from the S5PV210/S5PC110
documentation (Samsung *S5PV210 Hardware Design Guide* §4.2 "Booting Option"; the
Samsung *S5PV210_iROM_ApplicationNote* §1.2/§1.4; and the Replicant wiki's
summary of the S5PC110 User Manual §2 part 6):

| Fact | Statement |
|---|---|
| Selector | `OM[5:0]` are strapped to VDDSYS/GND by resistors on the board; the value is latched into the **OM_STAT** register |
| Devices | MoviNAND/iNAND, raw NAND, **MMC/SD**, **eMMC (4-bit and 8-bit)**, eSSD, OneNAND (Mux/Demux), UART, USB |
| MMC first boot | **MMC channel 0** |
| MMC second boot | **MMC channel 2** (4-bit), attempted **only after the first boot fails** (bad BL1 checksum/signature) |
| UART/USB | `OM[5] = 1` selects debug mode: **UART first, USB second**, then main memory boot |
| Secure boot | if a security key was e-fused at manufacture, BL1 integrity is verified for *all* devices **except UART/USB**; with no key, the part is in non-secure mode |
| SRAM | 96 KB internal SRAM holds BL1/BL2 — an uploaded payload must fit in it |

Consequences, in plain terms:

- **MMC boot always tries channel 0 first.** On this board channel 0 is the
  eMMC, which is intact and boots Android, so the ROM never falls through to
  channel 2 — the microSD would only be reached if eMMC boot **failed**.
- Reaching the card therefore needs one of: a deliberate failure of the eMMC
  boot block (destructive, forbidden), different OM strapping whose *first*
  device is absent so that the ROM falls back to channel 2 (board-level change),
  or the UART/USB path (`OM[5]=1`, also board-level).
- The UART/USB path is the only one documented **not** to require a signature —
  i.e. it is the RAM-loading channel.

## 4. Board reality: SoC capability is not board support

Everything above is the SoC. What this board actually straps is a different
question, and the honest answer today is **unknown**:

- No public YP-G70 **schematics or service manual** were found. TASK-008/009
  established the same for the variant/service documentation; this task found no
  new source. Without them the OM resistor network is a guess.
- `OM_STAT` (0xE010E100) is only readable through `/dev/mem`, i.e. root — which
  this unit does not have (TASK-009).
- The only indirect evidence: the device boots Android from eMMC, so the straps
  currently select an eMMC/NAND-class mode, not UART/USB.

That single unknown gates every SD/RAM boot option below, and it cannot be
settled from software on an unrooted, unmodified unit.

## 5. What the stock bootloader does and does not offer

Samsung's chain is iROM → **PBL** (Samsung Primitive Bootloader) → **SBL**
(`Sboot.bin`) → kernel. Findings:

- No documented SBL feature to boot a kernel from the microSD card. SBL reads
  the kernel/ramdisk from fixed eMMC partitions and enforces its own checks.
- A *failure* path is documented for this family, though: AdamOutler's XDA thread
  "Galaxy Player 5.0 Bootloader **ONLY** Hard Brick Recovery" (2011-12-11) states
  that the Galaxy Player "tends to failover into a safe mode which we call
  UnBrickable Mod", usable only from Linux, driven by the **UnBrickable
  Resurrector** (`hummingbird-hibl`, R36/R40). That is the iROM USB path: code is
  pushed into SRAM over USB with **no flashing**.
- The same ecosystem produced the **Hummingbird Interceptor BootLoader (HIBL)**,
  described as a way to "bypass Secure Booting … and execute any unsecure code"
  on S5PC110 by running after the signed first stage. Constraint seen in the
  original "Lets save some bricks" thread: the iROM upload is limited by the
  96 KB SRAM, so the payload must be tiny.
- The Replicant wiki's conclusion for the sibling Nexus S is a useful warning:
  the iROM is signed and secure-boot e-fused on that device, so a free bootloader
  as *first* stage is not viable there; the workable trick is a modified PBL as
  second stage.

So: **RAM loading is a real, documented capability of this SoC family, with a
public tool lineage — but on a healthy unit it requires hardware intervention**
(OM5 pulled high, or the OM resistor mod), and this unit's straps are unknown.

## 6. Kernel, boot image and rootfs requirements

| Item | Finding |
|---|---|
| Board support | Board is **venturi**: `arch/arm/mach-s5pv210/mach-venturi.c` plus `venturi_{eur,usa,kor}_defconfig` exist in two public trees (Entropy512, NLDK). Three variants, three configs — the EUR/international one matches this unit |
| Load address | `Makefile.boot`: `zreladdr-y := 0x30008000`, `params_phys-y := 0x30000100` for `CONFIG_MACH_VENTURI` |
| Boot image | Samsung 2.6.35 packaging: `zImage` + ramdisk into Samsung's boot image, flashed to an eMMC partition; the SBL is what parses it. A native boot would have to satisfy the same loader unless the boot path changes |
| Config highlights (EUR) | `CONFIG_MACH_VENTURI`, `CONFIG_S3C_DEV_HSMMC`(+`HSMMC3`), `CONFIG_MMC_SDHCI_S3C`, `CONFIG_EXT4_FS`, `CONFIG_BCM4329=m`, `CONFIG_J4FS=m`, `CONFIG_CMDLINE="console=ttySAC2,115200 init=/linuxrc"`, `CONFIG_S5PC110_DEV_ONENAND=y` |
| Note on the config | The community EUR defconfig enables HSMMC0 and HSMMC3 only, while the running kernel exposes **three** hosts including channel 2 (the card slot). The defconfig is therefore *not* the shipped configuration — a reminder that board files must be checked against the device, not against a config file |
| initramfs / BusyBox | Feasible and already demonstrated: NLDK carries `usr/venturi_initramfs.list` with a **busybox** binary, an `init`, device nodes for `mmcblk0p*`, module files (`j4fs`, `rfs_fat`, `param`) and stage-1 cpio payloads. We also already ship static ARM binaries in this project |
| RAM budget | 385 MB total but only ~12.8 MB free while Android runs; a native boot starts from a clean DRAM, but the initramfs must still be modest |
| Mainline Linux | S5PV210 board support exists in mainline, and the **Galaxy S (aries)** gained device-tree support around Linux 4.19. **venturi is not in mainline**; making it work is board-porting work, not a config change |

## 7. Wi-Fi prerequisites

The Wi-Fi is a **BCM4329 on HSMMC channel 3 (SDIO)**. The GPL driver source ships
inside both kernel trees (`drivers/net/wireless/bcm4329`, 79 files), so the driver
is buildable. Two gaps:

1. The driver's configured firmware path is `/vendor/firmware/fw_bcm4329.bin`, and
   that file is **not present** on this device (`/vendor/firmware` has only the
   NVRAM, the BT patch and the MFC firmware). Either the shipped kernel embeds the
   firmware or it is loaded from elsewhere; this must be resolved before a native
   boot can bring up Wi-Fi.
2. A native boot also needs a Wi-Fi stack above the driver (`wpa_supplicant`,
   `cfg80211`/`wext` depending on kernel version, and firmware/NVRAM in a
   filesystem the kernel can read).

Ethernet/USB networking is not an option here (no Ethernet, and USB is the
gadget port), so Wi-Fi is the only network path — with the MQTT HMI as the
eventual consumer.

## 8. Options, ranked

| # | Option | Modifies internal flash? | Hardware access? | Verdict |
|---|---|---|---|---|
| 1 | Status quo: Android + native LVGL/MQTT app (what runs today) | no | no | works today; no ownership, no keep-awake (TASK-007/008) |
| 2 | **SD rootfs only**: kernel stays where it is, rootfs on the card | no (needs a kernel that can mount mmcch2 — the stock one can) | no | **not a native Linux boot**, and the stock kernel still boots Android first; useful only as a data/rootfs split |
| 3 | **iROM USB RAM boot** (payload into 96 KB SRAM, then kernel+initramfs from DRAM/SD) | **no** | **yes**: OM5 high, or an already-failed first stage | the only documented non-persistent path; tool lineage exists (Resurrector/HIBL); straps on this unit unknown |
| 4 | **OM strap change → MMC boot from channel 2** (the card slot) | no | **yes** (board rework), and the eMMC first-boot must be made to fail | technically the cleanest "boot from SD", practically the most invasive |
| 5 | Flash a custom kernel/ROM to eMMC (rj's kernel, CM7, NLDK) | **yes** | no | outside this task's goal; also the TASK-008/009 risk class |
| 6 | Full custom bootloader in eMMC (U-Boot for venturi) | **yes** | no | highest risk; no venturi port exists |

## 9. Blockers, in order of decisiveness

1. **No schematic / service manual for the YP-G70** → OM strapping unknown, and
   no way to plan a pin-level change responsibly.
2. **MMC first boot is channel 0 (eMMC) and it succeeds** → the ROM never reaches
   channel 2 (the card) without either a deliberate eMMC boot failure or different
   straps.
3. **Secure-boot e-fuse state unknown** (`SECKEY` needs root to read). If it is
   fused, only the UART/USB path escapes signature checks; if not, more options
   open up. Unknown either way from software.
4. **No Samsung SBL feature to boot from SD**, and the SBL's image format must be
   satisfied by anything it loads.
5. **BCM4329 firmware file missing** from the documented path (Wi-Fi prerequisite).
6. **No mainline venturi board support**; a 2.6.35.7 vendor tree or a fresh port
   would be needed, plus initramfs and userspace work.

## 10. Proposed next steps (each behind an explicit approval gate)

**Gate A — documentation first (no device contact).** Try to obtain the YP-G70
schematics/service manual or a teardown that identifies the XOM resistor network;
cross-check against the S5PC110 OM table. If this fails, option 3 and 4 stay
unplannable and the honest answer is "no".

**Gate B — read-only secure-boot determination.** Only possible with root
(`SECKEY`/`OM_STAT` are `/dev/mem` reads). Not available today (TASK-009).
A UART console capture at boot would also show `IROM e-fused - Secure Boot
Version`, but that needs a disassembled unit.

**Gate C — RAM-boot experiment (only if A/B are favourable and the owner accepts
hardware access).** Bounded goal: upload a ~50 KB payload via the iROM USB path
and print a banner; no kernel, no flashing, power-cycle to revert. This is the
cheapest way to learn whether the board's straps permit the path at all.

**Gate D — kernel + initramfs build (host-side only, no device change).** Take the
venturi 2.6.35.7 tree, build `venturi_eur_defconfig` with a BusyBox initramfs and
a static test binary; measure size against the 96 KB SRAM limit for the *first*
stage and the DRAM budget for the rest. This can be done entirely without
touching the device and is the natural preparation for C.

**Gate E — ownership decision (unchanged from TASK-008).** Even a successful SD
or RAM boot does not answer who owns the panel; on this board the display is still
initialised by whatever bootloader/SBL ran first, and the s3cfb driver still owns
the framebuffer.

## 11. Uncertainty register

| Claim | Status |
|---|---|
| microSD slot is on HSMMC channel 2 | **VERIFIED** (sysfs → `s3c-sdhci.2`) |
| eMMC on channel 0, BCM4329 SDIO on channel 3 | **VERIFIED** (sysfs) |
| iROM MMC boot = ch0 first, ch2 second, ch2 only after failure | **VERIFIED from primary documentation** (§3) |
| UART/USB boot selected by OM[5]=1, not signature-checked | **VERIFIED from documentation** (§3) |
| venturi board support exists in public 2.6.35.7 trees, `zreladdr 0x30008000` | **VERIFIED** (source) |
| BusyBox initramfs is feasible on this board | **VERIFIED** (NLDK's existing initramfs) |
| This unit's OM strap values | **UNKNOWN** — no schematic, no root |
| Secure-boot e-fuse state on this unit | **UNKNOWN** |
| Whether the iROM would accept a payload from this board's USB in a *healthy* state | **UNKNOWN** — the documented cases are failed-boot failover or OM mod |
| Whether any SD-boot path exists that does not touch hardware | **Inference: no**, given ch0-first ordering and an intact eMMC |
| Wi-Fi firmware location | **UNKNOWN** — documented path empty on this device |
| Mainline venturi support | **Does not exist** (verified absence of dts/board support) |

## 12. Conclusions

1. The SoC can boot from MMC and from USB without flashing anything. **This board
   can only be expected to do so after a hardware-level change**: the microSD is
   on channel 2, which the ROM uses only as a *fallback* after the eMMC (channel
   0) fails, and the USB path needs OM[5] strapped high.
2. There is **no software-only, non-destructive route** to a native boot on this
   unit, and no documented SBL alternate-boot feature.
3. The pieces for the *next* stage exist and are proven by others: a venturi
   board port, the `0x30008000` load address, a BusyBox initramfs precedent, and a
   public RAM-loading tool lineage (Resurrector / HIBL) with a 96 KB SRAM ceiling.
4. The two facts that would change the picture — OM strapping and secure-boot
   state — are both unreadable without root or without opening the device, which
   puts them behind an owner decision, not behind more software work.
5. Wi-Fi, the eventual point of the platform, has a buildable driver but a missing
   firmware file, so a native boot would come up **offline** until that is solved.

## 13. Files and commands

Created: this report. No source files changed; nothing added to `docs/` because
the findings are still too conditional to become guidance.

Commands executed (read-only):

```bash
git checkout -b feature/sd-boot-research
adb shell 'ls -l /sys/class/mmc_host/ ; ls -l /sys/block/mmcblk0 /sys/block/mmcblk1'
adb shell 'ls /sys/bus/sdio/devices/ ; cat .../vendor ; cat .../device'
adb shell 'cat /proc/meminfo ; cat /proc/mounts ; ls -l /vendor/firmware/ ; ls /system/lib/modules/'
curl -sL https://api.github.com/repos/{Entropy512/linux_kernel_galaxyplayer,afijal/NLDK_kernel}/git/trees/<branch>?recursive=1
curl -sL https://raw.githubusercontent.com/.../arch/arm/mach-s5pv210/mach-venturi.c
curl -sL https://raw.githubusercontent.com/.../arch/arm/mach-s5pv210/Makefile.boot
curl -sL https://raw.githubusercontent.com/.../arch/arm/configs/venturi_eur_defconfig
```

## 14. Evidence links

- Samsung *S5PV210 Hardware Design Guide* rev 1.0, §4.2 "Booting Option" (OM[5:0]
  table, `OM[5]=1` ⇒ UART→USB) —
  https://www.manualslib.com/manual/1512233/Samsung-S5pv210.html?page=81
- Samsung *S5PV210 iROM Application Note*, §1.2/§1.4 (MMC **channel 0** first boot,
  **channel 2** second boot; UART/USB exempt from integrity checks; secure boot
  e-fuse) — summarised at https://blog.51cto.com/u_13472468/6173700
- Replicant wiki, "Nexus S (I902x) bootloader" — S5PC110 iROM boot devices, OM
  pins, `OM_STAT` at 0xe010e100, secure boot / `SECKEY`, 96 KB SRAM —
  http://app2.osuosl.org:8090/projects/replicant/wiki/NexusSI902xBootloader
- Practical iROM SD-boot layout and the "channel 0 first, channel 2 second"
  behaviour — https://polprog.net/blog/mini210/ and
  https://cnblogs.com/suozhang/p/6544931.html
- UART/USB boot requires OM5 tied high; DNW as the host tool —
  https://blog.51cto.com/u_13472468/6239325
- AdamOutler, "Galaxy Player 5.0 Bootloader ONLY Hard Brick Recovery" (Galaxy
  Player failover into the iROM USB safe mode; UnBrickable Resurrector R36) —
  https://xdaforums.com/t/galaxy-player-5-0-bootloader-only-hard-brick-recovery.1386669/
- Hummingbird Interceptor BootLoader (HIBL) — bypassing S5PC110 secure boot to run
  unsigned code — https://www.rootzwiki.com/threads/hummingbird-interceptor-bootloader-for-sgs-series-and-similair.8968/
  (tool lineage: `code.google.com/p/hummingbird-hibl`, mirrored on GitHub)
- 96 KB SRAM limit on iROM uploads —
  https://xdaforums.com/t/lets-save-some-bricks.1018862/page-40
- Entropy512/linux_kernel_galaxyplayer — venturi board file, defconfigs,
  `Makefile.boot` — https://github.com/Entropy512/linux_kernel_galaxyplayer
- afijal/NLDK_kernel — venturi kernel plus a BusyBox initramfs —
  https://github.com/afijal/NLDK_kernel
- Mevordel/android_kernel_samsung_venturi_2.6 —
  https://github.com/Mevordel/android_kernel_samsung_venturi_2.6
- Mainline S5PV210 / Galaxy S (aries) device-tree support in 4.19 —
  https://www.phoronix.com/news/Samsung-Galaxy-S-DT-Linux-4.19 ,
  https://lists.openwall.net/linux-kernel/2018/06/27/582

---

*Prepared by Hermes Agent. Research only: no boot-mode entry, reboot, disassembly,
pin manipulation, partition access, SD writes, exploit execution, flashing,
package installation, system change or PLC interaction. No unique device
identifiers are included.*
