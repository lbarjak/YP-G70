# tests/

Two kinds of test live here: the freestanding probes that established the
platform baseline (TASK-001), and the host-side unit test of the touch decoder
that the application uses (TASK-002).

```
tests/
├── freestanding/        TASK-001 probes, no libc, source untouched
│   ├── hello/           native ARM execution                  (1212 B)
│   ├── draw/            interactive framebuffer drawing        (1724 B)
│   └── mmap_test/       mmap + RGB test                        (1372 B)
├── probes/              capability probes (static glibc, read-only unless noted)
│   ├── glibc_matrix/    libc facility matrix on 2.6.35.7
│   ├── fb_ioctl/        framebuffer geometry, pan, row read-back
│   ├── fb_map/          fb0-fb4 map: memory windows, sysfs, read-only mmap probe
│   ├── fb_dump_half/    dump one 800-row half (double buffering) or row hashes
│   ├── proc_scan/       /proc enumeration via getdents64 (opendir fails here)
│   ├── evdev_caps/      touchscreen capabilities, BTN_TOUCH, EVIOCGRAB
│   ├── net_dns/         raw DNS client (getaddrinfo is unusable here)
│   ├── mqtt_probe/      native MQTT roundtrip (MQTT-C + non-blocking PAL)
│   ├── pid_life/        what survives an `adb shell` exit: plain vs setsid (TASK-022)
│   └── ssh_precheck/    pty/epoll/fork/urandom/peer-credential checks before any sshd (TASK-023)
├── traces/              recorded and synthesized getevent traces (text)
│   ├── cypress_type_a_single_tap.txt          verbatim capture, TASK-003
│   ├── cypress_type_a_button_taps_generated.txt  synthesized, hits PRESS ME
│   ├── hmi_switch_tap_generated.txt           synthesized, taps the HMI switch
│   ├── task022_exit_tap_generated.txt         synthesized, taps EXIT in a detached run
└── host/                runs on the development host, not on the device
    ├── test_evdev_decode.c   decoder: trace replay, queue, BTN_TOUCH paths
    ├── test_hmi_model.c      relay HMI state machine and payload parsing
    ├── test_fbdev_page.c     framebuffer page arithmetic, clipping, row copy
    ├── test_viewport.c       status-bar viewport: mapping, clipping, boundary release
    ├── test_relay_view.c     relay button: state->view mapping and command gating
    ├── test_outputs.c        sixteen outputs: isolation, wired-only routing
    ├── test_config.c         runtime config: parsing, rejections, exact routing
    ├── test_lifecycle.c      sleep/lock state machine: invariants, races
    ├── test_launch_state.c   launcher ownership: pid identity before any signal (TASK-022)
    └── test_ctld.c           MQTT daemon: command allow-list, retained refusal, state text (TASK-024)
```

## Why the freestanding sources are symlinks

`tests/freestanding/*/<name>.c` points at the original at the repository root.
The probe programs must stay unchanged, and duplicating them would allow the
copy under `tests/` to drift from the documented one. The build recipes live in
each subdirectory's `Makefile` and write into `build/freestanding/`, so the
repository tree stays clean.

Reproducibility check (all three must match, see TASK-001 report §3):

```
$ make -C tests/freestanding/hello && make -C tests/freestanding/draw \
      && make -C tests/freestanding/mmap_test
1212 B  md5 159f0768d986f322e4272b6b3c3c0dfd
1724 B  md5 24c3e8c040e1007ea4c5bad559abca71
1372 B  md5 6e775986fb7695782f75d069ce874c7b
```

## Probe notes

- `fb_map`, `fb_ioctl`, `fb_dump_half`, `proc_scan` are strictly read-only
  (`O_RDONLY`, `FBIOGET_*`, `pread`, `PROT_READ`). They exist because the display
  investigation (TASK-004) may not write anything.
- **Binary output must not go through `adb shell`.** `adb shell` merges stderr
  into stdout and can rewrite every `0x0a` to `0x0d 0x0a`, silently shifting the
  pixel stream (a 1 536 000-byte frame arrived as 1 538 594 bytes and looked like
  a corrupted, banded image). Use `fb_dump_half --out /data/local/tmp/x.raw`
  followed by `adb pull`.
- `make -C tests/probes mqtt` builds the MQTT probe; it fetches the pinned
  MQTT-C commit on demand (`scripts/fetch_mqtt_c.sh`) and needs no other
  dependency. See `docs/mqtt.md`.
- The host test needs the repository root as the working directory: it opens
  `tests/traces/...` by relative path (`make test` does this correctly).

## Sleep/lock lifecycle tests

`test_lifecycle.c` covers the state machine that decides whether the HMI may draw,
hold the touchscreen grab and accept commands: start suspended, resume only through
RESUMING and only with fresh feedback, suspend on screen-off *and* on a lock seen
without a screen-off, fall back from RESUMING on a new sleep or lock, never let a
pending command survive a suspension, the documented screen-only fallback when the
keyguard is not observable, idempotency, and an exhaustive sweep of all 144
(phase x screen x lock x observable x fresh x pending) combinations asserting that
nothing is ever permitted outside ACTIVE and that RESUMING cannot be skipped.

## Configuration tests

`test_config.c` covers the runtime configuration: the valid minimal file, exact
topic routing, two enabled outputs routing to two different slots, the shipped
example, and about thirty rejection cases (missing sections and keys, invalid IPv4,
port/freshness range, duplicate sections/keys/topics, disabled-with-topics,
enabled-without-label/cmd/state, cmd==state, wildcard and malformed topics,
out-of-range slots, keys outside a section).

## Multi-output tests

`test_outputs.c` covers the sixteen per-output models: exactly one wired output,
every unwired output refusing link/state/availability/command and counting the
attempt, no cross-talk when Q2 changes, a misrouted state changing neither the
target nor Q2, per-output pending/timeout/link-drop/stale decay, out-of-range
indices refused without being counted as misrouting, and NULL-context safety.

## Relay button tests

`test_relay_view.c` covers the four views (ON green, OFF red, WAIT amber, UNKNOWN
gray - each with its own word), every refusing state with its reason, the TIMEOUT
note, distinct colours and distinct texts, and an exhaustive sweep of 96
combinations asserting that no unconfirmed state is ever displayed as confirmed and
that the gate opens only for a confirmed, fresh, online, idle model. It also
cross-checks the gate against `hmi_model_controls_enabled()`'s rule.

## Viewport tests

`test_viewport.c` covers the 480x800 panel with the top 38 rows reserved: the
inside/outside decision, `panel_y - 38` mapping with clamping, the touch state
machine (press in the strip is dropped, a press dragged out is released at the
boundary, a release is always delivered once a press was), and a sweep asserting
that no flush rectangle can ever name a row above 38 or past row 799.

## Framebuffer page tests

`test_fbdev_page.c` covers the arithmetic that decides *where* a pixel goes:
page selection by `yoffset` (including refusal of half pages and out-of-range
offsets), rectangle clipping, and row copies with explicit strides. It uses the
device's real geometry (480x800 visible, 480x1600 virtual, stride 1920) and runs
on the host, without a framebuffer.

## HMI tests

`make test` runs both host suites. The HMI model test (`apps/hmi/hmi_model.c`)
covers the behavioural rules of the relay screen: disabled-until-fresh, no
inference from commands, pending timeout, staleness, offline availability,
reconnect without replay, and duplicate handling. The device-side runs use
`--replay tests/traces/hmi_switch_tap_generated.txt` (which contains an
`@sleep 6000` gap) so a tap goes through the real LVGL path without a human.

## Host test

```
make test        # builds and runs tests/host/test_evdev_decode.c with the host gcc
```

The touchscreen itself cannot be exercised by an agent: nobody is there to put
a finger on the panel. What *can* be verified exactly is the decoding of the
event stream, which is why the decoder was split out of the driver into
`src/evdev_decode.c` with no LVGL or file-descriptor dependencies. The host test
feeds it synthetic `input_event` records shaped like the ones the cytma340
driver produces and asserts press/release transitions, counters, fallback
behaviour and coordinate clamping.

The verbatim TASK-003 trace is replayed from `tests/traces/` by the host test, so
the exact byte sequence a finger produced on the device is part of the test
suite.

Physical input verification stays a human task; see `docs/visual-test.md`.
