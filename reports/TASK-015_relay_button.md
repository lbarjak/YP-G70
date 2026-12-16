# TASK-015 – Unified Relay Control and Indicator

- **Task ID:** TASK-015
- **Role:** Hermes Agent (implementation, testing, documentation)
- **Supervisor:** ChatGPT (architecture, review)
- **Date:** 2026-12-16 (CET)
- **Device:** Samsung YP-G70, `GINGERBREAD.XXKPL`, 480×800 panel, 480×762 viewport
- **Repository:** https://github.com/lbarjak/YP-G70
- **Branch:** `feature/relay-button` (from `feature/hmi-viewport`, **not merged**)
- **Report commit:** `fdb98bb` (the commit that introduced this report; the
  follow-up commit only replaces this placeholder with the identifier)

## 1. What was asked and what was delivered

Replace the separate state indicator and switch with **one reusable relay button**,
carrying the output name and the confirmed state in words as well as colour, with
a gate that refuses impermissible commands, and make the component a first-class
element that can be repeated for sixteen outputs later.

Delivered: `apps/hmi/relay_view.{c,h}` (pure decision logic + palette),
`apps/hmi/relay_button.{c,h}` (LVGL component), a rewritten HMI screen built from
one button, 41 new host checks, a host-rendered visual preview, device evidence
from a gated run, and the TASK-014 owner validation recorded.

## 2. The component

One button, two labels plus a note:

| View | Colour | Meaning | Tap |
|---|---|---|---|
| `ON` | green `0x2E7D32` | the relay itself reported ON on this connection, recently | accepted |
| `OFF` | red `0xC62828` | the relay itself reported OFF | accepted |
| `WAIT` | amber `0xF9A825`, dark text | a command is in flight; the relay has confirmed nothing yet | refused |
| `UNKNOWN` | gray `0x546E7A` | no feedback yet, stale feedback, link down, no confirmed value | refused |

`TIMEOUT` appears as a small note under the state word when the previous command
expired without confirmation, and the state word stays whatever the relay last
confirmed — the timeout describes the *command*, not the relay.

Rules that are structural, not conventional:

- **No optimistic state.** The button's word only ever comes from a state message.
  A tap produces `WAIT` and nothing else; `ON`/`OFF` require a confirmed payload.
- **One decision point.** `relay_view_compute()` produces both the paint and the
  gate; the click handler re-runs it instead of trusting the button's enabled look.
- **Never looser than the model.** The gate mirrors `hmi_model_controls_enabled()`
  (link up, fresh state, nothing pending). It is stricter only in a combination the
  model cannot reach (fresh state with no confirmed value).
- **Timeout semantics preserved.** After an expiry the model allows a retry, so the
  button allows it too — but the note says `TIMEOUT` and the hint says
  `no confirmation - state unchanged`. Blocking the only control would deadlock the
  panel if the relay never speaks again.
- **Reusable.** `relay_button_init(&b, parent, "Q2", w, h, cb, user)` — no Q2
  knowledge anywhere in the component or the view model. Sixteen outputs means
  sixteen instances and a per-output model/topic suffix.

Layout unchanged where the task required it: title, link line, hint, `EXIT`,
footer counters, 480×762 viewport, 5 Hz shadow default.

## 3. Host tests — VERIFIED

```
PASSED (32 checks)  evdev decoder
PASSED (65 checks)  HMI state model
PASSED (29 checks)  framebuffer page arithmetic
PASSED (41 checks)  viewport               (TASK-014, unchanged)
PASSED (41 checks)  relay view model       (new, TASK-015)
```

`tests/host/test_relay_view.c` covers:

- **state → view mapping**: ON green, OFF red, WAIT amber, UNKNOWN gray, each with
  its own word; the four colours and the four words are asserted pairwise distinct,
  so colour is never the only signal;
- **command gating**: pending, offline, no confirmation yet, stale, unknown — each
  refuses with a non-empty reason, and the allowed cases open only on a confirmed,
  fresh, online, idle model;
- **timeout**: note set, confirmed state preserved, retry allowed, and the
  pending+timeout combination shows `WAIT` + `TIMEOUT`;
- **exhaustive sweep** of all 96 reachable combinations (3 confirmed values × 32
  flag combinations) asserting that nothing unconfirmed is ever displayed as a
  state, that the gate never opens without confirmation, and that the label always
  matches the view;
- **gate vs model agreement** in all 96 cases, with the two synthetic-only
  differences counted and explained;
- defensive cases: out-of-range confirmed value and a NULL input are UNKNOWN and
  refuse.

169 checks ran before this task, 208 now; no existing check changed.

## 4. Visual evidence — host preview (no device needed)

`make preview` builds LVGL for the host and renders the real widget code at
480×762 BGRA, one frame per state. Verified by inspection:

| Frame | What was seen |
|---|---|
| `off` | red button, `Q2` above `OFF`, hint `tap to switch on` |
| `on` | green button, `Q2` above `ON`, hint `tap to switch off` |
| `wait` | amber button with dark text, `WAIT`, hint `waiting for confirmation (3s timeout)`, button dimmed |
| `unknown` | gray button, `UNKNOWN`, hint `offline - command refused`, button dimmed (70 % opacity) |
| `timeout` | red `OFF` **with** a `TIMEOUT` note, hint `no confirmation - state unchanged`, button at full strength |

No clipping, no overlap, every state word legible. The frames are produced by the
shipped component and fonts, so this is evidence about the real UI rather than a
mock-up.

## 5. Device evidence — VERIFIED (gated run, session `vp15`)

The safety gate was asked afresh and **answered yes** before any HMI run. Session
`vp15`, isolated test namespace, no demo, no production topic.

**5.1 Toggle chain, both directions**

```
hmi: LINK_UP / AVAILABILITY "online" / STATE "OFF"
hmi: command true queued        <- tap on the button, gate open after a fresh OFF
hmi: STATE "ON"
hmi: stopping, link=ONLINE state=ON tx=1 timeouts=0
evdev: events abs=8 key=0 syn=4 frames=2 presses=1 releases=1 queue_overflow=0
```

and the reverse run (`command false queued` → `STATE "OFF"`, `tx=1 timeouts=0`).
One tap, one command, one confirmation — no optimistic intermediate state.

**5.2 Framebuffer timeline during the toggle**

Frames sampled once per second from the device, classified by the button's centre
pixel:

```
frame 0,2,3,4  #2E7D32  ON (green)
frame 5..11    #C62828  OFF (red)
```

The transition happens at the tap; the intermediate sample is a tear from the 5 Hz
presenter, not a fifth state.

**5.3 Live capture, ON state**

Device read-back while the HMI was running shows the Android status bar intact
(100 %, USB, vibrate, Wi-Fi, battery, 08:43), the title, `ONLINE 192.168.1.118:1883`,
the green `Q2 / ON` button, `tap to switch off`, `EXIT`, and
`session vp15 rx 2 dup 6 tx 1 timeouts 0`. No overlap at the boundary.

**5.4 UNKNOWN refuses the tap on the device**

A run in which no state message arrived ended with:

```
hmi: stopping, link=ONLINE state=UNKNOWN tx=0 timeouts=0
evdev: events abs=8 key=0 syn=4 frames=2 presses=1 releases=1
```

The tap was delivered by the decoder, refused by the gate, and **no command was
published** (`tx=0`). That is the "never optimistic" rule observed on hardware, not
just in a unit test.

**5.5 The refusal is visible, not just logged**

Frames sampled during that run show the button in its refused form, and the
read-back confirms it:

- the button reads `Q2` / `UNKNOWN` on a **muted gray** fill, visibly dimmed
  compared with the saturated green/red/amber states;
- the fill measures `#6E7980` — LVGL's disabled recolor of `#546E7A`, constant for
  14 consecutive frames and distinct from all four palette colours;
- the hint line reads `no confirmation yet - command refused`;
- the footer reads `session vp15 rx 0 dup 0 tx 0 timeouts 0` — nothing was
  received, nothing was sent;
- the status bar above is intact.

So the operator sees *why* the control is inert, and the device log proves the
refusal was not cosmetic: zero commands left the process.

**5.6 The toggle repeats consistently**

A second sampled run (different simulator configuration) shows the same sequence
independently: `#C62828` OFF for the first five frames, then `#2E7D32` ON for the
remaining eight, with a single torn frame at the transition. Two runs, two
directions, same result.

## 6. NOT TESTED / interrupted

| Item | Status |
|---|---|
| `TIMEOUT` note on the device | **NOT TESTED** — the two attempts did not line up with the simulator's silence window; the timeout path is covered by host tests and the host preview only |
| Boundary release by a real finger dragged into the status bar | **NOT TESTED** (trace prepared: `tests/traces/relay_strip_drag_generated.txt`; host-tested in TASK-014) |
| Wake behaviour | **HUMAN VALIDATION REQUIRED** (carried over from TASK-014) |
| Sixteen outputs | not implemented by design; the component is ready for them |

The timeout-path device run was being set up when the owner wrote that the Q2
command node **is no longer disabled**. All simulators were stopped immediately and
no further command-publishing run was started. Two commands exist in total from
this task, each a single `true`/`false` published to the **test** namespace
`ypg70/test/hmi/vp15/set` while the gate was confirmed, and each consumed by the
host simulator. No production topic was used at any point.

## 7. TASK-014 owner validation — recorded

`reports/TASK-014_validation_addendum.md` records the owner's statements: status
bar intact, touch and exit work, partial Android restoration after exit accepted
because Home restores the screen, wake test still pending. Those device items are
now **HUMAN VALIDATED**, not Hermes-verified.

## 8. Owner test commands

```bash
cd ~/YP-G70
make hmi sim deploy-hmi

# terminal 1 - isolated simulated relay, session vp15
./build/mqtt_relay_sim --session vp15 --state OFF --heartbeat 2 --verbose

# terminal 2 - device, 120 s bound, tap trace fires at 6 s
adb shell /data/local/tmp/mqtt_hmi --session vp15 --seconds 120 \
    --replay /data/local/tmp/relay_tap.txt

# emergency stop
make stop-hmi
```

What to check: the button reads `Q2 / OFF` in red once the state arrives; a tap
turns it to `WAIT` in amber; the confirmation turns it to `ON` in green. With the
relay node unreachable it stays `UNKNOWN` and the hint says the command is refused.

Timeout path, if wanted later: start the HMI first, then start the simulator with a
short silence window (`--silent-after 3`) so the state arrives but the confirmation
does not; the button should show `WAIT` for 3 s and then `OFF` with a `TIMEOUT`
note.

## 9. Limitations

- The gate's agreement with the model is proven on 96 synthetic combinations; the
  model itself is unchanged, so TASK-006's 65 checks still constrain it.
- The device timeout path is unverified visually (§6). The code path is shared with
  the host-tested case, but "shared path" is an argument, not a measurement.
- The preview tool duplicates the layout from `apps/hmi/main.c`: it is a way to
  *see* the component without a device run, and must be kept in step by hand.
- Opacity 70 % is used to signal a refused control; whether that reads clearly on
  the panel at arm's length is a human judgement.

## 10. Files

```
apps/hmi/relay_view.{c,h}      new: view model, palette, gate
apps/hmi/relay_button.{c,h}    new: the LVGL component
apps/hmi/main.c                one button replaces indicator + switch
tools/relay_button_preview.c   new: host-only renderer
tests/host/test_relay_view.c   new: 41 checks
tests/traces/relay_tap_generated.txt        new: tap on the button
tests/traces/relay_strip_drag_generated.txt new: drag into the status bar
Makefile                       HMI sources, relay test, `make preview`
docs/hmi.md                    component, colours, gate, preview
tests/README.md                new test
reports/TASK-014_validation_addendum.md     new: owner validation record
```

## 11. Conclusions

1. One button now carries the output name and its confirmed state in words and
   colour, and it is the only control — the separate indicator is gone.
2. The gate is a tested function, not a pattern of `if`s in a callback: 96
   combinations, cross-checked against the model, with the reason surfaced to the
   operator for every refusal.
3. Timeout is shown without inventing a state: last confirmed value plus a
   `TIMEOUT` note, and a retry stays possible because the model allows it.
4. On the device, with the gate confirmed, one tap produced exactly one command and
   one confirmation, in both directions, and a tap with no feedback published
   nothing at all (`tx=0`).
5. The component is ready to be repeated for sixteen outputs; only Q2 is wired, as
   instructed.

---

*Prepared by Hermes Agent. No root, no firmware, no Android SDK, no power-setting
change, no reboot, no PLC interaction, no production topic. Commands published:
two, both to `ypg70/test/hmi/vp15/set`, both under the confirmed gate. Device runs
were stopped when the owner reported the Q2 command node is no longer disabled.*
