# TASK-016 B – Multi-Output HMI

- **Task ID:** TASK-016, part B (part A: `reports/TASK-016_learning_audit.md`)
- **Role:** Hermes Agent (implementation, testing, documentation)
- **Date:** 2026-12-16 (CET)
- **Device:** Samsung YP-G70, `GINGERBREAD.XXKPL`, 480×800 panel, 480×762 viewport
- **Repository:** https://github.com/lbarjak/YP-G70
- **Branch:** `feature/multi-relay-hmi` (from `feature/relay-button`, **not merged**)
- **Report commit:** `6b756a5` (the commit that introduced this report; the
  follow-up commit only replaces this placeholder with the identifier)

## 1. Owner validation recorded (TASK-015)

Per the task's opening paragraph, and carried into this branch's documentation:

| Statement | Recorded |
|---|---|
| the unified Q2 button works with the actual PLC | owner-validated |
| the owner explicitly permits switching the **unloaded** Q2 relay | yes |
| the Node-RED **Q2 Command** node is enabled | yes |
| the existing **demo** session routes to Q2 | yes — confirmed on the device, see §6 |
| no other output may be commanded | honoured: only Q2 has a contract |
| stop any simulator using the demo session; never mix simulated and real feedback | done, see §7 |
| permission is limited to Q2 while unloaded; if uncertain, stop | understood and applied |

## 2. What was built

### 2.1 Per-output models — `apps/hmi/hmi_outputs.{c,h}`

Sixteen full `hmi_model` instances, one per output, each with its own link state,
pending command, timeout and freshness. Only index 1 (Q2) is marked wired.

Every routed update funnels through a single `accept()` gate:

```c
static int accept(struct hmi_outputs *o, int idx)
{
    if (!valid(o, idx) || !o->wired[idx]) {
        if (valid(o, idx)) o->rejected_routing++;
        return 0;
    }
    return 1;
}
```

Consequences that are structural rather than conventional:

- an unwired output **cannot** change state, because no update for it is applied;
- an unwired output **cannot** accept a command, even if something showed it a
  state;
- a misroute is counted (`rejected_routing`) instead of being silently swallowed,
  so the footer can prove it stayed zero;
- an out-of-range index is a programming error, not a misroute, and is not counted.

No address, topic or placeholder is invented for Q1, Q3–Q16. They have no topic at
all — there is nothing to subscribe to, because nothing is configured.

### 2.2 The grid — `apps/hmi/main.c`

4×4 compact grid inside the 480×762 viewport: cells 116×116, gap 4, margin 2,
from y=62 to y=538. Title, link line, Q2 hint, EXIT, footer and the two notes keep
their places; the status-bar reservation and the 5 Hz shadow default are untouched.

Each cell is a `relay_button` instance created from the TASK-015 component with a
new `compact` font set, and each carries its own index as LVGL user data, so the
click handler knows which output it is without inspecting label text:

```c
static void relay_click_cb(lv_event_t *e)
{
    const int idx = *(const int *)lv_event_get_user_data(e);
    struct relay_view_out v = view_for(idx);      /* re-check the gate */
    if (!v.command_allowed) { ...refused...; return; }
    ...
}
```

### 2.3 Semantics preserved

Confirmed-state-only display, per-output pending/WAIT, the 3 s timeout with its
`TIMEOUT` note, stale decay at 30 s, offline refusal, "a tap can only produce
WAIT", and EXIT — all unchanged; the grid only multiplies the widget, it does not
relax the rules.

## 3. Host tests — VERIFIED

```
PASSED (32 checks)  evdev decoder
PASSED (65 checks)  HMI state model
PASSED (29 checks)  framebuffer page arithmetic
PASSED (41 checks)  viewport
PASSED (41 checks)  relay view model
PASSED (60 checks)  sixteen-output isolation      (new)
```

**268 checks, 0 failures**, clean rebuild. The new suite covers:

| Requirement | Checks |
|---|---|
| inventory | 16 outputs, `Q1`/`Q2`/`Q16` names, out-of-range name is not a fake output |
| exactly one wired output | counted across all 16, and it is Q2 |
| unwired refusal | link up/down, state, availability and command all refused and counted; Q3 stays UNKNOWN with zero state |
| no cross-talk | Q2 going OFF then ON moves no other output, and no other output's counter moves |
| cross-routing | a state aimed at Q6 is refused, and *neither* Q6 nor Q2 changes |
| per-output pending/timeout | Q2's pending and its expiry touch no other output, and the expiry leaves the confirmed state alone |
| per-output link drop and stale decay | Q2 alone decays; the other fifteen are untouched throughout |
| out-of-range indices | `-1` and `16` are refused but not counted as misrouting |
| NULL context | model/command/tick all survive NULL |

## 4. Host-rendered preview — VERIFIED

`make preview` renders the real grid from the real widget code at 480×762, one
frame per Q2 state. Inspection found **one real layout defect**: at 20 px the word
`UNKNOWN` was wider than the 112 px cell used in the first attempt, so neighbouring
cells' text ran together. Fixed by increasing cells to 116 px and using the 14 px
font in compact mode; the re-render shows every word inside its own cell.

Final state of the five frames: Q2 red `OFF`, green `ON`, amber `WAIT`, gray
`UNKNOWN` with the link line turned red/`OFFLINE`, and red `OFF` with a `TIMEOUT`
note — with all fifteen other cells gray `UNKNOWN` in every frame.

## 5. Also verified: the words fit at real panel density

The device capture in §6 is the same layout at 1:1, and no text touches a
neighbour.

## 6. Device evidence — VERIFIED (read-only; no command published)

Deployed to `/data/local/tmp/mqtt_hmi`. Two bounded runs, **no replay trace, no
tap injection** — the owner performs the real taps, as the task requires.

**6.1 With the demo session (the real relay)**

```
hmi: LINK_UP
hmi: STATE "ON"   (repeated)
hmi: stopping, link=ONLINE Q2=ON tx=0 timeouts=0 refused_routing=0
```

`tx=0` is the important number: the process published nothing. `refused_routing=0`
means nothing tried to drive an unwired output.

The captured frame shows: status bar intact (100 %, USB, vibrate, Wi-Fi, battery,
10:09); title `Relay outputs - Q2 wired`; `ONLINE 192.168.1.118:1883`; the 4×4 grid
with **Q2 green reading `ON`** and the other fifteen gray reading `UNKNOWN`;
hint `Q2: tap to switch off`; `EXIT`; footer `demo rx 1 tx 0 to 0 refused 0`.
Measured cell fills: Q2 `#2E7D32` (green), Q3 `#6E7980` (dimmed gray).

**6.2 With an unused session**

The same binary with `--session vp16` connected and received **no state at all**,
ending `Q2=UNKNOWN tx=0`: the demo flow is bound to the session name `demo`, and
nothing publishes on another session. That is session isolation observed from the
device side, and it also demonstrates the intended safe default — with no
confirmed state the button stays UNKNOWN and refuses taps.

**Operational note for the owner:** start the HMI with `--session demo`, otherwise
Q2 will stay `UNKNOWN` and refuse taps, by design.

## 7. Simulator hygiene

- The task's instruction to stop any simulator using the demo session was applied:
  `pkill -x mqtt_relay_sim`, verified `0` running.
- A stray simulator from the interrupted TASK-015 session was found still alive
  during this task's first device run and stopped before the real-PLC run. Its
  session was `vp15`, and it was never mixed with the device run: the two runs in
  §6 happened with `0` simulators alive.
- No simulator was started in this task at all.

## 8. NOT TESTED / owner's part

| Item | Status |
|---|---|
| Owner's physical tap on Q2 with the real PLC | **OWNER ACTION REQUIRED** — deliberately not automated |
| Q2 ON → OFF through the real relay | same |
| Wake behaviour (10-minute panel timeout) | **HUMAN VALIDATION REQUIRED**, carried over from TASK-014 |
| Q1, Q3–Q16 behaviour | not applicable: no contract, no topic, disabled by design |

## 9. Owner test commands

```bash
cd ~/YP-G70
make hmi && make deploy-hmi

# run with the session the demo flow is bound to, bounded runtime
adb shell /data/local/tmp/mqtt_hmi --session demo --seconds 300

# emergency stop from the host
make stop-hmi
```

What to expect: the grid appears within a second; Q2 turns green `ON` (or red
`OFF`) once the relay publishes; the other fifteen stay gray `UNKNOWN`; tapping Q2
turns it amber `WAIT`, then green/red on confirmation; tapping any other cell does
nothing and logs `tap on Qx refused (not permitted)`. Footer counters: `rx` grows
with state messages, `tx` grows only with accepted taps, `refused` stays 0.

## 10. Files

```
apps/hmi/hmi_outputs.{c,h}   new: sixteen per-output models, wired-only routing
apps/hmi/main.c              grid of sixteen buttons, per-output views and clicks
apps/hmi/relay_button.{c,h}  compact font set for grid cells
tools/relay_button_preview.c grid preview with the same geometry
tests/host/test_outputs.c    new: 60 checks
Makefile                     outputs source, test target, preview sources
docs/hmi.md                  multi-output section
tests/README.md              new test
reports/TASK-016_learning_audit.md   part A
```

## 11. Conclusions

1. Sixteen outputs, sixteen models, one contract. The isolation is enforced in a
   single `accept()` gate and proven by 60 host checks, including that Q2 moving
   does not move anything else and that a misrouted state changes nothing.
2. The grid fits the 480×762 viewport with the status bar untouched, EXIT and the
   diagnostics present, and 5 Hz shadow untouched. A real text-overflow defect was
   caught by the host preview before it ever reached the panel.
3. On the device, against the real relay, the panel showed Q2 `ON` in green with
   fifteen `UNKNOWN` neighbours and published **zero** commands — the gate, not a
   promise, is what keeps the other outputs inert.
4. The session name is the routing key: `demo` reaches Q2, anything else sees
   nothing and stays safely UNKNOWN.
5. Everything a human must do (the taps, the wake test) is left to the human, with
   the exact commands written down.

---

*Prepared by Hermes Agent. No automated replay, no tap injection, no command
published to the PLC (`tx=0` in both device runs), no simulator mixed with the real
relay, no Node-RED or PLC change, no root, no Android SDK, no power-setting change,
no reboot.*
