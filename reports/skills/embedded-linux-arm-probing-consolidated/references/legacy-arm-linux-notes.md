# Legacy ARM Linux — libc, syscalls, toolbox

Depth behind `SKILL.md` §2, §3 and §6. The libc table is generic; anything marked
`[V]` was measured on the Android 2.3.6 / 2.6.35.7 device and should be re-measured
elsewhere.

## C library options for a 2.6.x kernel

| Option | Availability | Kernel support | Static size | Verdict |
|---|---|---|---|---|
| Freestanding (`-nostdlib`, raw `svc`) | any ARM toolchain | full | 1–2 KB | only for syscall probes; no printf/malloc/heap |
| glibc static (`-gcc -static`) | usually already installed | documented min 3.2, **worked on 2.6.35** `[V]` | 550 KB – 1.1 MB | default choice |
| glibc dynamic | useless on Android | needs `ld-linux.so.3`; Android has only `/system/bin/linker` | – | rejected |
| bionic (`/system/lib/libc.so`) | lib present, headers/NDK usually absent | native | ~100 KB dynamic | fallback if NDK headers exist; narrow POSIX coverage |
| musl (built from source) | not installed | documented baseline 2.6.39 | ~50 KB | later size/portability move |
| uClibc-ng (built from source) | not installed | supports 2.6.x explicitly | ~60 KB | classic embedded choice |
| newlib / bare metal | n/a | no Linux syscalls | – | not applicable |

Why static glibc can run below its documented minimum: the kernel requirement is a
*build-time* choice (`--enable-kernel`), and missing newer syscalls degrade to
fallbacks instead of aborting. Verified here for the facilities in the SKILL §2
matrix; **not** a claim that every glibc facility works on every 2.6 kernel.

### Resolver gap — scope it before repeating it

On this image `getaddrinfo()` failed `[V]`: no `/etc/resolv.conf`, no
`/etc/nsswitch.conf`, no NSS modules (only `/etc/hosts`), and a static build cannot
load NSS plugins at all. Numeric `connect()` and `inet_pton()` work. That is a
statement about **one image plus static linking** — not "DNS does not work on
Android". Check `/etc/resolv.conf`, `getprop net.dns1` and whether your binary is
static before writing a blocker.

`dlopen()` is impossible in a static build `[V]` — the loader is not there to run.

### Working DNS path without a resolver file

Numeric `connect()` works, so send the query yourself: build the packet (12-byte
header + QNAME + `00 01 00 01`), `sendto` UDP/53, parse the header (rcode at
`r[3]&0xF`, answer count at `r[6..7]`), skip questions, then follow answer RRs
(`0xC0` pointer or length-prefixed labels, type at +0, rdlength at +8, data after).
Get the resolver address from `/proc/net/route` (gateway = byte-reversed hex) or
`getprop net.dns1`. A malformed 10-byte header gets `rcode=1 FORMERR` from every
server — count the header bytes explicitly.

## Kernel-era syscall gaps (2.6.35) `[V]`

Present: `epoll`, `eventfd`, `timerfd`, `signalfd`, `accept4`, `ppoll`, `utimensat`,
`mmap2`, `futex` basics. Absent: `statx`, `memfd_create`, `clone3`, `SO_REUSEPORT`,
`epoll_pwait2`, classic seccomp filter, io_uring; `splice` exists but is rarely usable
on these drivers.

Practical rule: never gate a design on a syscall that appeared after 2.6.39; fall
back to `read`/`write`/`poll`.

## Android `toolbox` gaps → substitutions `[V]`

| Missing | Use instead |
|---|---|
| `uname` | read `/proc/version` |
| `grep`, `sed`, `awk`, `wc` | a static C probe, or `cat` + filter on the host |
| `head`, `od`, `md5sum`, `pgrep`, `which` | do it on the host after `adb pull` |
| `time`, `pidof` | instrument the program (`clock_gettime` + printed elapsed) |
| `rm -f` | `rm path` — toolbox rejects flags and treats `-f` as a filename |
| `kill -TERM` | `kill -15`; the symbolic form exits 0 without sending anything |
| `screencap` (on 2.3 images) | read `/dev/graphics/fb0` yourself (device file + pull) |
| `dumpsys … \| sed` | pipe through the host, or parse `dumpsys power` raw in C |

`rm` answering **"Read-only file system"** usually means "you passed a flag", not
"the volume is read-only": verify with a plain `rm` before concluding anything about
the mount.

## Display power on vendor Android

```
dumpsys power → mPowerState, mKeylightDelay, mDimDelay, mScreenOffDelay
                mScreenOffTimeoutSetting (NOT the effective timeout)
/sys/class/backlight/<drv>/brightness : 0644, readable, not writable as shell
```

Consequences to state plainly in a report:

- A framebuffer stability test run against a blanked panel proves nothing about
  coexistence: the compositor simply stops painting.
- Waking a blanked panel needs a physical touch or root; `input keyevent 26/82` is not
  a reliable remote wake, and input injection is off-limits anyway `[P]`.
- "Native UI visible / not repainted" is a **human-run** procedure: start the app,
  wake the panel, observe, wait ~10 s, observe again.
