# Legacy ARM Linux targets — compatibility notes

Depth behind `SKILL.md` §2, §3, §7. Facts below were measured on an Android
2.3.6 device with a vendor 2.6.35.7 kernel (Cortex-A8, 512 MB), and hold for
similar vendor-kernel devices; re-measure anything you rely on.

## C library options for a 2.6.x kernel

| Option | Availability | Kernel support | Static size | Verdict |
|---|---|---|---|---|
| Freestanding (`-nostdlib`, raw `svc`) | any ARM toolchain | full | 1–2 KB | only for syscall probes; no printf/malloc/heap |
| glibc static (`*‑gcc -static`) | usually already installed | official min 3.2, **works on 2.6.35 in practice** | 550 KB – 1.1 MB | default choice; measured good |
| glibc dynamic | useless on Android | needs `ld-linux.so.3`; Android has only `/system/bin/linker` | – | rejected |
| bionic (`/system/lib/libc.so`) | lib present, headers/NDK usually absent | native | ~100 KB dynamic | fallback if NDK headers exist; narrow POSIX coverage |
| musl (built from source) | not installed | documented baseline 2.6.39 | ~50 KB | later size/portability move |
| uClibc-ng (built from source) | not installed | supports 2.6.x explicitly | ~60 KB | classic embedded choice |
| newlib / bare metal | n/a | no Linux syscalls | – | not applicable |

Facts that matter when using static glibc on an ancient kernel:

- The version requirement is a *build* assumption (`--enable-kernel`); missing
  newer syscalls (`rseq`, newer futex ops, `epoll_pwait2`, `statx`) degrade
  instead of aborting, which is why the binary runs.
- `getaddrinfo()` is unusable: no `/etc/resolv.conf`, no `/etc/nsswitch.conf`,
  no NSS modules on the image (usually only `/etc/hosts` exists).
- `dlopen()` does not exist in a static binary — no plugins, ever.
- Static linking also warns at link time that `getaddrinfo` needs the shared
  objects of the same glibc version at runtime; that warning is the same hole.

### Working DNS path without a resolver file

Numeric `connect()` works, so send the query yourself: build the packet
(12-byte header + QNAME + `00 01 00 01`), `sendto` UDP/53, parse the header
(rcode at `r[3]&0xF`, answer count at `r[6..7]`), skip questions, then follow
answer RRs (`0xC0` pointer or length-prefixed labels, type at +0, rdlength at
+8, data after). Get the resolver address from `/proc/net/route` (gateway =
byte-reversed hex) or `getprop net.dns1`. A malformed 10-byte header gets
`rcode=1 FORMERR` from every server — count the header bytes explicitly.

## Kernel-era syscall gaps (2.6.35)

Present: `epoll`, `eventfd`, `timerfd`, `signalfd`, `accept4`, `ppoll`,
`utimensat`, `mmap2`, `futex` basics. Absent: `statx`, `memfd_create`,
`clone3`, `SO_REUSEPORT`, `epoll_pwait2`, classic seccomp filter, io_uring,
`splice` is present but rarely usable on these drivers.

Practical rule: never gate a design on a syscall that appeared after 2.6.39;
fall back to `read`/`write`/`poll`.

## Android `toolbox` gaps → substitutions

| Missing | Use instead |
|---|---|
| `uname` | read `/proc/version` |
| `grep`, `sed`, `awk` | a static C probe, or `cat` + read on the host |
| `head` | `cat` with `2>/dev/null`, or trim host-side |
| `time`, `pidof` | instrument the program (`clock_gettime` + a printed elapsed) |
| `rm -f` | `rm path` — toolbox rejects flags and treats `-f` as a filename |
| `screencap` (on 2.3 images) | read `/dev/graphics/fb0` yourself |
| `dumpsys … \| sed` | pipe through the host, or use `dumpsys power` raw |

Also note: `/data` is often mounted so that `rm` on a system path fails with
"Read-only file system" — that message can mean "you passed a flag", not
"volume is read-only".

## Display power on vendor Android

```
dumpsys power → mPowerState=0 (screen off), mKeylightDelay, mDimDelay,
                mScreenOffDelay  (screen-off timer, typically seconds)
/sys/class/backlight/<drv>/brightness : system:system 0644 → shell cannot write
```

Consequences to state plainly in a report:

- A framebuffer stability test run against a blanked panel proves nothing about
  coexistence with the vendor UI; SurfaceFlinger simply stops compositing.
- Waking the panel needs a physical touch or root; `input keyevent` is not a
  reliable remote wake.
- Validate "native UI visible / not repainted" with a human-run procedure:
  start the app, wake the panel, observe, wait ~10 s, observe again.
