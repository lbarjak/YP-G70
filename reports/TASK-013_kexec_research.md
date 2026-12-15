# TASK-013 – Final kexec Feasibility Assessment

- **Task ID:** TASK-013
- **Role:** Hermes Agent (research, documentation)
- **Supervisor:** ChatGPT (architecture, review)
- **Date:** 2026-12-16 (CET)
- **Device:** Samsung YP-G70 international 8 GB, `GINGERBREAD.XXKPL`, kernel 2.6.35.7, S5PC110
- **Repository:** https://github.com/lbarjak/YP-G70
- **Branch:** `feature/kexec-research` (from `feature/firmware-analysis`, **not merged**)
- **Report commit:** `d082a0d` (the commit that introduced this report; the
  follow-up commit only replaces this placeholder with the identifier)

**Research only.** No kexec load or execution, no reboot, no kernel or module
change, no partition access, no SD write, no firmware download, no package
installation, no hardware change, no PLC interaction. Device access was limited to
the read-only `/proc` and `/sys` files this task explicitly permits.

## 1. Objective

The last question in the boot chain: could this device run a **second kernel from
RAM via `kexec_load`**, without touching internal flash, and is there a legitimate
privilege path to do it? If not — state the blocker and close the boot research
rather than opening another speculative branch.

## 2. Evidence from the running kernel (read-only, this unit)

| Probe | Result |
|---|---|
| `/proc/config.gz` | **does not exist** → `CONFIG_IKCONFIG` is off, the running configuration cannot be read from the device |
| `/proc/kallsyms` | readable, **with real addresses** (no `kptr_restrict` on 2.6.35): 38 657 symbols, first line `c0008000 T stext` |
| `sys_kexec_load` | present as a **weak symbol at `c0461094` — the address of `sys_ni_syscall`** |
| symbols sharing that address | **68** (`compat_sys_epoll_pwait`, `compat_sys_futex`, `compat_sys_get_mempolicy`, …) |
| `machine_kexec` / `kernel_kexec` / `relocate_kernel` | **absent** (only 3 kexec-ish matches in 38 657 symbols, two of them the alias) |
| `/system/lib/modules` | does not exist → monolithic kernel, no modules to add support later |
| `/proc/iomem` | `30000000-3fffffff System RAM`, `40000000-4fefffff System RAM`, kernel text `30421000-30cb1fff`, kernel data `30cb2000-30f88277`, `ram_console 4ff00000-4fffefff`, **no crash-kernel reservation** |

The weak-symbol aliasing is decisive and needs no interpretation: in 2.6.35 the
syscall table entry for a facility that was configured out points at
`sys_ni_syscall`, which returns `-ENOSYS`. **`kexec_load()` does not exist on this
kernel.** That is measurement, not inference — and it is consistent with
`CONFIG_KEXEC is not set` in the board's own defconfig (§3).

## 3. Source support versus running configuration

The required distinction, answered on both sides:

**Source support — present.** The public venturi 2.6.35.7 tree
(Entropy512/linux_kernel_galaxyplayer) contains the full generic implementation:

```
arch/arm/include/asm/kexec.h      kernel/kexec.c        include/linux/kexec.h
arch/arm/kernel/machine_kexec.c   arch/arm/kernel/relocate_kernel.S
```

`arch/arm/Kconfig`:

```
config KEXEC
        bool "Kexec system call (EXPERIMENTAL)"
        depends on EXPERIMENTAL
```

**Running configuration — off, twice over.** `venturi_eur_defconfig` says:

```
CONFIG_EXPERIMENTAL=y
# CONFIG_IKCONFIG is not set
# CONFIG_KEXEC is not set
```

So the code exists for someone building a new kernel, and the shipped kernel
explicitly did not compile it. The `sys_ni_syscall` alias in §2 is the running
proof that the defconfig, not a doc, is what the device actually runs.

### 3.1 What ARM kexec would still require (if it were enabled)

`arch/arm/kernel/machine_kexec.c` in this tree:

```c
reboot_code_buffer_phys = page_to_pfn(image->control_code_page) << PAGE_SHIFT;
reboot_code_buffer = page_address(image->control_code_page);
kexec_boot_atags = image->start - KEXEC_ARM_ZIMAGE_OFFSET + KEXEC_ARM_ATAGS_OFFSET;
memcpy(reboot_code_buffer, relocate_kernel, ...);
flush_icache_range(...);
printk(KERN_INFO "Bye!\n");
cpu_reset(reboot_code_buffer_phys);
```

with `arch/arm/include/asm/kexec.h`:

```c
#define KEXEC_ARM_ATAGS_OFFSET  0x1000
#define KEXEC_ARM_ZIMAGE_OFFSET 0x8000
```

Note the consequence: with venturi's `zreladdr 0x30008000`, the generic arithmetic
places the atags at `0x30001000`, while this board's `params_phys` is
**`0x30000100`**. The generic constants do not match this board, so even a
`CONFIG_KEXEC=y` build would need board-specific offsets before the second kernel
received a valid atags pointer.

And the handoff is minimal by design: `machine_kexec` does **not** reset the SoC
clocks, DRAM controller, PMIC, display controller or MMC — it disables the MMU and
jumps. The second kernel would inherit every hardware state the first one left,
with no device tree (2.6.35 has none) and no driver handover, so it must be a
venturi-ported 2.6.35-class kernel that re-initialises those blocks itself.

## 4. Privilege path — none legitimate exists

`kexec_load()` requires **`CAP_SYS_BOOT`**, i.e. uid 0. On this unit:

| Fact | Status |
|---|---|
| `adb shell` identity | `uid=2000(shell)`, groups `graphics, input, log, mount, adb, sdcard_rw, …` — **no root** |
| `su` binaries | absent from `/system` (TASK-009) |
| `ro.secure` / `ro.debuggable` | `1` / `0` → no `adb root`, `run-as` unusable |
| Exploit route | zergRush/GingerBreak **statically proven closed** on this build (TASK-009: the shipped `libsysutils.so` contains the upstream `qlimit`/`argc` guards) |

So there is **no available privilege path**, legitimate or otherwise, and this task
explicitly rules out developing one. No exploit was written, adapted or executed.

## 5. Memory layout and hand-off realities

- Two DRAM banks are in use: `0x30000000–0x3fffffff` and `0x40000000–0x4fefffff`
  (~511 MB mapped, `MemTotal 385 576 kB`, **~12.8 MB free** while Android runs).
- Kernel text sits at `0x30421000…`, data ends at `0x30f88277`, console buffer at
  `0x4ff00000`. There is **no reserved crash/kexec region** — consistent with §2.
- A second kernel plus a BusyBox initramfs would need roughly 10–20 MB of
  contiguous, non-overlapping DRAM. It is conceivable on paper (the banks are
  large), but the free-memory figure shows how tight it would be with Android
  resident, and `kexec_load` refuses segments that overlap the running kernel's
  own regions.
- **External SD rootfs**: at the filesystem level this would work today — the
  source has `CONFIG_MMC_SDHCI_S3C`, `CONFIG_EXT4_FS`, `CONFIG_VFAT_FS`, and the
  card is on HSMMC channel 2 (TASK-010). That is precisely why it is moot: the
  rootfs is downstream of a hand-off that cannot happen.

## 6. Verdict

**Blocked on both required conditions, each independently sufficient:**

1. **Kernel support: absent.** `kexec_load` is the `sys_ni_syscall` stub
   (`-ENOSYS`); `CONFIG_KEXEC is not set`; no kexec symbols in 38 657; no modules
   to add it later; no `/proc/config.gz` to even read the config from the device.
2. **Privilege: absent.** `kexec_load` needs `CAP_SYS_BOOT`; the only identity
   available is `shell`, with no `su`, no debuggable build, and the exploit class
   closed by static proof.

Consequently a native Linux boot **without internal flash changes is not reachable
on this unit through any path examined in TASK-010…013**:

| Route | Closed because |
|---|---|
| SD boot via iROM | primary source resistor-strapped; card only a fallback after a failed first boot (TASK-010/011) |
| iROM USB RAM boot | vendor manual: debug/reprogramming only, `OM[5:4]=2'b10`; needs hardware or a broken BL1 (TASK-011/012) |
| Stock SBL alternate boot | no documented external-media path; SBL loads from internal partitions (TASK-011) |
| **kexec from Android** | **no kernel support and no privilege (this report)** |
| Flashing a kernel/ROM | writes internal flash — outside the stated goal, and needs the TASK-008 recovery gates |

Per the task's instruction, the boot research **concludes here**. I am not opening
another speculative investigation.

## 7. Recommendation: the Android-hosted LVGL path

The project already has the practical answer, and it is worth stating plainly what
it is and is not:

**What exists and works today** (VERIFIED across TASK-002…007, owner-validated in
TASK-007): a native LVGL application running as an ordinary Android process on the
existing kernel — framebuffer drawing on `fb0`, the corrected Cypress Type A touch
decoder, the MQTT relay HMI with confirmed-state-only semantics, and the opt-in
coherent full-frame redraw (shadow buffer, 5 Hz) at +6 pp CPU.

**What the remaining gap is**, and the cheapest way to close it:
- *Status bar and dimming*: a minimal fullscreen companion `Activity` with
  `FLAG_KEEP_SCREEN_ON` — design complete (TASK-007 §9/§10), blocked only on
  installing Android SDK build-tools on the host (an approval, not a research
  question).
- *Display ownership*: not achievable from user space on this SoC generation —
  root or a kernel would not change that either (TASK-008 §9). Accept the
  compositor as a co-tenant, or change the product goal.
- *Keep-awake without the APK*: not available; the panel slept at the 10-minute
  timeout in the owner's TASK-007 test.

So the recommended direction is: **stop pursuing native boot; finish the
Android-hosted path** — HMI polish, the companion APK once the toolchain is
approved, and the shadow-redraw default for the reference run.

## 8. Limitations of this assessment

- The running configuration was proven **indirectly** (symbol aliasing + defconfig)
  because `/proc/config.gz` does not exist; there is no way to read the shipped
  `.config` from an unrooted device. The two independent signals agree, and the
  mechanism (`sys_ni_syscall`) is unambiguous.
- `/proc/kallsyms` readability with real addresses is a property of this 2.6.35
  kernel; it also means an attacker-facing surface exists, which is noted, not
  used.
- Nothing here says a `CONFIG_KEXEC=y` kernel *could not* be made to work — only
  that doing so requires writing internal flash, which the goal excludes.
- The `iomem` free-memory figure is momentary, not a worst case.

## 9. Commands executed (read-only)

```bash
git checkout -b feature/kexec-research
adb shell 'ls -l /proc/config.gz'                       # absent
adb shell cat /proc/kallsyms | grep -iE 'kexec|relocate_kernel'
adb shell cat /proc/kallsyms | grep -E ' sys_ni_syscall$| sys_kexec_load$'
awk '$1=="c0461094"' kallsyms.txt | wc -l               # 68 aliases
adb shell cat /proc/iomem
adb shell 'ls /system/lib/modules'                      # absent
grep -nE 'KEXEC|EXPERIMENTAL|IKCONFIG' venturi_eur_defconfig
curl -sL .../arch/arm/Kconfig .../arch/arm/kernel/machine_kexec.c .../arch/arm/include/asm/kexec.h
```

## 10. Conclusions

1. `kexec_load` **does not exist** on this kernel: the syscall table points at
   `sys_ni_syscall` (`c0461094`, shared by 68 unimplemented calls), `CONFIG_KEXEC`
   is off in the board defconfig, and no kexec machinery is compiled in.
2. The privilege needed (`CAP_SYS_BOOT`) is not available by any legitimate route,
   and the exploit class is closed by static proof from TASK-009.
3. Even with both, ARM kexec in 2.6.35 would need board-specific atags/zImage
   offsets (the generic `0x1000`/`0x8000` disagree with venturi's
   `params_phys 0x30000100`), a venturi-ported second kernel, and manual
   re-initialisation of every block the first kernel touched.
4. The native-boot question is therefore **closed for this device**, on evidence,
   not on missing documentation.
5. The productive path is the Android-hosted LVGL application that already runs,
   plus the companion APK for keep-awake once its toolchain is approved.

---

*Prepared by Hermes Agent. No kexec load or execution, no reboot, no kernel or
module change, no partition access, no SD write, no package installation, no
firmware download, no hardware change, no exploit or bypass developed. No unique
device identifiers are included.*
