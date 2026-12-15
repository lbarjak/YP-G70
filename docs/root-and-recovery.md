# Device identity, root and recovery — research notes

Reference notes for this specific device only. Nothing here is a procedure to run
today; every step that touches the device's firmware is behind an owner approval
gate (see `reports/TASK-008_root_research.md` §9).

**No unique identifiers in this file.** No serial numbers, MAC addresses, IMEI,
`android_id` or SIM identifiers are recorded here or anywhere in the repository.

## 1. What this unit actually is

Read with `getprop` (read-only) on 2026-12-16:

| Property | Value |
|---|---|
| `ro.product.model` / `ro.product.device` / `ro.product.board` | `YP-G70` |
| `ro.product.brand` / `ro.product.manufacturer` | `samsung` |
| `ro.board.platform` / `ro.hardware` | `s5pc110` / `smdkc110` (Exynos 3110, Cortex-A8) |
| `ro.build.fingerprint` | `samsung/YP-G70/YP-G70:2.3.6/GINGERBREAD/XXKPL:user/release-keys` |
| `ro.build.display.id` | `GINGERBREAD.XXKPL` |
| `ro.build.version.release` / `.sdk` | `2.3.6` / `10` |
| `ro.build.date` | Thu Apr 26 18:49:50 KST 2012 |
| `ro.build.type` / `ro.build.tags` | `user` / `release-keys` (Samsung-signed) |
| `ro.secure` / `ro.debuggable` | `1` / `0` |
| `ro.csc.sales_code` | `SER` (Russia) |
| kernel (`/proc/version`) | `2.6.35.7` `#2 PREEMPT`, gcc 4.4.0, built 2012-04-26 |

Reading: an **international Galaxy S WiFi 5.0 / Galaxy Player 5.0, model YP-G70**,
running the **official XXKPL 2.3.6 build** (PDA `G70XXKPL`, built 2012-04-26,
changelist 1105219 — matches SamMobile's listing for XET/XEF of the same PDA) with
a **Russian (SER) CSC**. Secure adb: `ro.secure=1`, so `adb shell` is uid 2000
(no `adb root`), and there is no `su` binary anywhere in `/system`.

## 2. Variants — do not generalise

| Model | Market | Distinguishing feature |
|---|---|---|
| `YP-G70` (this unit) | international ("Galaxy S WiFi 5.0") | physical home button; XX-series firmware |
| `YP-G70CWY/XAA`, `YP-G70XAA` | USA ("Galaxy Player 5.0") | capacitive buttons, no physical home button; ZC/XAA firmware |
| `YP-GB70`, `YP-GB70D` | Korea ("Galaxy Player 70 Plus") | different model family, KRLD2-class builds |
| `YP-G1` | 4" Galaxy Player / S WiFi 4.0 | different device, different kernel/partition layout |

Consequences:

- **Galaxy S (`GT-I9000`) procedures are not transferable.** Same SoC family, but
  a different partition table, different CSC set and a modem stack this device does
  not have. Flashing an I9000 ROM or PIT on a YP-G70 is a documented way to brick.
- Community kernels and ROMs are built per variant (international vs US); a kernel
  for the wrong variant boots but leaves hardware buttons dead — a failure mode
  reported repeatedly on XDA.
- Partition layouts differ by capacity (8 GB vs 16 GB) and by variant; a PIT for
  one layout on another device destroys the partition table.

Verify the variant before anything else:

```bash
adb shell getprop ro.product.model        # YP-G70
adb shell getprop ro.build.display.id     # GINGERBREAD.XXKPL
adb shell getprop ro.csc.sales_code       # SER
# and physically: does the home button move when pressed? (international = yes)
```

The physical check is HUMAN VALIDATION REQUIRED; the property check above is what
the agent can do.

## 3. Root paths that exist for this family, and their state on 2.3.6

| Path | Kind | Status for this unit |
|---|---|---|
| zergRush (CVE-2011-3874) | temporary, exploit, no flashing | **closed — verified statically (TASK-009).** The shipped `/system/lib/libsysutils.so` on this XXKPL build contains the upstream `qlimit` and `argc` guards and the `"Command too long"` message; AOSP `android-2.3.6_r1` has neither. `vold` links that library, so the exploit's argument spray cannot overflow. No exploit was executed. |
| GingerBreak (CVE-2011-1823) | temporary, exploit | **closed.** Fixed in 2.3.4; this is 2.3.6. |
| SuperOneClick (zergRush front-end) | temporary, exploit | inherits zergRush's fate |
| Odin flash of a CWM kernel (e.g. `YP-G70-Kernel-r14.tar` for international) | **persistent**, replaces the kernel | the documented 2.3.6 route in community guides; needs download mode + Odin + a signed-by-nobody kernel from a mirror |
| Odin flash of a pre-rooted stock ROM | persistent | same risk class, larger blast radius |
| `run-as` | — | present and setuid root, but only for `ro.debuggable=1`; this build is `0` |

"Temporary" here means *root until reboot* (a root shell and a `su` pushed into
`/data/local/tmp`), not "safe": the exploit still runs as the shell user and still
crashes a system service to win.

## 4. Download mode and recovery — documented, not exercised

Two community-documented entry methods exist for this family, and they disagree:

- **Volume Down + Power** until the yellow triangle appears ("Downloading...").
- **Power off, hold Volume Down, then plug in USB.**
- **Volume Down + Home + Power** (reported on frandroid for this family, 2012).

All three are reported working across variants; none was tested here (boot-mode
entry is outside this task), which is exactly why the entry method must be
confirmed on the unit before anything is flashed. If the panel shows `Phone -- ! -- PC`, the unbrick
guides state this *is* download mode with a blank-panel rendering, not a hard brick.

Recovery: stock 3e recovery accepts only Samsung-signed update packages; CWM
recovery arrives as part of a custom kernel (Odin, PDA slot) and is entered with
**Volume Up + Power**. Odin flashing must leave **Re-Partition unchecked** unless a
matching PIT is deliberately used, and Kies must not be running.

## 5. Firmware availability and provenance

Availability is good, provenance is the weak point:

| Source | What it is | Trust |
|---|---|---|
| SamMobile firmware archive | per-CSC Odin packages (`G70XXKPL` for XET/XEF, `G70XXKPF`, `G70XXKPE`, `G70DXKP6`, later `G70XEKP7`) | community mirror; ad-supported, login-gated, historically rate-limited |
| XDA "Stock ROMs Index" thread | links to mirrors, region notes | community, unversioned links, rot |
| XDA "Full recovery ROM for YP-G70 8G INTERNATIONAL" | a single-variant rescue package + PIT | community upload, 2012 |
| Samsung (official) | consumer firmware *notice* only; no public per-file checksums, no archive for 2012 devices | authoritative but does not publish what we need |

Nothing here publishes a **Samsung-signed manifest with per-file hashes** that can
be checked offline. What a package does carry:

- `tar.md5` container: an MD5 of the tar, i.e. a **corruption** check, not
  authenticity. Anyone can repack and recompute it.
- Samsung's own signature chain inside the images (`release-keys`), verified by the
  bootloader/recovery — so a tampered package is supposed to be rejected at flash
  time, but that check is performed *by the device you are trying to fix*.

Practical provenance rule: **only flash a package whose SHA-256 you can corroborate
from at least two independent sources**, and keep the file you validated. That is
not a cryptographic guarantee; it is a reduction of the risk of flashing a
repacked or corrupted image.

## 6. What root would and would not buy

Verified permission facts on this unit (read-only):

```
uid=2000(shell) groups=...,1003(graphics),1004(input),1007(log),1009(mount),1011(adb),...
/dev/graphics/fb0            0660 root:graphics     -> shell CAN write (this is why our apps work)
/sys/class/graphics/fb0/blank 0644 root:root         -> denied
/sys/class/backlight/s5p_bl/brightness 0644 system:system -> denied
/sys/class/lcd/s5p_lcd/lcd_power        0660 radio:system -> denied
/sys/power/wake_lock                   0660 radio:system -> denied
```

With root, those become writable — so root would buy:

- keeping the panel awake (`wake_lock`, `svc power stayon`, `FLAG_KEEP_SCREEN_ON`
  equivalent) — **the one thing the native app genuinely cannot do today**;
- brightness and LCD power control;
- killing `com.android.systemui` (status bar disappears until it restarts) and
  editing `settings.db` (`lockscreen.disabled`, `screen_off_timeout`);
- `FBIOPAN_DISPLAY`, `blank`, pixel-format changes — mutating framebuffer ioctls;
- an unprivileged-in-app replacement of the launcher/keyguard "experience" by
  disabling framework components.

Root would **not** buy display ownership:

- the compositor on this firmware is a thread inside `system_server` (TASK-004),
  not a separate `surfaceflinger` process that could be stopped cleanly; killing
  `system_server` restarts the framework (soft reboot loop);
- the compositor still composes layers into fb0 after root — root does not remove
  the writer, it only lets you kill it;
- tearing and scan-out behaviour live in the `s3cfb` driver and the display
  controller: no user-space privilege, root included, adds vsync, page-flip
  completion or a second scan-out path;
- the status bar and keyguard come back after any framework restart unless the
  components are disabled persistently, which is an Android-system modification
  with its own recovery requirements.

So root converts "the framework overwrites my frame" into "I can stop the
framework, and then nothing draws at all until I restart it" — which is not the
same as owning the panel, and pushes the project towards replacing the Android UI
rather than coexisting with it.

## 7. Risk comparison with the companion-APK route

| Dimension | Companion APK (no root) | Root via exploit | Root via Odin kernel/ROM |
|---|---|---|---|
| Reversible? | yes — uninstall the APK | yes — reboot drops it (if it works at all) | **mostly** — reflash stock with Odin; brick risk remains |
| Time to first result | medium (toolchain missing) | unknown (likely fails on this build) | medium (download mode + mirrors) |
| Worst case | app crashes, device unaffected | exploit crashes a service, device may reboot | bootloader/partition damage, data loss |
| Needs untrusted binaries | no (we build it) | yes (exploit binary from 2011) | **yes** (kernel/ROM from a mirror) |
| Solves keep-awake | **yes** (`FLAG_KEEP_SCREEN_ON`) | yes | yes |
| Removes status bar | yes (fullscreen activity) | temporary (kill SystemUI) | yes |
| Solves display ownership | no | no | no |
| Blast radius | one process | system services | whole device |

## 8. Decision inputs

1. The APK route is the only one that is reversible, needs no untrusted binary and
   still solves the two concrete pain points (status bar, keep-awake).
2. Its blocker is tooling, not risk: this host has `adb` and `javac` only —
   no `aapt`, `aapt2`, `dx`, `d8`, `apksigner`, `zipalign`, `android.jar`.
3. The root route's most attractive property (keep-awake) is already covered by a
   wake lock in an APK, with a fraction of the risk.
4. Neither route gives exclusive display ownership; that would need a kernel-level
   change or replacing the Android UI entirely, which is a different project.
