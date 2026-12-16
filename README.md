# YP-G70 — native applications on an obsolete Android multimedia player

**Status: v1.0.0 · experimental · not safety-rated.** This is a research
and engineering record, not a product. Nothing here has been certified, and the
safety-relevant behaviour has been validated by a human on one device, not by a test
suite.

A Samsung Galaxy S WiFi 5.0 (YP-G70) — a 5-inch **Android multimedia player**, not a
phone and not a tablet — with Android 2.3.6 and kernel 2.6.35.7, runs native
statically linked ARM binaries — drawing on the framebuffer, reading the touchscreen,
talking MQTT, with **no root, no kernel change and no bootloader work**. On top of
that it runs an LVGL relay control panel that talks to a real PLC through MQTT and
Node-RED, and refuses to command anything the PLC has not confirmed.

<p align="center">
  <img src="docs/images/yp-g70-hmi.jpg" alt="YP-G70 running the relay HMI: 4x4 output grid, Q2 ON" height="360">
  &nbsp;&nbsp;&nbsp;
  <img src="docs/images/yp-g70.jpg" alt="YP-G70 rear, serial number redacted" height="360">
</p>

<p align="center"><em>The reference unit: the HMI on the panel (status bar still Android's)
and the device itself. Photos: the project owner.</em></p>

## Why

Old Android hardware usually dies of software, not of hardware. This project asks a
narrow question: with the stock firmware untouched, how much of a *native application
platform* can such a device become? The answer turned out to be "enough for a real
control panel", with three limits that are documented rather than worked around —
display ownership, keep-awake, and sleep/lock behaviour all remain the framework's.

## Hardware

| Component | Specification |
|---|---|
| Device | Samsung Galaxy S WiFi 5.0 (YP-G70) multimedia player, international 8 GB, XXKPL |
| SoC / CPU | Samsung S5PC110 Hummingbird, ARM Cortex-A8 @ 1 GHz, ARMv7-A |
| RAM | 512 MB nominal, 385 576 kB reported by the kernel |
| Display | 5-inch 480×800, 32 bpp BGRA, 480×1600 virtual (double buffered), `s3cfb` |
| Touch | Cypress CYTMA340, `/dev/input/event5`, Type A multi-touch |
| Storage | 8 GB eMMC (HSMMC ch0), microSD (ch2) |
| Wireless | BCM4329 Wi-Fi (SDIO, ch3), Bluetooth |
| OS / kernel | Android 2.3.6 / Linux 2.6.35.7 (`armeabi-v7a`, API 10) |
| Framebuffer node | `/dev/graphics/fb0` (there is no `/dev/fb0`) |

## What is actually demonstrated

| Capability | Evidence |
|---|---|
| Static ARM binaries run on the stock kernel, no root | ✅ measured, `reports/TASK-001…003` |
| Framebuffer read/write, geometry, double buffering | ✅ measured, `reports/TASK-004` |
| Touch decoding for a Type A panel that lies about `BTN_TOUCH` | ✅ measured + owner-validated, `reports/TASK-003` |
| LVGL 9.2.2 rendering at a bounded refresh rate | ✅ measured, `reports/TASK-006/007` |
| **480×762 viewport** that leaves the Android status bar intact | ✅ proven by hashing the strip in both framebuffer pages, `reports/TASK-014` |
| MQTT HMI with confirmed-state-only semantics | ✅ owner-validated against the real PLC, `reports/TASK-015/017` |
| **One** output (Q2) wired end-to-end; 15 slots present but disabled | ✅ `reports/TASK-016` |
| Runtime configuration that fails closed | ✅ device-verified refusals, `reports/TASK-017` |
| Sleep/lock lifecycle | ⚠️ opt-in; the resume path is owner-validated, automatic idle sleep and repeated cycles are **not** `reports/TASK-018` |

The panel, the keyguard and the physical relay are confirmed by a human. Everything
else is measured from the host by reading the framebuffer back and by unit tests.

## Architecture

```mermaid
graph LR
  subgraph device["YP-G70 · Android 2.3.6"]
    HMI["mqtt_hmi<br/>LVGL 480×762"]
    FB["/dev/graphics/fb0"]
    EV["/dev/input/event5"]
    COMP["Android compositor<br/>(status bar, keyguard)"]
    HMI --> FB
    EV --> HMI
    COMP -. "owns the panel,<br/>repaints its own regions" .-> FB
  end

  subgraph net["Local network"]
    BROKER["MQTT broker<br/>192.168.1.118:1883"]
    NR["Node-RED<br/>routing + logic"]
    PLC["Siemens LOGO!<br/>Q2 relay (unloaded)"]
  end

  HMI -- "set: true / false" --> BROKER
  BROKER --> NR
  NR -- "coil command" --> PLC
  PLC -- "logical output state<br/>(Q2 bit, not a contact sensor)" --> NR
  NR -- "state: ON / OFF + availability" --> BROKER
  BROKER -- "confirmed feedback" --> HMI

  classDef dev fill:#0f2b3d,stroke:#4fc3f7,stroke-width:2px,color:#e6f5ff
  classDef net fill:#1f2a13,stroke:#9ccc65,stroke-width:2px,color:#f1f8e9
  classDef plc fill:#3a1f13,stroke:#ffb74d,stroke-width:2px,color:#fff3e0
  class HMI,FB,EV,COMP dev
  class BROKER,NR net
  class PLC plc
```

The HMI commands **only** through the broker, and displays **only** what comes back
as a state message. There is no optimistic path: a tap turns the button to `WAIT`
until the PLC reports back.

**What that feedback actually is.** The `state` payload is the PLC's *logical output*
bit for Q2 as Node-RED reads it — what the program thinks it has set. It is **not** a
physical contact sensor: a welded contact, a blown fuse or a missing supply would all
still read `ON`. The optional `availability` topic says whether the bridge/relay node
is online, **not** whether the installation is powered, healthy or safe. Nothing in
this project senses the load side.

## Software layers

```mermaid
graph TD
  APP["apps/hmi<br/>main.c · grid · click gating"]
  VIEW["relay_view · relay_button<br/>state → colour + word"]
  MODEL["hmi_model · hmi_outputs<br/>per-output confirmed state"]
  LIFE["hmi_lifecycle · screen_state<br/>sleep / keyguard"]
  NET["hmi_net<br/>worker thread, MQTT-C"]
  CFG["hmi_config<br/>validated runtime wiring"]
  LVGL["LVGL 9.2.2 (pinned)"]
  FBDEV["fbdev_port · viewport<br/>shadow buffer, 5 Hz"]
  EVDEV["evdev_port · evdev_decode<br/>Type A decoding, EVIOCGRAB"]
  KERN["kernel: s3cfb · evdev"]

  CFG --> APP
  APP --> VIEW
  APP --> MODEL
  APP --> NET
  APP --> LIFE
  VIEW --> LVGL
  MODEL --> VIEW
  LVGL --> FBDEV
  EVDEV --> APP
  FBDEV --> KERN
  EVDEV --> KERN

  classDef app fill:#202a44,stroke:#7986cb,stroke-width:2px,color:#e8eaf6
  classDef lv fill:#1b3a2f,stroke:#4db6ac,stroke-width:2px,color:#e0f2f1
  classDef os fill:#2e1f2e,stroke:#ba68c8,stroke-width:2px,color:#f3e5f5
  class APP,VIEW,MODEL,LIFE,NET,CFG app
  class LVGL,FBDEV,EVDEV lv
  class KERN os
```

## Sleep / lock lifecycle (opt-in, `--lifecycle`)

```mermaid
stateDiagram-v2
  [*] --> SUSPENDED
  SUSPENDED --> RESUMING : screen on AND keyguard gone
  RESUMING --> ACTIVE : fresh confirmed state
  RESUMING --> SUSPENDED : screen off / locked / unknown
  ACTIVE --> SUSPENDED : screen off (≤0.5 s) or locked (≤1 s)

  note right of SUSPENDED
    no drawing, EVIOCGRAB released,
    queued input dropped, pending
    command cancelled, states invalidated
  end note
  note right of ACTIVE
    drawing, grab held, commands
    allowed - only with confirmed,
    fresh feedback
  end note
```

Why it exists: while the app holds `EVIOCGRAB` the keyguard cannot receive the touch
it needs. Releasing the grab on sleep/lock is what keeps the device usable. Its
**trigger** transitions are not yet verified (§Limitations).

## Development workflow

```mermaid
graph LR
  OWNER["Owner<br/>direction · hardware validation"]
  GPT["ChatGPT<br/>architecture · review"]
  HERMES["Hermes Agent<br/>implementation · tests · docs"]
  GH["GitHub<br/>feature branch per task"]
  REPO["reports/TASK-NNN_*.md<br/>evidence, labels, commit id"]

  OWNER -- "task spec<br/>tasks/TASK-NNN.md" --> GPT
  GPT -- "clarified spec" --> HERMES
  HERMES -- "branch + report + tests" --> GH
  GH -- "push, no merge" --> GPT
  GPT -- "review, next task" --> OWNER
  HERMES --> REPO
  OWNER -. "physical tests:<br/>tap, sleep, wake, unlock" .-> HERMES

  classDef human fill:#3e2723,stroke:#ff8a65,stroke-width:2px,color:#fbe9e7
  classDef ai fill:#1a237e,stroke:#7986cb,stroke-width:2px,color:#e8eaf6
  classDef gh fill:#212121,stroke:#b0bec5,stroke-width:2px,color:#eceff1
  class OWNER human
  class GPT,HERMES ai
  class GH,REPO gh
```

Every task ends in a report with a labelled test matrix — **VERIFIED** (measured),
**HUMAN VALIDATION REQUIRED** (only a person can see it), **FAILED**, **NOT TESTED** —
and a commit id. Branches are pushed and never merged without the owner's decision.

## Photos

Both photographs above were taken by the owner on this unit. The front one is the HMI
mid-session: the Android status bar is still the framework's, `Q2` reads **ON** from
real PLC feedback, and the other fifteen outputs are `UNKNOWN` because they have no
contract. The rear one shows the device as it is.

They are committed at 800 px height with **EXIF and GPS stripped**, and the serial
number on the rear label is covered by a solid fill (not a blur, nothing recoverable)
before publication.

## Prerequisites

- Linux host with `make`, `git`, `python3`
- ARM cross toolchain: `arm-linux-gnueabi-gcc` (tested with 15.2.0)
- `adb` with the device authorised
- Network access on first build (LVGL and MQTT-C are fetched at pinned commits)
- An MQTT broker reachable from the device, and something that speaks to the relay

## Build

```bash
git clone https://github.com/lbarjak/YP-G70.git && cd YP-G70
make build          # fetches LVGL v9.2.2 @7f07a12 and MQTT-C, builds static ARM
make hmi            # the relay HMI (static ARM)
make launcher       # hmi_launch: start/status/stop without a live ADB shell (TASK-022)
make sim            # host-side relay simulator (no hardware needed)
make stab           # display harness used for the measurements
make test           # 487 host checks, no device required
```

Dependencies are pinned by commit in `scripts/fetch_lvgl.sh` and
`scripts/fetch_mqtt_c.sh`; the build fetches them on demand.

## Deploy

```bash
adb shell rm /data/local/tmp/mqtt_hmi     # toolbox rm has no -f
adb push build/mqtt_hmi /data/local/tmp/mqtt_hmi   # must print "1 file pushed"
adb shell chmod 755 /data/local/tmp/mqtt_hmi
adb shell ls -l /data/local/tmp/mqtt_hmi           # size must match the local file
```

`adb push` **skips a file whose size and mtime match** the remote copy — static
binaries often come out the same size twice, so a stale build can look current.
`make deploy-hmi` performs exactly this sequence.

Everything is installed under `/data/local/tmp/`. Nothing touches the system
partition, the bootloader or the kernel.

## Configure

The HMI has **no built-in wiring**: broker, port, which outputs exist, their labels
and their exact topics come from a validated file. A missing or invalid file stops the
program (exit 7) before it opens the panel or a socket.

```bash
adb push config/hmi.conf.example /data/local/tmp/hmi.conf
```

```ini
[global]
broker    = 192.168.1.118
port      = 1883
session   = demo
freshness = 30

[output 2]
label  = Q2
enable = yes
cmd    = ypg70/test/hmi/demo/set
state  = ypg70/test/hmi/demo/state
avail  = ypg70/test/hmi/demo/availability

[output 1]
label  = Q1
enable = no
```

Full grammar, rejection list and rationale: `docs/hmi-config.md`.

## Run and stop

```bash
# bounded run, 5 minutes
adb shell /data/local/tmp/mqtt_hmi --config /data/local/tmp/hmi.conf --seconds 300

# same, with the opt-in sleep/lock lifecycle
adb shell /data/local/tmp/mqtt_hmi --config /data/local/tmp/hmi.conf --lifecycle --seconds 300

# stop from the host at any time
make stop-hmi
```

On the panel: `EXIT` shuts down cleanly. The 4×4 grid shows sixteen outputs; **only
Q2 is wired**, the other fifteen are `UNKNOWN` and refuse taps by design.

### Running without the ADB session (TASK-022)

`make run-hmi` ties the HMI to the shell you started it in: close that shell and
the app dies with it. `hmi_launch` starts the same binary **detached**, so Wi-Fi
operation does not depend on a live USB session:

```bash
make start-hmi                 # setsid + redirected stdout, confirms the startup
make status-hmi                # RUNNING pid=… uptime=… / STOPPED / STALE
make log-hmi                   # the detached run's log
make stop-hmi                  # SIGTERM, identity-checked before any kill
```

A second instance is refused through a kernel `flock` held by the HMI itself; a
stale pid record can never become a signal for an unrelated process.

Owner-validated on 2026-12-16: after a **physical USB unplug** the HMI kept
running and kept controlling the PLC's Q2 relay, and the final confirmed state on
the panel was correct. Design, state files, exit codes and the remaining owner
checks: `docs/standalone-hmi.md`.

### Starting and stopping it over Wi-Fi (TASK-024)

`hmi_ctld` is a small daemon that listens on MQTT and runs nothing but
`hmi_launch start|stop|status`:

```bash
make ctld && make start-ctld     # daemon: detached, one per device
mosquitto_pub -h 192.168.1.118 -t 'ypg70/hmi/set' -m 'start'
mosquitto_sub -h 192.168.1.118 -t 'ypg70/hmi/state' -v    # state=running pid=…
```

Commands are the three exact payloads `start`/`stop`/`status`; everything else is
refused, retained commands are refused and cleared, the state is confirmed by the
launcher (never optimistic), and the daemon opens no listening port. **The broker
has no authentication: anyone who can reach it can start or stop the HMI** — see
`docs/mqtt-control-daemon.md` before using it beyond the bench.

Owner-validated on 2026-12-16: the HMI started from MQTT with the **USB cable out**,
the PLC's Q2 relay could then be switched from the panel, and MQTT `stop` plus a
second `start` worked — all wireless. One USB `make start-ctld` per boot is the
accepted limitation; behaviour during a Wi-Fi/broker outage remains unverified.

### The simulator

`build/mqtt_relay_sim` is a host-side stand-in for the relay. It needs a **reachable
MQTT broker** (it does not run one) and it must be used with **its own isolated,
non-actuator session**:

```bash
# isolated session, host-side fake relay - nothing on the plant can hear this
./build/mqtt_relay_sim --session selftest --state OFF --heartbeat 2
adb shell /data/local/tmp/mqtt_hmi --config /data/local/tmp/hmi.selftest.conf --seconds 120
```

**Never point the simulator at the demo session while the real Q2 is wired.** The demo
topics are routed to the live, unloaded Q2 command node; a simulated `state` published
there would look like real feedback, and the operator would be reading fiction. The
simulator is for the decoder, the UI and the network path — not for the plant.

## Known limitations

These are measured or observed limits, not guesses:

1. **Only one output has been tested end-to-end.** Sixteen slots exist and the
   per-output isolation is unit-tested, but exactly one (Q2) has ever talked to real
   hardware.
2. **The display is not ours.** Measured on this unit: Android's compositor keeps the
   panel and repaints over a native app, so the app is a co-tenant. That is the extent
   of the evidence — display ownership was never obtained from user space here, and
   whether root would change it was never tested (the device was never rooted). Treat
   "needs kernel work" as the working assumption, not as a measured result.
3. **Keep-awake needs a companion activity** holding `SCREEN_BRIGHT_WAKE_LOCK`. That
   APK was designed and never built (it needs the Android SDK, which this project
   deliberately avoids). The panel can still time out.
4. **Sleep/lock lifecycle is opt-in and partly unverified.** The resume path is
   owner-validated after a manual sleep; automatic idle sleep, keyguard-locked
   suspension and repeated cycles are not. Detection is polled: up to 0.5 s for
   screen-off, up to 1 s for the keyguard, and each keyguard poll blocks the UI for
   ~90 ms.
5. **A change-only relay can leave the HMI waiting.** After a resume the buttons stay
   `UNKNOWN` until the relay publishes a *new* state; a relay that only publishes on
   change will leave the panel inert until something changes.
6. **Partial restoration on exit is expected.** Android repaints only what it marks
   dirty; pressing Home forces a full repaint. The app deliberately does not restore a
   framebuffer snapshot.
7. **Not safety-rated.** This is a prototype. It must not be used to control anything
   where a wrong or missing command causes harm; the PLC contact is left unloaded and
   physical switching is done by the owner.

## Closed decisions

Boot research, the keep-awake companion APK, display ownership, root and the
sixteen-output question are **closed**, with the evidence and the conditions that would
reopen each: `docs/closed-decisions.md`.

## Boot research (closed)

Native Linux boot without flashing was investigated and closed. What is **verified**:
`kexec_load` is the `sys_ni_syscall` stub on this kernel (`CONFIG_KEXEC` off), the SD
card is the boot ROM's fallback channel rather than its first choice, and USB boot is
documented by the vendor as debug/reprogramming only. What is **inference from primary
documents**: the resistor-strapped `OM` boot source and the secure-boot chain — no
bootloader binary was ever obtained for this variant, so no SBL behaviour was measured
directly. Reasoning and evidence: `docs/boot-research-conclusion.md`.

## Root, variants and recovery

Rooting is neither assumed nor attempted. The device runs the official XXKPL 2.3.6
build, and the exploit route used by the public tooling is **statically closed** on it
(verified by disassembling the shipped libraries, not by running an exploit). Details,
variant warnings
(`G70ZCKPA` is **not** a substitute for `G70XXKPL/SER`) and the approval-gated
recovery plan are in `docs/root-and-recovery.md`.

## Repository map

| Path | Content |
|---|---|
| `apps/hmi/` | relay HMI: models, config, network, LVGL layer |
| `src/` | smoke application, framebuffer port, evdev port, decoder, viewport |
| `config/` | `lv_conf.h`, `hmi.conf.example` |
| `tools/` | framebuffer read-back, raw→PNG, relay simulator, host preview |
| `tests/` | host unit tests, traces, device probes |
| `docs/` | hardware, display, touch, HMI, config, sleep, build notes |
| `reports/` | one report per task, with evidence labels and commit ids |
| `tasks/` | the task specifications this project was built from |

## Licensing

The project is **MIT** — see [`LICENSE`](LICENSE), copyright 2026 Barják László, the
project owner. Third-party components keep their **own** licences; the MIT text in
`LICENSE` does not relicense any of them:

| Component | Licence | How it is used |
|---|---|---|
| LVGL 9.2.2 (pinned `7f07a12`) | MIT | linked into the static binaries |
| MQTT-C (pinned) | MIT | linked into the HMI |
| Montserrat font subsets | SIL OFL 1.1 | compiled into LVGL builds |
| Linux kernel headers | GPL-2.0 with syscall exception | compile-time only, nothing linked |

Details and obligations: `docs/THIRD_PARTY.md`.

## Credits

- Samsung S5PC110 boot documentation and the `OSLL/boots` artefacts for the boot
  research.
- The LVGL and MQTT-C projects, both MIT.
- The project owner, who designed the tasks, ran every physical test, and kept the
  scope honest.
- Built with **Hermes Agent** (implementation, tests, documentation) under
  **ChatGPT** supervision, in a three-party workflow where the human is the only one
  allowed to touch the hardware.
