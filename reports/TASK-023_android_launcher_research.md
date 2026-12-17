# TASK-023 — Android home screen launcher feasibility

**Task:** can the owner start the existing `hmi_launch` from a home-screen icon on
stock Android 2.3.6, without a PC or USB — ideally after a reboot?
**Branch:** `feature/android-launcher-research` (from `production` `36117dc`;
investigation only, no merge, no tag), fast-forwarded into `production`.
**Status:** **closed** (2026-12-17). The investigation deliverable was complete
with `6c4d97a` and its identifier record `777330c`; no hardware validation was
needed for a read-only investigation. Its ranked option 2 (a wireless start/stop
control path) was implemented in TASK-024 as an MQTT control daemon rather than
the unix-socket variant, and TASK-024 was itself closed after owner validation.
Closeout commit cited in §14.
**Result:** no legitimate icon-only path exists on this build. The blockers are
measured, not guessed: an APK's child runs as the app's uid, that uid has no
framebuffer or input access, `/data` is mounted `nosuid`, and the app cannot write
`/data/local/tmp`. The SSH fallback is blocked by something more basic than crypto:
this image has **no `/etc/passwd` and no `/etc/group` at all**, so a stock sshd has
no account to authenticate. Reboot persistence is the same wall for every option and
needs root or a system app. Options are ranked in §9; the smallest next step is §11.

## 1. Method and boundaries

Read-only inspection only: `ls`, `cat /proc`, `getprop`, `pm list packages`, one
small static probe (`tests/probes/ssh_precheck/`). No APK was installed, no SDK was
installed, nothing was rooted, no permission was bypassed, no system file was
modified, no service was registered, the device was not rebooted, and **no listening
socket was created** (so "can the shell uid bind 2222" is `[N]`, not measured).

Every claim carries the project's tag: `[V]` verified on this device, `[O]` owner
observation, `[H]` hypothesis, `[N]` not tested, `[P]` project policy.

## 2. Environment `[V]`

| Fact | Value |
|---|---|
| fingerprint | `samsung/YP-G70/YP-G70:2.3.6/GINGERBREAD/XXKPL:user/release-keys` |
| `ro.build.version.sdk` / release | `10` / `2.3.6` |
| `ro.build.type` / `ro.debuggable` | `user` / `0` |
| `ro.secure` | `1` |
| `/data` mount | `rfs rw,nosuid,nodev` — **exec allowed, setuid ignored** |
| `/system` mount | `rfs ro` |
| `/mnt/sdcard` mount | `vfat rw,nosuid,nodev,noexec` — no binaries run from SD |
| free space | `/data` 1 G total, ~1 G free; `/system` 5 M free |
| SELinux | absent — `/sys/fs/selinux` does not exist, DAC only |
| `su`, `sshd`, `telnetd`, `nc` | none present |
| installed packages | 125, including F-Droid, Firefox, no terminal emulator, no automation app |

## 3. The two privilege worlds `[V]`

This is the crux of the whole task: an APK does not run as `shell`.

```
$ adb shell cat /proc/242/status        # com.sec.android.app.twlauncher
Uid:    10002 10002 10002 10002
Gid:    10002 10002 10002 10002
Groups: 1015 3002 3003                  # sdcard_rw, net_bt, inet

$ adb shell cat /proc/self/status       # the ADB shell / hmi_launch parent
Uid:    2000 2000 2000 2000
Gid:    2000 2000 2000 2000
Groups: 1003 1004 1007 1009 1011 1015 3001 3002 3003   # graphics, input, ...
```

The groups come from `<permission><group gid=…/></permission>` mappings in
`/system/etc/permissions/platform.xml` `[V]`:

| gid | mapped from |
|---|---|
| `inet` (3003) | `android.permission.INTERNET` |
| `sdcard_rw` (1015) | `android.permission.WRITE_EXTERNAL_STORAGE` |
| `input` (1004) | **only** `android.permission.DIAGNOSTIC` |
| `graphics` (1003) | **no permission at all** — not obtainable by any APK, signed or not |

`graphics` and `input` are handed out by `init` to specific services, not by the
permission system `[V]` (`/init.rc`): `mediaserver` and `samsungani` get
`graphics`; `memsicd`, `orientationd` and `geomagneticd` get `input`. No app service
in `init.rc` gets either, and `zygote` starts app processes with groups derived from
the permission mappings above.

## 4. Device nodes and files an app would need `[V]`

```
crw-rw---- root graphics  /dev/graphics/fb0            # the panel, 0660
crw-rw---- root input     /dev/input/event5            # the touchscreen, 0660
drwxrwx--x shell shell    /data/local/tmp              # others: --x, i.e. traverse only
-rwxr-xr-x shell shell    /data/local/tmp/mqtt_hmi     # world-executable
-rw-r--r-- shell shell    /data/local/tmp/mqtt_hmi.log # world-readable
-rw-rw-rw- shell shell    /data/local/tmp/hmi.conf      # world-*writable*
```

Consequences, all deterministic DAC rather than inference:

- an app uid (no `graphics`, no `input`) **cannot open `fb0` or `event5`**;
- an app **can execute** `/data/local/tmp/mqtt_hmi` (file 0755, directory `--x` for
  others) — but it runs as the app uid, so the very first `open("/dev/graphics/fb0")`
  fails and the program exits with `framebuffer port failed` (code path measured in
  TASK-014/022; the EACCES for a non-graphics uid follows from the mode above);
- an app **cannot create or write** anything in `/data/local/tmp` (others have `--x`
  only), so the HMI could not write its pidfile, its ready file or its log either;
- an app **can read** `mqtt_hmi.log` and **can overwrite** `hmi.conf` if it knows the
  path — an information leak and a configuration-integrity hole worth fixing in a
  future task (`chmod 600`, or a 0700 subdirectory).

## 5. What a home-screen icon can actually launch `[H]`

Android 2.3 launchers create shortcuts from **Intents**; a shortcut names a
component (`ComponentName`) plus an action, not a command line. `[P]` There is no
stock "run this shell command" shortcut, and the device has no automation app
installed. So an icon must start an **Activity** in an installed APK, and whatever
that Activity starts runs as the APK's uid (row 10000+ in the uid table).

Two further measured facts close the "setuid helper" idea for good:

- `/data` is mounted `nosuid` `[V]`, so a setuid bit on a binary in
  `/data/local/tmp` is ignored by the kernel;
- `setuid(0)`/`setgid(0)` from uid 2000 fail with `EPERM` `[V]` (probe, §10), and no
  `su` exists `[V]`.

So an APK cannot elevate, cannot join `graphics`, and cannot make a child join it.
"An ordinary APK launching a child" is not a weaker version of the ADB shell — it is
a different privilege domain that the HMI cannot run in.

## 6. Legitimate IPC with a shell-owned helper

If a shell-owned helper were already running (started once via ADB), an icon could
reach it only through an endpoint both sides can see. Options and their real
authentication story:

| Channel | Reachable by | Authentication possible? |
|---|---|---|
| Unix socket in `/data/local/tmp` (mode 0777) | any app, if it knows the path | **Yes, by kernel credentials**: `SO_PEERCRED` returns the peer's pid/uid/gid. The helper accepts only a specific app uid. Measured as working on this kernel `[V]` (§10); cross-uid is the standard semantics `[H]` because only one uid exists to test with here. |
| Same socket without a uid check | any app on the device | none — any installed app could start/stop the HMI. `[P]` unacceptable. |
| Shared secret in a file | both sides read it | **No.** A 0600 file owned by `shell` cannot be read by an app, and a 0644 file can be read by every app. Two different uids cannot share a secret without a system service or a shared signature. |
| TCP on the LAN | any host that can route to the device | needs its own protocol and secret; see §8 (SSH) and §10 (ADB). |

So the icon-plus-helper design is *technically* possible with `SO_PEERCRED`, but it
still requires **(a)** an APK, i.e. the Android SDK, which the project closed in
TASK-020 `[P]`, and **(b)** a helper that is already running — which is exactly the
problem, because nothing on stock Android starts a `shell`-uid process at boot.

## 7. Why "after reboot" is unreachable without a privilege change `[V]`/`[H]`

| Boot-time mechanism | Status on this build |
|---|---|
| init service (`/init.rc` or `/system/etc/init.*.rc`) | `/system` is `ro`, and adding a service needs root `[V]` mount; also `[P]` forbidden |
| `/data/local.prop` | absent `[V]`; init reads it only when `ro.debuggable=1` `[H]` (platform behaviour), and this build has `ro.debuggable=0` `[V]` |
| setuid helper in `/data` | `nosuid` mount `[V]` |
| app `BOOT_COMPLETED` receiver | works, but the child runs as the app uid — see §4 `[V]`/`[H]` |
| persistent property (`persist.adb.tcp.port`, `persist.service.adb.enable`) | writable by root only; shell cannot `[H]` (not attempted; `[P]` forbids changing system state) |
| root / custom firmware | explicitly out of scope (`docs/closed-decisions.md`) `[P]` |
| `/data/property` persistent properties | directory is not readable by `shell` `[V]`; writing needs root `[H]` |

Conclusion: on this stock, non-root image a `shell`-uid process cannot be started at
boot by anything the owner can legitimately install. The honest answer to "ideally
after reboot" is **no** unless the root or SDK decision is reopened.

## 8. Fallback assessment: native SSH server (Dropbear) `[V]`/`[H]`

Tested prerequisites (probe output in §10): `openpty()`/`grantpt()`/`unlockpt()` on
`/dev/ptmx`, `epoll_create`, `pipe`, `socketpair`, `fork`+`waitpid` and
`/dev/urandom` all **work**; `getrandom(2)` returns `ENOSYS` (a build that does not
fall back to `/dev/urandom` breaks); 1 G free on `/data`.

Blockers, in order of severity:

1. **No account database `[V]`.** `/etc/passwd`, `/etc/group` and
   `/system/etc/passwd` do not exist, and `getpwuid(2000)` returns NULL. Dropbear
   resolves the login name with `getpwnam()` and reads `~user/.ssh/authorized_keys`;
   on this image there is no such record, so **key-only login has no user to log in
   as**. This is a blocker of the *account model*, not of crypto or the kernel.
2. **Non-root sshd `[H]`.** Dropbear expects to start as root and `setuid()` to the
   target user; running it as uid 2000 means it cannot switch users, and upstream
   behaviour for that case is not something this report measured. `[P]` Not tested:
   that needs a compiled binary and a listener, which need separate approval.
3. **Host keys `[H]`.** `dropbearkey`/`-r` can keep keys in `/data/local/tmp` (1 G
   free), but anything in a world-readable directory is readable by every app —
   host-key integrity would need a 0700 directory, which only the `shell` uid can
   create and use.
4. **Port 2222 as uid 2000 `[N]`.** Binding above 1024 needs no capability, so it is
   expected to work, but no listener was opened (`[P]`).
5. **Exposure `[P]`.** A LAN-reachable sshd on a device with no host firewall, no
   account database and an old crypto stack widens the attack surface for a feature
   the owner uses a few times a day.
6. **Reboot `[V]`.** Even a working sshd must be started after each boot, which is
   §7 again: no legitimate trigger.

Verdict: Dropbear is not the cheapest path. The measured blocker is the missing
account model, so making SSH work here means **patching or wrapping an sshd** — more
code than a purpose-built control channel.

## 9. Ranked options

| # | Option | Feasible now? | Reboot-safe? | Risk | Notes |
|---|---|---|---|---|---|
| 1 | **Keep the current path**: start with `make start-hmi` over USB ADB, then unplug (TASK-022, owner-validated) | **yes, already shipped** | no | none new | no new software, no new listener; the device keeps working after the cable is out |
| 2 | **Small purpose-built control agent** (new, ~a few hundred lines): `hmi_launch` gains a unix-socket mode in `/data/local/tmp`, `SO_PEERCRED`-checked, so an *app* (later) or a local process can `start/status/stop` | yes, code-wise | no (must be started once per boot) | low, no network | smallest step that removes the USB dependency for *restarts*; no APK needed to test it from the device shell |
| 3 | **Dropbear over Wi-Fi** (port 2222, key-only) | **no** — no passwd, non-root sshd `[H]`, would need patching | no | medium: LAN exposure, old crypto, world-readable key dir | assessed in §8; kernel prerequisites are fine, the account model is missing |
| 4 | **Home-screen icon via APK + already-running helper** | not now — needs the Android SDK (closed in TASK-020) | no | low technical, but adds an SDK toolchain and an installed app | authentication is possible with `SO_PEERCRED`; the icon only works while the helper runs |
| 5 | **ADB over TCP** | not enabled, last resort | no (needs USB once per boot) | **high**: SDK 10 predates ADB authentication entirely; anyone on the LAN with an adb client gets a `shell` uid | `[P]` do not enable; `service.adb.tcp.port` and `persist.adb.tcp.port` are empty `[V]` |
| — | APK launching `mqtt_hmi` directly as the app uid | **ruled out** | — | — | no `graphics`/`input`, `/data` `nosuid`, `/data/local/tmp` not writable (§3, §4) |
| — | Vendor factory/service test apps (`com.sec.android.app.factorytest`, `com.sec.android.app.servicemodeapp`, `com.samsung.InputEventApp`) | **out of bounds** `[P]` | — | would be a privilege bypass | not investigated further, not used |

## 10. Probe and raw evidence

`tests/probes/ssh_precheck/ssh_precheck.c` (static ARM, no listener, no writes):

```
uid=2000 euid=2000 user=?
openpty                      OK   /dev/ptmx works
pty naming/grant             OK   slave=/dev/pts/1 grantpt=0 unlockpt=0
epoll_create                 OK   fd ok
pipe                         OK
socketpair(AF_UNIX)          OK
SO_PEERCRED                  OK   pid=13751 uid=2000 gid=2000
fork + waitpid               OK   child exit=7
/dev/urandom                 OK   32 bytes
getrandom(2)                 INFO ret=-1 errno=38 (Function not implemented)
setuid(0) must fail          OK   ret=-1 errno=1 (Operation not permitted)
setgid(0) must fail          OK   ret=-1 errno=1 (Operation not permitted)
prctl                        INFO PR_GET_DUMPABLE=1
0 hard failure(s)
```

`user=?` is itself a finding: uid 2000 has no passwd entry, which is §8 blocker 1.

Commands used (all read-only):

```bash
adb shell 'id; getprop ro.build.version.sdk; getprop ro.build.type; getprop ro.secure'
adb shell 'cat /proc/mounts'                       # /data nosuid, sdcard noexec
adb shell 'ls -l /dev/graphics /dev/input /dev/ptmx /dev/urandom'
adb shell 'ls -l /data/local; ls -l /data/local/tmp/mqtt_hmi*'
adb shell 'cat /system/etc/permissions/platform.xml'
adb pull /system/etc/permissions/platform.xml ~/.hermes/cache/scratch/
adb pull /init.rc ~/.hermes/cache/scratch/          # which service gets graphics/input
adb shell 'cat /proc/242/status'                    # an app's real uid/gid/groups
adb shell 'cat /proc/self/status'                   # the shell's groups
adb shell 'ls /system/bin/su /system/xbin/su /system/bin/sshd /system/bin/telnetd'
adb shell 'pm list packages; ls /system/app'
adb shell 'ls -l /etc/passwd /etc/group; cat /etc/passwd'
make -C tests/probes && adb push build/probes/ssh_precheck /data/local/tmp/
adb shell /data/local/tmp/ssh_precheck
```

## 11. Smallest next implementation step and approvals needed

Nothing in this task changes the device. The recommendation, smallest first:

1. **Do nothing yet** and keep TASK-022's flow (ADB start, then unplug). It is the
   only option with no new software, no listener and no privilege question.
2. **If the owner wants wireless restarts** — the concrete gap TASK-022 left — the
   smallest useful increment is **option 2 in §9**: a `hmi_launch` subcommand that
   serves `start/status/stop` over a **unix socket** in a `0700` directory under
   `/data/local/tmp`, authenticating callers with `SO_PEERCRED` against an explicit
   uid allow-list. No network listener, no APK, testable from the device shell
   today. **Approvals needed:** creating a local unix socket (not a network
   listener), and permission to test with a second uid (an APK) later.
3. **If the owner wants the home-screen icon**, that requires reopening the
   TASK-020 SDK decision; with the SDK the icon is a small Activity that connects to
   the helper from step 2. Without the helper running, the icon can only report
   "not running" — it can never start the HMI itself.
4. **If the owner wants boot persistence**, the only legitimate routes are root
   (`docs/closed-decisions.md` closes it) or a system-signed app installed into
   `/system`. Both need an explicit decision from the owner before any work.

Do **not** enable ADB over TCP, and do not attempt to use the vendor test apps: the
first removes all authentication, the second is a privilege bypass `[P]`.

## 12. Limitations of this report

1. **Cross-uid `SO_PEERCRED` is `[H]`**, not measured: only uid 2000 was available to
   test with. The mechanism is `[V]`; its cross-uid value is standard Linux
   semantics.
2. **`DIAGNOSTIC`'s protection level is `[H]`** (AOSP defines it as
   signature|system). This report only relies on the stronger measured fact: no
   permission maps to `graphics` at all.
3. **Dropbear was not built or started** `[N]` — that needs a listener and a
   compiled binary, and §8 already shows a blocking account problem, so building it
   first would have been the wrong order.
4. **"An APK cannot run the HMI" is deduced** from the node modes and the app's group
   list, not from an installed test APK. Installing one is out of scope `[P]`.
5. **The 2.3 launcher/shortcut model** is described from platform behaviour,
   `[H]`: the stock TouchWiz launcher was not instrumented.
6. **No timing or battery measurement** was done; a permanent sshd or helper would
   need one before it is left running.
7. Attack-surface statements assume no host firewall on the LAN, which was not
   verified `[N]`.

## 13. Device state after this task

- Nothing was installed, started or enabled; no listener exists.
- One probe binary was pushed to `/data/local/tmp/ssh_precheck` (temporary
  deployment, as allowed). All other files are from earlier tasks.
- The device was not rebooted and no system file was touched.

## 14. Commit

Deliverable commit: `6c4d97a` on `feature/android-launcher-research` (report, probe,
`tests/README.md`, probe Makefile, one cross-link in `docs/standalone-hmi.md`). It is
cited by the follow-up commit that records it, because a commit cannot cite its own
hash.

Closeout: the commit adding this section's status line marks the task closed; the
follow-up commit that records the closeout identifier is the final commit of the
task. No owner hardware validation was required, because the task changed nothing
on the device and its recommendation (option 2) was taken up by TASK-024.
