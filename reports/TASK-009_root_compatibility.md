# TASK-009 – zergRush Compatibility: Static Review

- **Task ID:** TASK-009
- **Role:** Hermes Agent (static analysis, documentation)
- **Supervisor:** ChatGPT (architecture, review)
- **Date:** 2026-12-16 (CET)
- **Device:** Samsung YP-G70, 8 GB international, `GINGERBREAD.XXKPL`, Android 2.3.6, kernel 2.6.35.7
- **Repository:** https://github.com/lbarjak/YP-G70
- **Branch:** `feature/root-compatibility` (from `feature/root-research`, **not merged**)
- **Report commit:** `5c32fd7` (the commit that introduced this report; the
  follow-up commit only replaces this placeholder with the identifier)

**Static review only.** No exploit execution, no adaptation, no compilation, no
device modification, no flashing, no package installation, no untrusted binaries
executed. The only binaries read were the device's own system libraries, copied
read-only and disassembled on the host.

## 1. Question

TASK-008 concluded that zergRush "very likely" fails on this exact XXKPL build,
based on a sibling device and on forum reports. This task asks for something
stronger: can compatibility be **established**, or is it ruled out, by reading
the published exploit and the shipped library instead of running anything?

## 2. What was read

| Source | Detail |
|---|---|
| zergRush source, published | `revolutionary/zergRush` `zergRush.c`, 653 lines, HEAD (`dcb996f0f2`, GPLv3 commit 2013-11-29), SHA-256 `c22f326a2025a83621e38ceb86ce29168a780b11429862a4378f86c5458a8166` |
| AOSP reference, vulnerable | `platform/system/core` tag `android-2.3.6_r1`, `libsysutils/src/FrameworkListener.cpp` |
| AOSP reference, fixed | same file, tag `android-4.0.4_r1` (the fix that CVE-2011-3874 describes as shipping in 2.3.7) |
| Device, shipped library | `/system/lib/libsysutils.so`, 18 088 bytes, copied read-only |
| Device, consumer | `/system/bin/vold`, 117 792 bytes — `readelf -d` shows `NEEDED libsysutils.so` |
| Historical reports | hwupgrade.it archive thread (Italian, 2012), frandroid topic 87633 (French, 2012) |

Everything else (CVE metadata, the sibling-device report) is carried over from
TASK-008 and re-cited, not re-investigated.

## 3. The exploit, from its own source

`zergRush.c` is a three-stage local root for Android 2.2/2.3:

1. **Setup** (`main`, lines 508-550): copies itself to `/data/local/tmp/boomsh`
   and `/system/bin/sh` to `/data/local/tmp/sh`, reads `ro.build.version.release`
   (2.3 ⇒ `heap_offset = 0x118`) and `ro.build.fingerprint`; if the fingerprint
   starts with `samsung` it sets `samsung = 1` and later sleeps ~40 s before each
   attempt.
2. **Locate libc** (`find_symbol`, line 149): `dlopen("/system/libc/libc.so")`,
   `dlsym("system")`, then `libc_base = system_ptr & 0xfff00000`. It also scans
   `/system/lib/libc.so` on disk for ROP gadgets (`add sp,#108`;`pop {r4-r7,pc}`,
   `pop {r0,pc}`) and re-reads the real libc base from `/proc/<pid>/maps`.
3. **Attack vold** (`send_zerglings`, lines 220-282): connects to the **vold**
   Unix socket (`socket_local_client("vold", ANDROID_SOCKET_NAMESPACE_RESERVED,
   SOCK_STREAM)`), then writes a command line composed of many space-separated
   tokens:

   ```
   ZERG ZZ <stack_pivot_addr>  ZZZZ ZZZZ ... (buffsz-2 times)  <heap_addr> ...
   ```

   The point is not the text but the **number and length of the arguments**.
   `Scooting` (line 562) tries candidate lengths from `allbuffsz[]` and calls
   `checkcrash()` after each: it is probing for a length at which vold's argument
   parser crashes. Success prints `[+] Zerglings found a way to enter !`,
   failure `[-] Hellions with BLUE flames !` (line 572).

So the entire exploit hinges on one property of the target: **vold's command
parser overflows when it is fed many or very long space-separated arguments.**

## 4. The vulnerability and the upstream fix

The parser is `FrameworkListener::dispatchCommand` in `libsysutils`. In
`android-2.3.6_r1` it is (verbatim, fetched from android.googlesource.com):

```c
char *argv[FrameworkListener::CMD_ARGS_MAX];   /* 16 */
char tmp[255];
...
*q = *p++;
if (!quote && *q == ' ') {
    *q = '\0';
    argv[argc++] = strdup(tmp);   /* no argc check */
    ...
}
q++;                              /* no qlimit check */
...
argv[argc++] = strdup(tmp);       /* no argc check */
```

Two unbounded writes: the `argv[]` array (16 entries → stack overflow with the
17th argument) and the 255-byte stack buffer `tmp`. That is CVE-2011-3874,
"does not properly handle a large number of arguments".

The fixed version (`android-4.0.4_r1`, the same fix CVE metadata attributes to
2.3.7) adds precisely:

```c
char *qlimit = tmp + sizeof(tmp) - 1;
...
if (q >= qlimit)          goto overflow;
...
if (argc >= CMD_ARGS_MAX) goto overflow;
...
overflow:
    cli->sendMsg(500, "Command too long", false);
    goto out;
```

## 5. What this device's library actually contains

`/system/lib/libsysutils.so` from this unit, disassembled with
`arm-linux-gnueabi-objdump -d` (build/ is gitignored; the excerpts are quoted here):

```
000021dc <_ZN17FrameworkListener15dispatchCommandEP12SocketClientPc>:
    21e8: sub   sp, #356                   ; stack frame for argv[16] + tmp[255]
    21fa: movs  r2, #64                    ; memset(argv, 0, 64)  -> 16 pointers
    2218: movs  r2, #255                   ; memset(tmp, 0, 255)
    2228: add.w r3, r5, #254               ; r3 = qlimit = tmp + sizeof(tmp) - 1
    ...
    224c: cmp   r2, r3
    224e: bcs.n 234a                       ; if (q >= qlimit) goto overflow
    2250: strb.w r5, [r2], #1              ; *q++ = *p++
    ...
    226a: cmp   r2, r3
    226c: bcs.n 234a                       ; second store, same guard
    226e: strb  r5, [r2, #0]
    ...
    2276: cmp   r4, #15                    ; argc
    227a: bgt.n 234a                       ; if (argc > 15) goto overflow
    2280: blx   strdup
    2288: str.w  r0, [r2, r4, lsl #2]      ; argv[argc++] = ...
    ...
    22aa: cmp   r4, #15
    22ae: bgt.n 234a                       ; same guard before the final argument
    ...
    234a: ldr   r2, [pc, #60]              ; "Command too long"
    2328: mov   r0, r7                     ; cli
    232a: mov.w r1, #500                   ; status
    2330: bl    SocketClient::sendMsg(int, char const*, bool)
```

and the string is present in the shipped file:

```
$ strings build/libsysutils.so | grep "Command too long"
Command too long
```

Mapping source fix → shipped code, guard by guard:

| Fixed AOSP (`4.0.4_r1`) | This device's `libsysutils.so` |
|---|---|
| `qlimit = tmp + sizeof(tmp) - 1` | `add r3, r5, #254` |
| `if (q >= qlimit) goto overflow` | `cmp r2, r3 ; bcs 234a` (twice, before each store) |
| `if (argc >= CMD_ARGS_MAX) goto overflow` | `cmp r4, #15 ; bgt 234a` (twice) |
| `cli->sendMsg(500, "Command too long", false)` | `mov r1, #500 ; bl sendMsg`, string present |
| absent in `2.3.6_r1` | present in the binary |

**Conclusion of the static comparison: Samsung shipped the upstream fix in this
build.** The parser that zergRush attacks is bounded in both dimensions, so the
"ZERG … ZZZZ …" spray cannot overflow `argv[]` or `tmp`; vold answers with
`500 Command too long` instead of smashing its stack. `vold` links this very
library (`NEEDED libsysutils.so`), so the patched parser is the one on the
exploit's path.

## 6. Two further observations, of different weight

1. **`dlopen` path (likely fatal, and earlier than the overflow).**
   `find_symbol()` opens `/system/libc/libc.so` and calls `die()` if that fails.
   On this device:

   ```
   $ adb shell ls -ld /system/libc /system/libc/libc.so
   /system/libc: No such file or directory
   /system/libc/libc.so: No such file or directory
   ```

   So the *published* source as it stands today would abort with `[-] dlopen`
   before it ever reaches vold. **Inference, not fact:** binaries circulated in
   2011 may have been built from an earlier revision (the file has 11 commits
   between 2011-10-06 and 2013-11-29), and one sibling-device report shows the
   same source getting past this point — which would mean `/system/libc` existed
   there, or the binary differed. This observation is therefore a *second*
   blocker with lower confidence, while §5 is the load-bearing one.

2. **Samsung mode.** `ro.build.fingerprint` on this unit begins with `samsung`,
   so the exploit sets `samsung = 1`, sleeps 40 s between attempts and adds
   Samsung-specific padding. It does not change the analysis: the overflow is
   still the mechanism.

## 7. Historical reports

**hwupgrade.it, YP-G70 thread, 7-8 October 2012 (Italian).** A user on 2.3.6
writes that SuperOneClick, DoomLord Root, Z4Root all fail. The reply:

> "ho avuto il tuo stesso problema e cercando in giro sono arrivato alla
> conclusione che il root per la versione stock del yp-g70 (2.3.6), con il kernel
> che monta, **non esiste**; ho risolto cambiando appunto kernel mettendone uno
> custom trovato in rete: 'rj kernel'. Dopo aver flashato il kernel con ODIN
> SuperOneClick funziona"

i.e. on stock 2.3.6 no exploit works; the working route was flashing rj's custom
kernel with Odin, after which SuperOneClick succeeded. Same device family, same
version, **same conclusion as the static analysis** — and the same remedy the
reports recommend (kernel flash, not an exploit).

**frandroid, "Samsung Galaxy S 5.0 bloqué au démarrage", January-April 2012
(French).** Two things matter:

- The poster first reports that on a 2.3.6 build *"ZergRush v4 ne fonctionne
  plus"* — it did work for them on 2.2.x.
- Later they flash **another** 2.3.6 build (`G70ZCKP9`, a different region) and
  there *"zergRush fait son boulot"* — it works again.

That contrast is the single most useful thing in the thread: **zergRush
compatibility on 2.3.6 is build-dependent, not version-dependent.** It also
explains why the CVE metadata ("affects 2.3.x up to and including 2.3.6") cannot
decide the question for a specific ROM, and why TASK-008's sibling-device
evidence was suggestive rather than conclusive. It is now superseded by §5, which
looks at *this* ROM's actual library.

Incidentally the thread also documents a **third** download-mode key combination
for this family: `Volume Down + Home + Power` (besides "Volume Down + Power" and
"Volume Down + USB insert" from TASK-008). That reinforces the TASK-008 note that
the entry method must be confirmed on the unit, not assumed.

## 8. Confirmed facts versus inference

| Statement | Status |
|---|---|
| The shipped `libsysutils.so` contains `qlimit` and `argc` bounds checks and the `"Command too long"` message | **VERIFIED** (disassembly + strings, §5) |
| Those checks are exactly the upstream fix for CVE-2011-3874 | **VERIFIED** (source diff §4 vs §5) |
| `vold` uses that library | **VERIFIED** (`NEEDED libsysutils.so`) |
| The vendor backported the fix into this XXKPL build | **VERIFIED** (a static diff of AOSP 2.3.6_r1 — which lacks the checks — against the shipped binary, which has them) |
| zergRush's token spray is therefore rejected with a 500 instead of overflowing | **Inference** with high confidence: the payload has far more than 16 space-separated tokens and far more than 255 bytes, both guarded; the exploit's own success test is "did vold crash" |
| zergRush would abort at `[-] dlopen` on this unit | **Inference (medium):** the path does not exist, but the 2011 binary may differ from today's source |
| zergRush cannot work on this build | **Inference, very high confidence**, resting on §5 |
| Compatibility **established** (i.e. the exploit would work) | **No — the opposite is established** |
| Actual on-device exploit run | **Not performed** — forbidden by the task, and unnecessary to reach the engineering decision |

## 9. Verdict

Compatibility **cannot be established**, and the evidence points the other way:
this firmware ships the fixed parser. Therefore, per the task's instruction, the
recommendation is the **minimal fullscreen companion APK** described below.

This also closes TASK-008's Gate B in a cheaper way than a device experiment: the
gate was "run the exploit to find out". The answer is now available without
running anything, so Gate B can be dropped rather than approved.

## 10. Recommended path: minimal fullscreen companion APK

Goal: remove the two things that actually hurt — the status bar and the display
sleeping — without flashing anything.

Design (unchanged from TASK-007/008, refined):

- One `Activity`, `Theme.NoTitleBar.Fullscreen`, no layout inflation, no
  animation, no background service. An opaque, static window so the compositor
  has nothing to redraw.
- `WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON` while the activity is resumed
  (no `WAKE_LOCK` permission needed for this flag).
- No permissions, no receivers, no exported components beyond the launcher intent.
- `targetSdkVersion`/`minSdkVersion` 8-10, Java 6/7-level bytecode (no desugaring,
  no AndroidX).
- Start order: launch the activity, then start the native HMI; on exit, finish the
  activity, which forces the framework to repaint the screen normally.
- Explicit non-goal: it does **not** give display ownership. The activity's own
  window is composed into fb0 like any other layer; the native app still draws
  behind the compositor's back. What the APK buys is a *quiet* screen (no status
  bar clock, no launcher, no dimming) — which is what the native app needs — and
  the panel staying on. It must be stated this way in any user-facing text.

Toolchain prerequisites (host, none installed today):

| Need | State | Notes |
|---|---|---|
| `adb` | present | `/usr/bin/adb` |
| `javac` | present | 25.0.5.1; must compile with `--release 8` or lower |
| `android.jar` (API 10) | **missing** | no SDK anywhere on the host |
| `aapt` / `aapt2` | **missing** | resource + manifest packaging |
| `dx` / `d8` | **missing** | Java bytecode → DEX (d8 with `--min-api 10`) |
| `apksigner` / `zipalign` | **missing** | signing (debug keystore is enough) |

Two workable routes, both needing an approved installation step:

1. **Android SDK command-line tools + `build-tools;30.0.3` + `platforms;android-10`.**
   Modern `d8` handles `--min-api 10`; `aapt2 link` produces the binary manifest.
   Caveat: recent build-tools no longer ship `dx`, and platform-10 is a
   download-only package.
2. **An older `build-tools` (25.x) with `platform-10`.** Closer to the era, `dx`
   still present, fewer compatibility questions; same flow.

Either way the build steps are: `aapt2 compile/link` → `javac --release 8` →
`d8 --min-api 10` → `zipalign` → `apksigner sign`. All of that is unverified on
this host until the toolchain exists; the report deliberately does not pretend
otherwise.

Fallback if the toolchain is refused: stay with the current native-only setup and
accept the status bar and the 10-minute sleep (TASK-007 mitigation only). That is
a known, bounded degradation, not a failure.

## 11. Remaining uncertainty

- No exploit was run, so "it fails" rests on static equivalence to the known fix
  plus the exploit's own mechanism. A single approved run would turn that into an
  observation, but it adds no engineering value: even a successful exploit would
  not solve display ownership (TASK-008 §9).
- Whether the 2011-era zergRush binary matches the current source's `dlopen` path
  is unknown and irrelevant to the conclusion.
- The APK route's real behaviour (compositor quietness, keep-awake duration,
  status-bar removal) is **untested** — it cannot be built on this host yet.

## 12. Files and commands

Created: this report. Modified: `docs/root-and-recovery.md` (status upgrade from
"very likely closed" to a statically verified backport).

Commands executed (all read-only; `build/` is gitignored and holds no committed
binaries):

```bash
git checkout -b feature/root-compatibility
curl -sL https://raw.githubusercontent.com/revolutionary/zergRush/master/zergRush.c -o build/zergRush.c
curl -sL "https://android.googlesource.com/platform/system/core/+/refs/tags/android-2.3.6_r1/libsysutils/src/FrameworkListener.cpp?format=TEXT" | base64 -d
curl -sL "https://android.googlesource.com/platform/system/core/+/refs/tags/android-4.0.4_r1/libsysutils/src/FrameworkListener.cpp?format=TEXT" | base64 -d
adb shell ls -ld /system/libc /system/libc/libc.so /system/lib/libc.so /dev/socket/vold /system/lib/libsysutils.so /system/bin/vold
adb pull /system/lib/libsysutils.so build/libsysutils.so
adb pull /system/bin/vold build/vold
arm-linux-gnueabi-readelf -sW/-d build/libsysutils.so build/vold
arm-linux-gnueabi-objdump -d build/libsysutils.so
strings build/libsysutils.so
```

## 13. Evidence links

- zergRush source — https://github.com/revolutionary/zergRush (HEAD `dcb996f0f2`)
- CVE-2011-3874 — https://www.cve.org/CVERecord?id=CVE-2011-3874 ;
  https://androidvulnerabilities.org/vulnerabilities/zergRush (affected 2.2.x-2.3.6,
  fixed 2.2.3/2.3.7)
- AOSP `FrameworkListener.cpp`, vulnerable — https://android.googlesource.com/platform/system/core/+/refs/tags/android-2.3.6_r1/libsysutils/src/FrameworkListener.cpp
- AOSP `FrameworkListener.cpp`, fixed — https://android.googlesource.com/platform/system/core/+/refs/tags/android-4.0.4_r1/libsysutils/src/FrameworkListener.cpp
- hwupgrade.it, "Samsung Galaxy S WiFi 5.0 YP-G70", page 3 (2012-10) —
  https://www.hwupgrade.it/forum/archive/index.php/t-2388966-p-3.html
- frandroid, "Samsung Galaxy S 5.0 bloqué au démarrage" (2012) —
  https://forum.frandroid.com/topic/87633-samsung-galaxy-s-50-bloqu%C3%A9-au-d%C3%A9marrage/

## 14. Conclusions

1. The exploit's only mechanism is overrunning `vold`'s command parser with many
   or long arguments; the shipped `libsysutils.so` on this exact firmware has the
   upstream `qlimit` and `argc` guards and reports `500 Command too long`.
2. That is a **vendor backport**, demonstrated by diffing the shipped binary
   against AOSP `android-2.3.6_r1` (no checks) and against the fixed version
   (identical checks).
3. Two historical, independent communities reached the same conclusion in 2012 by
   trial: on stock 2.3.6 the exploits fail, and the only working route was to
   flash a custom kernel first. The French thread adds that the outcome varies
   **per build**, which is exactly why the static check had to be done on this
   ROM rather than inferred from the version number.
4. Compatibility is therefore **not established — it is excluded**. The exploit
   route is closed, and TASK-008's Gate B (a device experiment) can be dropped.
5. The recommended next step is the minimal fullscreen companion APK with
   `FLAG_KEEP_SCREEN_ON`, gated on installing an Android build toolchain, and
   described honestly as a quiet-screen and keep-awake measure — not as display
   ownership.

---

*Prepared by Hermes Agent. Static review only: no exploit executed, adapted or
compiled; no device modification, flashing or package installation; the only
binaries read were this device's own system libraries, copied read-only and
disassembled on the host. No unique device identifiers are included.*
