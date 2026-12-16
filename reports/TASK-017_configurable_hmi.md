# TASK-017 B – Configuration-Driven HMI

- **Task ID:** TASK-017, part B (part A: `reports/TASK-017_skill_review.md`)
- **Role:** Hermes Agent (implementation, testing, documentation)
- **Date:** 2026-12-16 (CET)
- **Device:** Samsung YP-G70, `GINGERBREAD.XXKPL`, 480×800 panel, 480×762 viewport
- **Repository:** https://github.com/lbarjak/YP-G70
- **Branch:** `feature/configurable-hmi` (from `feature/multi-relay-hmi`, **not merged**)
- **Report commit:** `6a18974` (the commit that introduced these reports;
  the follow-up commit only replaces this placeholder with the identifier)

## 1. Owner validation recorded (TASK-016)

The grid works with the real Q2 relay — recorded in
`reports/TASK-016_multi_relay_hmi.md` §6 and confirmed again here in §6. The
standing limits were applied throughout: only the **unloaded** Q2 may be switched,
only by the owner; no automated real switching, no commands to any other output, no
PLC or Node-RED change, and every simulator stopped before the real read-only run.

## 2. What changed

Hard-coded wiring is gone. Broker, port, output set, labels and topics now come
from a validated text file:

```
apps/hmi/hmi_config.{c,h}    new: parser, validation, exact-topic routing
apps/hmi/hmi_outputs.{c,h}   wired flags and labels from the config, not a table
apps/hmi/hmi_net.{c,h}       subscribes only configured topics; routes by exact
                             match; publishes to the configured cmd topic
apps/hmi/main.c              --config is required, failure exits 7 before any
                             device or socket work; UI built from the config
config/hmi.conf.example      shipped example: Q2 on the existing demo contract,
                             the other fifteen disabled with no topics
docs/hmi-config.md           format, rejection list, deployment, rationale
```

### Separation of concerns

| Concern | Module | Knows nothing about |
|---|---|---|
| What the file may say | `hmi_config.c` | sockets, LVGL, models |
| Which output may change | `hmi_outputs.c` | parsing, topics |
| Topic ↔ output mapping | `hmi_config_route()` | models, UI |
| Painting | `relay_view.c` / `relay_button.c` | config, network |

The parser produces one immutable struct that everything else reads; nothing
re-derives a topic from a session name any more.

### Fail-closed behaviour

Validation runs **before** the framebuffer is opened, before the socket, before any
thread starts. Any of the following stops the program with exit code 7 and a
line-numbered reason on stderr: missing/empty/oversized file; unknown section or
key; key outside a section; duplicate section, duplicate key, duplicate topic in any
role; missing `[global]` or any of its four keys; non-strict IPv4; port or freshness
out of range; slot outside 1–16; output section without explicit `enable`; enabled
output without `label`/`cmd`/`state`; disabled output with any topic; `cmd` equal to
`state`; any topic with `+`, `#`, spaces, non-ASCII, leading/trailing `/` or `//`.

There is **no fallback that enables an output**, and `--host` / `--port` /
`--session` were removed: a session name can no longer silently imply topics.

A file where every output is disabled is valid and does nothing — the fail-closed
default rather than an error.

## 3. Host tests — VERIFIED

```
PASSED (32)   evdev decoder
PASSED (65)   HMI state model
PASSED (29)   framebuffer page arithmetic
PASSED (41)   viewport
PASSED (41)   relay view model
PASSED (61)   sixteen-output isolation   (now driven by a parsed config)
PASSED (72)   runtime configuration      (new)
```

**341 checks, 0 failures.** The new suite covers the valid minimal file, exact
routing (state/avail route, cmd does not, prefixes do not match), two simultaneous
outputs routing to different slots, the shipped example, and ~30 rejection cases.

### Two real defects the tests found

1. **`#` inside a value was treated as a comment start.** The invalid topic
   `a/b#` was silently truncated to `a/b` and accepted — a textbook fail-open in a
   validator. Comments are now recognised only at line start or after whitespace.
2. **An enabled output inherited a generated `Q<n>` label**, so a missing `label`
   passed the "enabled needs a label" check. Labels are now required to be explicit
   for enabled outputs; disabled slots keep the generated name so the grid stays
   readable.

Both were caught by tests written before the code they exercised was trusted, and
both are the kind of bug that would have shipped as "works fine".

## 4. Device evidence — VERIFIED (read-only)

Deployed to `/data/local/tmp/mqtt_hmi` with `/data/local/tmp/hmi.conf`
(the shipped example, byte for byte).

**4.1 Fail closed, twice**

```
$ mqtt_hmi --config /data/local/tmp/missing.conf
hmi: config error: cannot open /data/local/tmp/missing.conf
hmi: refusing to start without a valid configuration (/data/local/tmp/missing.conf)
EXIT=7

$ mqtt_hmi --config /data/local/tmp/bad.conf      # state = ypg70/test/hmi/+/state
hmi: config error: line 11: invalid topic (no wildcards, no spaces, no leading/trailing /)
hmi: refusing to start without a valid configuration (/data/local/tmp/bad.conf)
EXIT=7
```

Neither case opened a socket: the refusal happens before the network worker exists.

**4.2 Read-only run against the real relay**

```
hmi: config=/data/local/tmp/hmi.conf broker=192.168.1.118:1883 freshness=30s enabled_outputs=1
hmi: output Q2 cmd=ypg70/test/hmi/demo/set state=ypg70/test/hmi/demo/state avail=...availability
hmi: output Q2 link=ONLINE state=ON
hmi: stopping, tx=0 timeouts=0 refused_routing=0 enabled=1
```

`tx=0` again: nothing was published. The captured frame shows the status bar intact,
the title `Relay outputs - 1 wired`, the link line
`ONLINE 192.168.1.118:1883 1/16 wired`, **Q2 green `ON`** with fifteen gray
`UNKNOWN` cells, hint `1 output ready - tap to switch`, `EXIT`, and footer
`demo rx 1 tx 0 to 0 refused 0`.

**4.3 A deployment trap worth recording**

The first attempt appeared to work but the panel still showed the previous build's
strings. Cause: `adb push` **skips a file whose size and mtime match** the remote
one, and every build of this HMI happens to be exactly 1 119 372 bytes — so the
duplicate-size push was silently skipped and the device ran a stale binary that
still accepted `--config` (the flag existed one build earlier).

Fix and rule: remove the device copy before pushing (plain `rm`, **not** `rm -f` —
the toolbox rejects the flag and treats `-f` as a filename), or verify on the
device. `make deploy-hmi` now does exactly this.

```bash
adb shell rm /data/local/tmp/mqtt_hmi    # toolbox rm has no -f; plain rm works
adb push build/mqtt_hmi /data/local/tmp/mqtt_hmi   # must print "1 file pushed"
adb shell ls -l /data/local/tmp/mqtt_hmi           # size must match the local file
```

This is exactly the class of mistake that produces a confident, wrong verification
report, so it is written down rather than quietly fixed.

## 5. NOT TESTED / owner's part

| Item | Status |
|---|---|
| Owner's physical tap on Q2 with the real PLC | **OWNER ACTION REQUIRED** (no automated switching) |
| Any second output against real topics | **not permitted in this task**; not attempted |
| Multi-output config against a real broker | not tested; only host tests with synthetic topics |
| Wake behaviour | **HUMAN VALIDATION REQUIRED**, unchanged since TASK-014 |

## 6. Owner test commands

```bash
cd ~/YP-G70
make hmi

# deploy: remove first, because adb skips same-size pushes
adb shell rm /data/local/tmp/mqtt_hmi      # no -f on this toolbox
adb push build/mqtt_hmi /data/local/tmp/mqtt_hmi
adb shell chmod 755 /data/local/tmp/mqtt_hmi

# configuration (edit the broker/port if the installation differs)
adb push config/hmi.conf.example /data/local/tmp/hmi.conf

# run, bounded
adb shell /data/local/tmp/mqtt_hmi --config /data/local/tmp/hmi.conf --seconds 300

# emergency stop from the host
make stop-hmi
```

Expected: the title says how many outputs are wired; Q2 shows the relay's real state
as soon as it publishes; the other fifteen stay `UNKNOWN` and cannot be tapped
(`tap on Qx refused (not permitted)`); footer `tx` grows only on an accepted tap and
`refused` stays 0. A wrong or missing config prints the reason and exits 7 without
touching the panel or the network.

## 7. Limitations

- The validation matrix is enforced by one parser with 72 host checks; topics are
  ASCII-only and ≤127 bytes, which is right for these brokers but is a policy, not a
  protocol limit.
- `freshness` **is** wired through: `hmi_model_set_stale()` carries it into each
  output's model, and a host check asserts the value arrives (30 s in the fixture).
  The compiled-in 30 s remains the default for callers with no config.
- Only one broker link exists; sixteen outputs share it. A per-output broker would
  need a worker per broker and is out of scope.
- The shipped example carries this installation's broker address, as the previous
  code did.

## 8. Conclusions

1. Wiring is data: a validated file decides what exists, what it is called, which
   topics it uses and where its commands go — and a bad file stops the program
   before it can touch hardware or the network.
2. Fail-closed is demonstrated twice on the device, with the exact error text and
   exit code, not just asserted.
3. Isolation survived the refactor: per-output models, exact-topic routing, no
   wildcard subscriptions, and `refused_routing` still counts any attempt to move an
   unwired output.
4. The tests earned their keep by catching two genuine fail-open bugs in the parser
   before the panel ever saw them.
5. The device verification also produced one honest negative: `adb push` silently
   skipped a same-size binary, which briefly made a stale build look current — now
   documented with the workaround.

---

*Prepared by Hermes Agent. No automated real switching, no command published in any
device run (`tx=0`), no simulator during the real run, no PLC or Node-RED change, no
second output pointed at a real topic, no root, no Android SDK, no power-setting
change, no reboot.*
