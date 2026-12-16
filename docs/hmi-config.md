# HMI runtime configuration

Since TASK-017 the relay HMI has **no built-in wiring**. Broker, port, which of the
16 outputs exist, their labels and their exact MQTT topics all come from a text
file that is parsed and validated **before** the framebuffer is opened, before the
socket, before any thread starts. A missing or invalid file stops the program with
exit code 7 and a reason on stderr.

```bash
# adb skips a push whose size matches the remote file; plain rm (no -f) forces it
adb shell rm /data/local/tmp/mqtt_hmi
adb push config/hmi.conf.example /data/local/tmp/hmi.conf
adb shell /data/local/tmp/mqtt_hmi --config /data/local/tmp/hmi.conf --seconds 300
```

## Format

INI-style, one `key = value` per line, `#` or `;` starts a comment (only at the
start of a line or after whitespace, so a topic may contain `#` and be rejected as
invalid rather than silently truncated).

```ini
[global]
broker    = 192.168.1.118      # dotted IPv4 only
port      = 1883
session   = demo               # diagnostics; topics are explicit
freshness = 30                 # seconds before a state is stale

[output 2]                     # slots 1..16
label   = Q2
enable  = yes
cmd     = ypg70/test/hmi/demo/set
state   = ypg70/test/hmi/demo/state
avail   = ypg70/test/hmi/demo/availability   # optional

[output 1]
label  = Q1
enable = no                    # a disabled output must have no topics
```

### Keys

| Section | Key | Rule |
|---|---|---|
| `[global]` | `broker` | strict dotted quad, 4 octets 0–255, no hostnames, no leading zeros |
| | `port` | 1–65535 |
| | `session` | 1–63 chars, letters/digits/`-`/`_` only |
| | `freshness` | 1–3600 seconds |
| `[output N]` | `label` | 1–15 printable ASCII; **required when enabled** |
| | `enable` | `yes`/`no`/`true`/`false`/`1`/`0`; required in every output section |
| | `cmd` | topic the HMI publishes `true`/`false` to; required when enabled |
| | `state` | topic the HMI subscribes to for the relay's own state; required when enabled |
| | `avail` | optional availability topic |

## What is rejected (fail closed)

Everything below is a hard error — the program does not start:

- missing file, empty file, file larger than 16 KB, unknown section, unknown key,
  key outside a section, line without `=`;
- missing `[global]`, or any of `broker` / `port` / `session` / `freshness`;
- duplicate `[global]`, duplicate `[output N]`, duplicate key in any section;
- broker that is not a strict IPv4 literal; port or freshness out of range;
- slot outside 1–16, or a non-numeric slot;
- an output section without an explicit `enable`;
- **enabled** without `label`, `cmd` or `state`;
- **disabled** with any topic (a half-finished edit is not guessed);
- `cmd` equal to `state` within one output;
- any topic containing `+` or `#`, starting or ending with `/`, containing `//`,
  a space, or non-ASCII — the HMI subscribes to exact topics only, so a wildcard
  could never be routed and is refused rather than half-honoured;
- the same topic used twice, in any role, across any outputs (ambiguous routing).

A file where every output is disabled is **valid**: it starts, shows sixteen
UNKNOWN buttons, subscribes to nothing and can command nothing. That is the
fail-closed default, not an error.

## What it does at runtime

- The HMI subscribes to the `state` topic of every enabled output, and to `avail`
  where one is given. Nothing else — no wildcard subscriptions.
- An inbound message is routed by **exact topic match** to one output and one kind
  (`state` or `avail`). An unconfigured topic produces `unexpected topic` in the
  log and changes nothing.
- A command is published to that output's `cmd` topic as `true` / `false`, QoS 1,
  never retained. An output with no `cmd` cannot be commanded at all.
- Per-output isolation, pending/WAIT, the 3 s timeout, stale decay and
  "no optimistic state" are unchanged from TASK-015/016.
- After a reconnect the subscriptions are re-established and the command queue is
  cleared: nothing is replayed.

## This file is configuration, not authorisation

Writing a topic here says *where a message would go*. It does not say the operator
may use it. During TASK-017 only the Q2 demo topics are permitted on the real
broker; the other fifteen slots stay disabled and were never pointed at anything.
Enabling another output is a separate, deliberate decision — and it needs the
relay's real topic names, which nothing in this repository invents.

## Verification

`tests/host/test_config.c` (72 checks) covers the valid file, exact routing, two
simultaneous outputs, and every rejection above, including the two defects the
tests themselves found during development:

1. `#` inside a value used to be treated as a comment start, which turned the
   invalid topic `a/b#` into a valid-looking `a/b`;
2. an enabled output used to inherit a generated `Q<n>` label, which is now only
   given to disabled slots.
