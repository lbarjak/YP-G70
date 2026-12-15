# TASK-008 – Root Feasibility and Recovery Research

- **Task ID:** TASK-008
- **Role:** Hermes Agent (research, documentation)
- **Supervisor:** ChatGPT (architecture, review)
- **Date:** 2026-12-16 (CET)
- **Device:** Samsung YP-G70 (see §3), Android 2.3.6 / API 10, Linux 2.6.35.7
- **Repository:** https://github.com/lbarjak/YP-G70
- **Branch:** `feature/root-research` (from `feature/display-stabilization`, **not merged**)
- **Report commit:** `15da9bd` (the commit that introduced this report; the
  follow-up commit only replaces this placeholder with the identifier)

**Research only.** No root attempt, no exploit executed, no APK installed, no
flashing, no reboot, no boot-mode entry, no partition access, no system change, no
package installation. Every device interaction below is a read-only property or
permission query.

Companion document: `docs/root-and-recovery.md` (the reference notes this report
summarises: identity, variants, download mode, firmware provenance, risk table).

## 1. Objective

Decide, on evidence rather than folklore, whether rooting this specific unit is a
credible path to the two things the project still lacks — **panel keep-awake** and
**display ownership** — and what it would cost in risk and reversibility compared
with the Android companion application.

## 2. TASK-007 owner validation — recorded

Per the supervisor, and recorded in `reports/TASK-007_validation_addendum.md`:

- **Safety gate CLOSED:** PLC command input is disabled by the owner.
- Isolated simulator session `display7`, HMI with shadow mode at 5 Hz:
  **eight toggles, all successful, zero timeouts**, labels and colours correct, no
  visible Android interference during the short test, clean EXIT.
- Longer idle test: the display slept after the **10-minute** timeout.
- `svc power stayon true` failed (permission errors, process killed);
  `dumpsys power` shows `mStayOnConditions=0`; `/system/bin/settings` is absent.

This upgrades TASK-007's "HMI with `--display shadow`: NOT TESTED" to
owner-validated for a short session, and confirms the power dimension is
framework-owned.

## 3. Device identity (read-only, no unique identifiers)

| Property | Value |
|---|---|
| model / device / board | `YP-G70` |
| platform / hardware | `s5pc110` / `smdkc110` (Exynos 3110, Cortex-A8) |
| build fingerprint | `samsung/YP-G70/YP-G70:2.3.6/GINGERBREAD/XXKPL:user/release-keys` |
| build / release / SDK | `GINGERBREAD.XXKPL` / `2.3.6` / `10` |
| build date, host | 2012-04-26 18:49:50 KST, `SEI-27` |
| type / tags | `user` / `release-keys` |
| `ro.secure` / `ro.debuggable` | `1` / `0` |
| CSC sales code | `SER` (Russia) |
| kernel | `2.6.35.7 #2 PREEMPT`, gcc 4.4.0, built 2012-04-26 |
| eMMC | `mmcblk0` = 7 757 824 KiB ⇒ **8 GB** variant, 17 partitions |
| `/data` | ~1 GB partition, ~15 MB free |

Serial number, IMEI, MAC and `android_id` were deliberately not collected; the only
identifier-adjacent value in this report is the firmware build string, which
identifies the *firmware*, not the unit.

XXKPL is a documented official build: SamMobile lists **G70XXKPL, Android 2.3.6,
built 26 April 2012, changelist 1105219** for at least XET (Italy) and XEF
(France) — the same PDA with different CSC, which is consistent with this unit's
`SER` CSC.

## 4. Variants — why Galaxy S advice must be refused

| Model | Market | Distinguishing feature |
|---|---|---|
| **YP-G70** (this unit) | international, "Galaxy S WiFi 5.0" | physical home button, XX-series firmware |
| YP-G70CWY/XAA, YP-G70XAA | USA, "Galaxy Player 5.0" | capacitive buttons, ZC/XAA firmware |
| YP-GB70, YP-GB70D | Korea, "Galaxy Player 70 Plus" | separate family, KRLD2-class builds |
| YP-G1 | 4" Galaxy Player / S WiFi 4.0 | different device and layout |

- Different **partition layouts** exist per variant and capacity (8 GB vs 16 GB);
  a PIT from the wrong layout destroys the table.
- Community kernels/ROMs are per variant: the wrong one boots but leaves the
  hardware buttons dead (a repeatedly reported failure).
- **Galaxy S (GT-I9000) procedures are not transferable** — same SoC family, but a
  different partition table, CSC set and a modem stack this device lacks.

Evidence: XDA "Which variant do you have?", XDA "International vs US" (states the
hardware is the same apart from the home button), the general variant/rules
warnings at the top of the YP-G70 unbrick guide, and SamMobile's per-CSC firmware
list, which contains US (`XAA`, `XTC`), European (`XET`, `XEF`, `XEO`, `XEN`, `NEE`)
and "unknown" (`XAX`, `XER`) packages for the same `YP-G70` model string.

## 5. Root methods, and their state on this build

| Method | Kind | Evidence of status on 2.3.6 | Assessment for this unit |
|---|---|---|---|
| **zergRush** (CVE-2011-3874) | temporary exploit, no flashing | CVE/nvuln record: affects 2.3.x **up to and including 2.3.6**; **fixed upstream in 2.3.7** | upstream says vulnerable; **Samsung backported the fix** — see below |
| **GingerBreak** (CVE-2011-1823) | temporary exploit | affects 2.x **before 2.3.4** (vold) | **closed** (this is 2.3.6) |
| **SuperOneClick** | front-end for the two above | inherits their status | closed on 2.3.6 |
| **Odin flash of a CWM kernel** (e.g. `YP-G70-Kernel-r14.tar`, international) | **persistent**, replaces the kernel | community guides present this as *the* 2.3.6 route | works in principle; needs download mode + Odin + a mirror-sourced kernel |
| **Odin flash of a pre-rooted stock ROM** | persistent | same family of guides | same risk, larger blast radius |
| `run-as` | — | present, setuid root, but only for `ro.debuggable=1` | unusable (`ro.debuggable=0`) |

The decisive evidence against the exploit route on this firmware:

1. XDA thread titled "[REF] ROOT via ZergRush Exploit Superoneclick v2.2 **[does
   NOT work for 2.3.6 any more]**: … Apparently they fixed the ZergRush exploit."
2. `revolutionary/zergRush` **issue #2**, "zergRush not functioning on android
   2.3.6": a Samsung Galaxy Player 70 Plus (**YP-GB70D**), **2.3.6, kernel
   2.6.35.7** — the same kernel generation as this unit — dumps
   `[+] Found a Samsung, running Samsung mode … [-] Hellions with BLUE flames!`
   i.e. the exploit fails.
3. A community guide for the 2.3.6 update says explicitly that the older methods
   were "patched and disabled" and that the 2.3.6 route is *flash a CWM kernel
   first, then root*.

Honest limit: (2) is a **sibling device**, not a YP-G70, and (1) is a
search-visible thread title plus snippet that the site would not serve to this
host (bunny.net challenge; no archived copy). **Nobody has verified the exploit
against this exact XXKPL build.** The strong prior is that it fails, and the only
way to know is to run it, which is an exploit execution and needs explicit owner
approval (§11, Gate B).

### Temporary versus persistent

- *Temporary* (exploit): root until reboot; nothing is written to `/system`; a
  reboot is the rollback. Still crashes a system service to win, so "temporary"
  describes the footprint, not the safety.
- *Persistent* (Odin): a new kernel or a whole ROM; survives reboot; rollback is
  another flash of a stock package, and the device is unusable in between.

### Known failure modes (all documented by the community)

- Exploit fails harmlessly (most likely here) or crashes `vold`/`system_server` and
  reboots the device.
- Wrong-variant kernel: boots, hardware buttons dead, sometimes no touch.
- Wrong PIT or "Re-Partition" without a PIT: destroyed partition table, unbootable.
- Interrupted Odin write (cable, Kies running, dead battery): half-written
  bootloader or kernel — the classic hard brick.
- Data loss: a reflash wipes userdata; **no backup is possible without root first**
  (chicken-and-egg), so anything on the device must be treated as disposable.

## 6. Firmware availability, provenance and checksums

Availability: **good**. SamMobile's archive carries the whole YP-G70 line, e.g.
`G70XXKPL` (2.3.6, XET/XEF, changelist 1105219 — this unit's PDA), `G70XXKPE`
(2.3.5/2.3.6 across XEO/NEE), `G70XXKPF` (2.3.5, XAX), `G70DXKP6` (XTC, Americas),
and a later `G70XEKP7` (XER) as the newest listed. A dedicated "full recovery ROM
for YP-G70 8G INTERNATIONAL" package plus an 8 GB international PIT circulates on
XDA and via guide sites.

Provenance: **weak, and this is the core risk.**

- There is **no public Samsung-signed manifest with per-file hashes**. Samsung's
  consumer pages say "update with Kies/Smart Switch"; they do not publish archives
  or checksums for a 2012 media player.
- Odin packages are typically `tar.md5`: an MD5 **of the tar**, i.e. a corruption
  check that anyone can recompute. It is not authenticity.
- Authenticity rests on Samsung's `release-keys` signature inside the images, which
  is verified **by the device** at flash time — the very device being repaired.
- Mirrors rot: many 2012 links are dead (hotfile, megaupload, db.tt), which pushes
  users towards whatever re-upload is alive.

Practical rule adopted for this project: **only flash a package whose SHA-256 can
be corroborated from at least two independent sources, and keep the validated
file.** That reduces the chance of flashing a repack or a truncated download; it is
not a cryptographic guarantee.

Also note what is *not* recoverable: the device's unique per-unit data (EFS-class
partitions, if any) cannot be backed up without root, so a persistent-root path
should be treated as one-way for unit-specific data even if the firmware is
restorable.

## 7. Recovery and restoration prerequisites

Documented entry points (two community versions, they disagree — see §8):

- **Download mode:** "Volume Down + Power until the yellow triangle" (recovery-ROM
  guide) or "power off, hold Volume Down, then connect USB" (rooting guide).
- `Phone -- ! -- PC` on the screen is reported to *be* download mode with a blank
  panel, not a dead device.
- **Recovery:** stock 3e recovery (Samsung-signed zips only); CWM arrives with a
  custom kernel and is entered with **Volume Up + Power**.

Restoration prerequisites, before any modification:

1. A corroborated stock package for **this variant and capacity** (8 GB
   international; `G70XXKPL`-class, matching CSC or at least a compatible
   multi-CSC).
2. A matching PIT **only** if the guide for that package requires re-partitioning;
   otherwise Re-Partition stays unchecked.
3. Odin (Windows) or Heimdall (Linux) plus Samsung USB drivers; Kies not running.
4. A known-good USB cable and a charged battery.
5. Written proof that download mode is reachable **on this unit** before flashing
   anything (that alone is a safe, read-only-ish check — but it is boot-mode entry,
   so it needs approval).
6. Acceptance that userdata will be lost.

## 8. Uncertainty register

| Item | Status | How to settle it |
|---|---|---|
| zergRush behaviour on **this** XXKPL build | **unknown** (sibling-device evidence only) | would require executing the exploit — gate B |
| Download-mode key combination for this exact variant | two conflicting community versions | owner performs it, once, with approval |
| Existence of a public `SER` (Russia) CSC package | not found in the listings reachable today; XET/XEF of the same PDA are | search SamMobile by region, or accept a compatible multi-CSC |
| SHA-256 of any specific firmware package | **not established** — no file was downloaded | obtain from two independent sources when a package is actually needed |
| Whether this unit has an EFS-class partition worth preserving | unknown (no root, no partition access) | out of scope without root |
| Physical home button (variant confirmation) | HUMAN VALIDATION REQUIRED | owner presses it |

## 9. What root would and would not solve

Permission facts measured read-only on this unit:

```
uid=2000(shell) groups=...,1003(graphics),1004(input),1007(log),1009(mount),1011(adb),...
/dev/graphics/fb0                     0660 root:graphics   -> shell CAN write (why our apps work)
/sys/class/graphics/fb0/blank         0644 root:root       -> denied
/sys/class/backlight/s5p_bl/brightness 0644 system:system   -> denied
/sys/class/lcd/s5p_lcd/lcd_power       0660 radio:system    -> denied
/sys/power/wake_lock                  0660 radio:system    -> denied
```

**Root would solve keep-awake and panel power:** `wake_lock`, `svc power stayon`,
brightness, `lcd_power`, and (via `settings.db`) the screen-off timeout and
`lockscreen.disabled`. It would also allow killing `com.android.systemui` (status
bar gone until it restarts) and the mutating framebuffer ioctls (`FBIOPAN_DISPLAY`,
`blank`, pixel format).

**Root would not solve display ownership:**

- The compositor on this firmware is a **thread inside `system_server`**
  (TASK-004), not a stoppable `surfaceflinger` process; killing `system_server`
  restarts the framework.
- Root does not remove the writer, it only allows killing it — after which nothing
  draws until the framework comes back.
- Tearing and scan-out live in `s3cfb` and the display controller. No user-space
  privilege adds vsync, page-flip completion or a second scan-out path.
- The status bar and keyguard return after any framework restart unless components
  are disabled persistently — an Android-system modification with its own recovery
  requirements.

Net: root turns "the framework overwrites my frame" into "I can stop the framework,
and then the screen is static". That is coexistence-by-force, not ownership, and it
is the same destination the companion-APK route reaches with less risk.

## 10. Risk and reversibility versus the companion APK

| Dimension | Companion APK (no root) | Root via exploit | Root via Odin |
|---|---|---|---|
| Reversible | yes, uninstall | yes, reboot (if it works) | mostly, reflash; brick risk |
| Needs untrusted binaries | no — we build it | yes (2011 exploit) | **yes** (kernel/ROM from a mirror) |
| Solves keep-awake | **yes** (`FLAG_KEEP_SCREEN_ON`) | yes | yes |
| Removes status bar | yes (fullscreen activity) | temporary (kill SystemUI) | yes |
| Solves display ownership | no | no | no |
| Worst case | an app crash | service crash / reboot | bootloader or partition damage |
| Blocker today | toolchain (no SDK build-tools on the host) | likely fails on this build | download mode + provenance of packages |

The keep-awake win — the only capability the native app genuinely lacks — is
available **without root**, through a wake lock in a fullscreen activity. That
single fact moves the decision: root's remaining unique value is "remove the
framework from the picture", which is exactly the part it cannot actually do.

## 11. Proposed staged plan (approval gates, nothing executed)

**Stage 0 — done (this task).** Identity, variants, permission basis, evidence
gathering, risk comparison. No device modification.

**Gate A — toolchain for the APK route.** Approve installing Android SDK
command-line tools (`build-tools` + `platforms;android-10`, or an older
build-tools) on the development host. Output: a buildable minimal fullscreen
activity, `FLAG_KEEP_SCREEN_ON`, no root, uninstallable. Lowest risk, resolves the
owner's two pain points.

**Gate B — controlled exploit evaluation (only if A is rejected).** Explicit
approval to *execute* zergRush against this unit, with the expectation of failure.
Rollback: reboot. Preconditions: nothing important on the device; a documented
"nothing was written" check afterwards (`/system` mtime survey, no `su` in
`/system`); stop on the first crash/reboot. Value: converts §8 uncertainty into a
fact.

**Gate C — recovery readiness drill (required before any persistent change).**
Owner reaches download mode on this unit and returns; the agent verifies that a
corroborated stock package exists with a two-source SHA-256, and that Odin/Heimdall
+ drivers are available. No flashing yet. This gate exists because the recovery
path is the only thing that makes stage D acceptable.

**Gate D — persistent root (last resort).** Odin flash of a variant-correct CWM
kernel, then root from recovery. Only if B or C shows it is needed, and only with
Gate C complete. Rollback: reflash the stock package validated at Gate C.

**Gate E — ownership decision (independent of root).** If true display ownership is
required, the honest options are a kernel-level change (framebuffer/compositor
handoff) or replacing the Android UI — both are new projects, not tuning.

## 12. Commands executed (all read-only)

```bash
git checkout -b feature/root-research
adb shell getprop                                   # filtered on the host, identifiers dropped
adb shell cat /proc/version ; adb shell cat /proc/partitions
adb shell df /data /system
adb shell ls -l /system/bin/su /system/xbin/su /system/bin/run-as
adb shell ls -l /sys/power/wake_lock /sys/class/backlight/s5p_bl/brightness \
                /sys/class/lcd/s5p_lcd/lcd_power /sys/class/graphics/fb0/blank /system/bin/svc
adb shell id
```

Web research (evidence links in §13). No download of any firmware, exploit or APK;
no boot-mode entry; no reboot.

## 13. Evidence links

Device and variants:

- Samsung YP-G70 user manual (SKU list: `YP-G70CW`, `YP-G70C/NAW`, `YP-G70CWY`,
  `YP-G70`) — https://www.bhphotovideo.com/lit_files/25503.pdf (mirror),
  archive.org copy — https://archive.org/details/central-manuals-player_samsung_YPG70_Galaxy_Player_5.0_English_UM.pdf
- XDA, "Which variant do you have?" — https://xdaforums.com/t/q-which-variant-do-you-have.1429624/
- XDA, "International vs US" — https://xdaforums.com/t/international-vs-us.2037638/
- XDA, "[Player5][GUIDE] Unbrick + Recovery + Backup Instructions for YP-G70" —
  https://xdaforums.com/t/player5-guide-unbrick-recovery-backup-instructions-for-yp-g70.2001170/
  (challenge-walled for this host; title/snippets used)
- XDA, "[STOCK ROM] Samsung Galaxy Player/S Wifi 5.0 Stock Roms Index" —
  https://xdaforums.com/t/stock-rom-samsung-galaxy-player-s-wifi-5-0-stock-roms-index.2192488/

Root methods:

- CVE-2011-3874 (zergRush) — https://www.cve.org/CVERecord?id=CVE-2011-3874 ;
  https://androidvulnerabilities.org/vulnerabilities/zergRush (affects 2.3.x through
  2.3.6, fixed 2.2.3/2.3.7)
- `revolutionary/zergRush` issue #2, "zergRush not functioning on android 2.3.6" —
  https://github.com/revolutionary/zergRush/issues/2
- XDA, "[REF] ROOT via ZergRush Exploit Superoneclick v2.2 [does NOT work for 2.3.6
  any more]" — https://xdaforums.com/t/ref-root-via-zergrush-exploit-superoneclick-v2-2-does-not-work-for-2-3-6-any-more.1340425
- CVE-2011-1823 (GingerBreak) — https://www.cve.org/CVERecord?id=CVE-2011-1823 ;
  https://www.f-secure.com/v-descs/exploit-android-gingerbreak (affects < 2.3.4)
- NerdsChalk, "Install CWM Recovery and Root Samsung Galaxy Player 5.0, Both USA and
  International Versions" (2.3.6-specific route) —
  https://nerdschalk.com/install-cwm-recovery-and-root-samsung-galaxy-player-5-0-both-usa-and-international-versions
- XDA, "[KERNEL][CWM][OC&UV] rj's custom kernel for Galaxy Player 5.0 INTL (YP-G70)
  r14" — https://xdaforums.com/t/kernel-cwm-oc-uv-rjs-custom-kernel-for-galaxy-player-5-0-intl-yp-g70-r14.1414565
- Android Authority, rj's kernel guide (Odin flow) —
  https://www.androidauthority.com/galaxy-player-5-0-s-wi-fi-rj-custom-kernel-overclock-84994

Firmware:

- SamMobile firmware index for YP-G70 — https://www.sammobile.com/samsung/galaxy-player-50/firmware/
- SamMobile `G70XXKPL` XET — https://sammobile.com/samsung/galaxy-player-50/firmware/YP-G70/XET/download/G70XXKPL/4485
- SamMobile `G70XXKPL` XEF — https://sammobile.com/samsung/galaxy-player-50/firmware/YP-G70/XEF/download/G70XXKPL/4360
- SamMobile `G70XXKPE` XEO — https://sammobile.com/samsung/galaxy-player-50/firmware/YP-G70/XEO/download/G70XXKPE/12998
- SamMobile `G70XXKPF` XAX — https://sammobile.com/samsung/galaxy-player-50/firmware/YP-G70/XAX/download/G70XXKPF/27492
- SamMobile `G70DXKP6` XTC — https://sammobile.com/samsung/galaxy-player-50/firmware/YP-G70/XTC/download/G70DXKP6/10862
- NerdsChalk, "Recovery ROM for Bricked Samsung Galaxy Player YP-G70" (8 GB
  international PIT, Odin flow) —
  https://nerdschalk.com/recovery-rom-for-bricked-samsung-galaxy-player-yp-g70
- XDA, "[Recovery ROM] Full recovery ROM for YP-G70 8G INTERNATIONAL" —
  https://forum.xda-developers.com/showthread.php?t=1457181

## 14. Conclusions

1. This unit is an **8 GB international YP-G70** on the official **XXKPL 2.3.6**
   build with a `SER` CSC, secure adb and no `su`. That is a well-documented
   firmware, and its firmware identity is not in doubt.
2. The **exploit route is very likely dead on this build**: Samsung backported the
   zergRush fix into 2.3.6, and a sibling device with the same kernel generation
   shows the exploit failing. GingerBreak has been closed since 2.3.4. Only running
   it would turn that prior into a fact, and that requires explicit approval.
3. The **viable root route is Odin**: flash a variant-correct CWM kernel, then root
   from recovery. It is persistent, it depends on mirror-sourced binaries with no
   verifiable checksum chain, and its worst case is a device that needs a recovery
   package to come back.
4. **Root would fix keep-awake, not ownership.** The compositor is a thread inside
   `system_server`; root lets you kill it and leave a static screen, not take the
   panel.
5. **Keep-awake is available without root** through a wake lock in a fullscreen
   companion activity. The APK route's only blocker is a missing build toolchain on
   the development host, which is a far cheaper problem than a brick.
6. The staged plan therefore puts the APK first (Gate A), the recovery drill second
   (Gate C), and root last (Gate B/D), with the ownership question (Gate E) kept
   separate because neither route answers it.

## 15. Proposed next steps

1. Owner decision on Gate A (SDK build-tools installation) — unblocks the
   low-risk path to keep-awake and fullscreen.
2. If root is still wanted: Gate B (controlled exploit evaluation, expect failure)
   followed by Gate C (download-mode and recovery-readiness drill) before anything
   persistent.
3. Do not pursue Gate D until Gates B and C are both closed; the recovery path is
   what makes a persistent change survivable.
4. Keep Gate E (true ownership) as a separate project decision — kernel-level work
   or replacing the Android UI, neither of which root alone provides.

---

*Prepared by Hermes Agent. Research only: no root attempt, no exploit executed, no
firmware or APK downloaded, no flashing, no reboot, no boot-mode entry, no
partition access, no system or package changes. Device interaction was limited to
read-only property, permission and partition-size queries. All identifiers that
could single out this unit were excluded from the repository.*
