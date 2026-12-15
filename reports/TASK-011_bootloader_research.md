# TASK-011 – Stock Bootloader Alternate Boot Research

- **Task ID:** TASK-011
- **Role:** Hermes Agent (research, documentation)
- **Supervisor:** ChatGPT (architecture, review)
- **Date:** 2026-12-16 (CET)
- **Device:** Samsung YP-G70 (international, 8 GB), `GINGERBREAD.XXKPL`, Android 2.3.6, kernel 2.6.35.7, S5PC110 "Hummingbird"
- **Repository:** https://github.com/lbarjak/YP-G70
- **Branch:** `feature/bootloader-research` (from `feature/sd-boot-research`, **not merged**)
- **Report commit:** `1f5695a` (the commit that introduced this report; the
  follow-up commit only replaces this placeholder with the identifier)

**Research only.** No exploit executed, no boot mode entered, no reboot, no
flashing, no partition access, no hardware modification, no SD write, no package
installation, no Android change, no PLC interaction. Previously collected device
facts (TASK-010) are re-used rather than re-measured.

## 1. Question

Can a **healthy** YP-G70 be made to boot a kernel that lives outside internal
flash — from the microSD or over USB into RAM — using what the stock bootloader
chain already provides?

And the methodological constraint that shapes the answer: **absence of
documentation is not proof of absence.** §8 therefore separates what the
documented mechanism rules out from what merely has not been published, and §10
lists the experiments that could overturn the conclusion.

## 2. Method and evidence classes

Public source and documentation only. Evidence is labelled by proximity to this
exact unit, because conflating these classes is how bad decisions get made:

| Class | Examples | Weight |
|---|---|---|
| **E1 — this exact unit, measured** | sysfs MMC mapping, eMMC/SD/SDIO identification, `MemTotal`, missing `fw_bcm4329.bin` (TASK-010) | highest |
| **E2 — this board family, source** | `mach-venturi.c`, `venturi_eur_defconfig`, `Makefile.boot` (load address 0x30008000) | high, but source ≠ shipped build |
| **E3 — sibling Samsung S5PC110 devices, documented** | Galaxy S (aries/i9000), Nexus S (herring): boot logs, bootloader research, key combos, 619 kΩ UART jig | medium — same SoC, different board |
| **E4 — generic S5PC110/vendor documentation** | iROM application note, hardware design guide, SBL/PBL entrypoints | medium for mechanism, low for this board |

## 3. The boot chain as documented

S5PC110 devices run three vendor stages before the OS:

| Stage | Where | What it does | Evidence |
|---|---|---|---|
| **BL0 / iROM** | 64 KB on-chip ROM, immutable | selects the boot device from `OM[5:0]` resistors, loads **BL1** into the 96 KB iRAM, verifies BL1 against the e-fused `SECKEY` when secure boot is enabled | E4 (iROM app note), E3 (Replicant) |
| **BL1** | iRAM, writable | sets up memory controllers, loads **BL2**; its own header carries a checksum/size and an electronic signature | E3 (Rebellos) |
| **BL2 / PBL** | DRAM | platform bring-up; on Galaxy S prints the PBL banner and finds the SBL partition | E3 (Replicant boot log) |
| **BL3 / SBL** | DRAM | LCD, download mode, key handling, reads the **PARAM** partition, loads the OS image and jumps to it | E3 (Replicant boot log) |

Documented entrypoints (S5PC110, from Rebellos' bootloader research):

```
execution starts at            0xD0000000   (iROM)
stage-2 entry, onNAND boot     0xD0020800
stage-2 entry, USB/UART boot   0xD0022010   <- where an uploaded payload lands
BL2/PBL entry (i9000)          0x40204000
BL3/SBL entry (i9000)          0x40244000
```

Two statements in that research matter more than anything else here:

1. "there is no other way to change iROM primary booting source than changing OM
   pins setup, which are hardware soldered through pullup and pulldown resistors"
   — on Galaxy S the straps give `OM = 0x9` = OneNandMux(Audi).
2. the payload can only run "if you have no IBL brick or no OM5 modification" —
   i.e. either a **broken BL1** or a **hardware OM change**; nothing in between.

The Replicant serial captures show what those stages actually log on a real
device of this family:

```
   Samsung Primitive Bootloader (PBL) v3.0
+n1stVPN 2688 / +nPgsPerBlk 64
PBL found bootable SBL: Partition(3).
Set cpu clk. from 400MHz to 800MHz.
OM=0x9, device=OnenandMux(Audi)
IROM e-fused - Non Secure Boot Version.

   Samsung Secondary Bootloader (SBL) v3.0
   Board Name: ARIES REV 03
Re_partition: magic code(0x0)
...
Read image(PARAM) from flash .......
Key scan = 0x0
message.command =
message.status  =
message.recovery=
```

Three things are established by that log: the PBL prints the **actual OM value**
and the **secure-boot state**; the SBL reads **PARAM** (the Android bootloader
control block) and reports `message.command/status/recovery`; and the SBL banner
carries a **board name**, so the equivalent venturi line would identify this
device's revision.

## 4. What the stock chain can and cannot do

**Can:**

- **Download mode** over USB: a real USB protocol handled by the SBL (Odin/Heimdall
  speak it), which writes eMMC partitions — this is how every community kernel,
  recovery and ROM for this device was ever installed.
- **Recovery** boot selected through the PARAM/BCB fields (`message.command`),
  loading a recovery image from an internal partition.
- **No OS signature enforcement**: Rebellos notes that on most/all SGS handsets
  "BL1 or BL2 doesn't follow secure booting process", which is precisely why
  Odin-flashed unsigned kernels boot. This is about *internal* images, not about
  external media.
- Key handling before the OS starts (the documented combos in §6).

**Cannot (documented capability, not just silence):**

- Change the **primary** boot source: that is latched from resistors by the iROM
  before any software runs.
- Reach the microSD on channel 2 **while the first boot succeeds**: channel 2 is
  the documented *secondary* attempt, tried after a failed first boot.
- Load a kernel from an external medium: every documented SBL path resolves an
  image from an internal partition.

## 5. This board's wiring (E1 + E2)

From TASK-010, measured: `s3c-sdhci.0` = HSMMC0 = eMMC (SEM08G, boot device),
`s3c-sdhci.2` = HSMMC2 = **microSD slot**, `s3c-sdhci.3` = HSMMC3 = BCM4329 SDIO.

So the one favourable coincidence holds — the card slot is on the channel the
iROM uses for its fallback — but the fallback is only attempted after the eMMC
boot fails, and this unit's eMMC boot succeeds. Nothing in the venturi source
(§2, E2) adds an external-media path to the SBL: `mach-venturi.c` has no
boot-from-SD logic, and `Makefile.boot` only fixes `zreladdr 0x30008000` /
`params 0x30000100` for an image the SBL would load from flash.

Board-level unknowns are unchanged from TASK-010: no public schematic for the OM
network, and `OM_STAT`/`SECKEY` are `/dev/mem` registers (need root, absent).

## 6. Documented key combinations

| Combination | Effect | Where documented |
|---|---|---|
| **Vol Down + Power** (until the yellow triangle) | download mode | YP-G70 recovery-ROM guides (E3/community) |
| **Vol Down, then insert USB** | download mode | YP-G70 rooting guide (community) |
| **Vol Down + Home + Power** | download mode | frandroid thread, this family, 2012 |
| **Vol Down + Home** (hold at power-on) | flashing mode | Galaxy S (i9000), ktln2.org — sibling |
| **Vol Up + Power** | recovery / CWM | YP-G70 kernel guides (community) |
| **619 kΩ between USB ID and GND** | UART console on the USB port (D- = TX, D+ = RX) via the FSA9280A switch | Galaxy S, ktln2.org — sibling |

Note what is *not* in that list: no combination is documented to change the OM
straps or to force the iROM USB path on a healthy device. The three download-mode
variants disagree with each other, which is itself a warning about how reliably
this family is documented.

## 7. USB recovery versus genuine non-persistent boot

These are routinely conflated; they are different mechanisms with different risk:

| | **Download mode (Odin/Heimdall)** | **iROM USB boot (BL1 into SRAM)** |
|---|---|---|
| Who handles USB | the **SBL** (vendor code in DRAM) | the **iROM** (on-chip ROM) |
| What it can do | write eMMC partitions, then reboot into them | receive a ≤96 KB payload into iRAM/I-SRAM and jump to `0xD0022010` |
| Persistent? | **yes** — that is the point | **no** — power cycle erases it |
| Preconditions on a healthy unit | key combo at boot | `OM[5]=1` (hardware), or a first boot that fails |
| Tool lineage | Odin, Heimdall | Hummingbird Interceptor BootLoader (HIBL), UnBrickable Resurrector (`hummingbird-hibl`) |
| Documented for this family | yes, extensively | yes, but as **brick recovery**, not as a normal boot path |
| Consequence for this project | changes internal flash → outside the stated goal | the only genuine RAM-boot route; needs hardware or a broken device |

AdamOutler's Galaxy Player thread is the exact-device-family evidence for the
second column: the Player "tends to failover into a safe mode" when its
bootloaders are wrong, and that safe mode is the iROM USB path driven by the
Resurrector. The trigger is a **broken** bootloader, not a key press.

## 8. Verdict: can a healthy device boot an external kernel without flash changes?

**No documented route exists, and the documented mechanism explains why** — this
is not an argument from silence:

1. The primary boot source is latched from **soldered resistors** before any code
   that a user can influence runs (Rebellos, explicitly).
2. The microSD is reachable only as the **secondary** attempt, which the iROM
   tries **after the first boot fails** — a healthy eMMC does not fail.
3. The USB path is reachable only with **OM5 high** or with an absent/unverifiable
   BL1 — again hardware, or a device that is already broken.

What the silence of the documentation does **not** rule out, and what would
overturn the verdict:

- an **undocumented SBL mode** (a key combination or a PARAM command the vendor
  service tooling uses) that loads from external media — no trace in public
  sources, but no public source inspects the venturi SBL binary either;
- **OM pads reachable without full disassembly** on this chassis, which would make
  a strap change a screwdriver job instead of a soldering job;
- a **service-mode USB protocol** distinct from both Odin and the iROM (e.g. a
  factory jig mode), which would be invisible to public documentation by design.

None of these can be settled by reading; §10 lists the experiments that would.

## 9. Blind spots in this research

- The **venturi SBL binary itself was not inspected** (that would require reading
  an eMMC partition — prohibited in TASK-011, and partition access is a separate
  approval). Static analysis of `Sboot.bin`/`Sbl.bin` is the single biggest gap.
- No schematic, service manual or teardown photo set for the YP-G70 was found in
  ~6 searches across three tasks. That is a gap in *availability*, not evidence of
  a design difference.
- The FSA9280A USB switch (which makes the 619 kΩ UART trick work on Galaxy S) is
  **not confirmed present** on the Player; its USB path may be simpler.
- Key-combination folklore for this device is inconsistent (three variants for
  download mode alone).

## 10. Ranked next steps

| # | Step | Touches the device? | What it settles |
|---|---|---|---|
| 1 | **UART capture with a 619 kΩ USB-ID jig** (if the Player's USB switch supports it). Read-only: power on, watch the PBL/SBL banner | boot + a cable | the **actual `OM` value**, the **secure-boot state**, the **board name/revision** — the three unknowns that gate everything in TASK-010 |
| 2 | **Static analysis of the venturi SBL** (needs an approved partition read of the bootloader partition, or a stock `.tar.md5` package examined offline) | read-only | whether any undocumented external-media or service-mode path exists in this SBL |
| 3 | **Systematic key-combination survey at power-on** with the UART log attached | boot mode entry, owner-approved | whether any combo produces iROM USB failover on a healthy unit |
| 4 | **Host-side kernel + initramfs build** (venturi 2.6.35.7 tree, BusyBox, static test binary), no device contact | no | readiness for whichever boot path survives, and the size budget (96 KB first stage, DRAM for the rest) |
| 5 | **Persistent route** (Odin kernel) only with TASK-008 Gate C (validated restore package) complete | yes, writes flash | outside this task's goal; listed for completeness |

Steps 1 and 2 are the cheapest ways to replace inference with measurement, and
neither changes internal flash. Step 1 needs a resistor and a USB connector — no
soldering on the device, no disassembly.

## 11. Uncertainty register

| Claim | Status |
|---|---|
| Boot chain is iROM → BL1 → PBL → SBL → OS, with the entrypoints quoted | **VERIFIED** (E3/E4, consistent across sources) |
| SBL reads PARAM/BCB and supports download mode | **VERIFIED** (boot log, `message.*` fields) |
| SBL does not enforce OS signatures on this family | **VERIFIED** (Rebellos; consistent with Odin-flashed unsigned kernels working) |
| Primary boot source is fixed by hardware resistors | **VERIFIED** for Galaxy S (E3); **inference** for venturi (same SoC, same boot ROM) |
| This unit's `OM` value and secure-boot state | **UNKNOWN** — no root, no UART, no schematic |
| microSD is on the iROM's fallback channel (ch2) while the eMMC is on ch0 | **VERIFIED** (E1 sysfs + E4 channel rules) |
| Any undocumented external-boot path in the venturi SBL | **UNKNOWN** — the binary has not been inspected |
| 619 kΩ UART jig works on the Player | **UNKNOWN** — documented only for Galaxy S |

## 12. Conclusions

1. The stock chain's alternate boots are: download mode (USB, **writes flash**),
   recovery (internal partition), and the iROM USB path (RAM, **not** writes
   flash). Only the third is non-persistent, and on a healthy unit it needs a
   hardware strap or a broken first stage.
2. **A healthy YP-G70 cannot boot an external kernel without touching internal
   flash or hardware**, on the evidence available: the primary source is
   resistor-strapped, the card slot is only a *fallback* channel, and no
   external-media path exists in any documented SBL.
3. That conclusion is about the *documented mechanism*, not about missing
   documents. Two things could still overturn it — an undocumented SBL path and
   accessible OM pads — and both are testable: a 619 kΩ UART jig answers the
   first three unknowns cheaply, and an offline look at the stock bootloader
   binary answers the rest.
4. The cheapest high-value next step is therefore **observability, not
   modification**: get the boot log.

## 13. Files and commands

Created: this report. Modified: `HERMES_WORKING_RULES.md` (new §11, audible task
completion signal — see the task's persistent rule).

Commands executed (no device contact beyond what TASK-010 already recorded; no
boot mode, no reboot):

```bash
git checkout -b feature/bootloader-research
# web research only, plus local reading of build/venturi/* fetched in TASK-010
```

## 14. Source links

- Rebellos, "Create your own I9000/S8500 (& all S5PC110 based devices) bootloader &
  ultimate unbrick" — boot stages, entrypoints, OM resistors, signature behaviour —
  https://xdaforums.com/t/create-your-own-i9000-s8500-all-s5pc110-based-devices-bootloader-ultimate-unbrick.1233273/
- Replicant, "Serial Console" — PBL/SBL boot logs (PBL banner, `OM=0x9`,
  `IROM e-fused - Non Secure Boot Version`, `message.command/status/recovery`) —
  http://app2.osuosl.org:8090/projects/replicant/wiki/SamsungSerial
- Replicant, "Nexus S (I902x) bootloader" — iROM devices, OM pins, `OM_STAT`,
  `SECKEY`, 96 KB SRAM —
  http://app2.osuosl.org:8090/projects/replicant/wiki/NexusSI902xBootloader
- Gianluca Pacchiella, "Creating a BSP using Yocto for the Samsung Galaxy S
  (S5PV210)" — flashing-mode combo, FSA9280A, 619 kΩ UART jig —
  https://ktln2.org/2021/01/31/yocto-samsung-galaxy-s/
- AdamOutler, "Galaxy Player 5.0 Bootloader *ONLY* Hard Brick Recovery" — this
  family's failover into the iROM USB safe mode; UnBrickable Resurrector —
  https://xdaforums.com/t/galaxy-player-5-0-bootloader-only-hard-brick-recovery.1386669/
- AdamOutler, "The Captivate … AKA UnBrickable Mod" — "Modifying the OM pins means
  you can boot from USB, UART or MMC" —
  https://xdaforums.com/t/the-captivate-development-platform-mod-aka-unbrickable-mod.1206216/
- Hummingbird Interceptor BootLoader (HIBL) —
  https://www.rootzwiki.com/threads/hummingbird-interceptor-bootloader-for-sgs-series-and-similair.8968/
- Android bootloader control block (PARAM/misc) semantics —
  https://source.android.com/docs/core/architecture/bootloader/updating ,
  https://docs.u-boot-project.org/en/v2026.10/android/bcb.html
- Samsung *S5PV210 Hardware Design Guide* §4.2 (OM[5:0] table, OM5 ⇒ UART→USB) —
  https://www.manualslib.com/manual/1512233/Samsung-S5pv210.html?page=81
- Samsung *S5PV210 iROM Application Note* §1.2/§1.4 (ch0 first, ch2 fallback,
  integrity checks, secure boot) — summarised at
  https://blog.51cto.com/u_13472468/6173700
- frandroid, "Samsung Galaxy S 5.0 bloqué au démarrage" — this family's download
  mode combo (Vol Down + Home + Power), 2.3.6 root experience —
  https://forum.frandroid.com/topic/87633-samsung-galaxy-s-50-bloqu%C3%A9-au-d%C3%A9marrage/

---

*Prepared by Hermes Agent. Research only: no exploit, no boot-mode entry, no
reboot, no flashing, no partition access, no hardware modification, no SD write,
no package installation, no Android or PLC interaction. No unique device
identifiers are included.*
