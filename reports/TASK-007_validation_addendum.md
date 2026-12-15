# TASK-007 – Owner validation addendum

- **Applies to:** `reports/TASK-007_display_stabilization.md`
- **Recorded:** TASK-008, 2026-12-16, from the owner's report via the supervisor
- **Status of these items:** **owner-reported**, not observed by the agent

TASK-007 left the HMI shadow path as NOT TESTED because the safety gate (owner
confirmation that real PLC MQTT command input is disabled) was asked and not
answered. Both open items are now closed.

## 1. Safety gate — CLOSED (owner-confirmed)

**PLC command input is disabled by the owner.** The gate that blocked every HMI
and replay test in TASK-007 is therefore satisfied. No HMI run was performed in
TASK-008 (the task is research only), but future HMI tests are no longer blocked
by this gate.

## 2. Shadow mode on the device — VALIDATED BY OWNER

Conditions: isolated simulator session `display7`, HMI with `--display shadow
--refresh 5`.

| Observation | Result |
|---|---|
| Toggles performed | 8 |
| Successful toggles | 8 |
| Pending timeouts | 0 |
| Labels and colours | correct |
| Android interference during the short test | none visible |
| EXIT | clean |

This upgrades the TASK-007 status of "HMI with `--display shadow`" from **NOT
TESTED** to **owner-validated** for a short session at 5 Hz. It does not change
the TASK-007 conclusion: a short test cannot show compositor interference, and
the long idle test (below) shows the power dimension is still framework-owned.

## 3. Longer idle test — panel power is not ours

| Attempt | Result |
|---|---|
| Idle with shadow mode at 5 Hz | the display slept after the 10-minute timeout |
| `svc power stayon true` | failed: permission errors, process killed |
| `dumpsys power` | `mStayOnConditions=0` |
| `/system/bin/settings` | absent on this image (no `settings put` route) |

Interpretation, consistent with the permission probe in TASK-008: the `shell`
user is in the `graphics` group (hence framebuffer writes work) but has no access
to `/sys/power/wake_lock` (0660 radio:system), `/sys/class/backlight/s5p_bl/
brightness` (0644 system:system) or `/sys/class/lcd/s5p_lcd/lcd_power`
(0660 radio:system). Keeping the panel awake is therefore **not** a native-app
problem that more redrawing can solve; it needs a component that holds an Android
wake lock, or root.

## 4. Effect on TASK-007 status table

| Item | TASK-007 | Now |
|---|---|---|
| HMI with `--display shadow` | NOT TESTED | owner-validated (short session, 5 Hz, 8 toggles, 0 timeouts) |
| Any MQTT/replay test | NOT TESTED (gate) | gate closed; not re-run in TASK-008 (research task) |
| Panel power / keep-awake | out of scope | measured by the owner: sleeps at the 10-minute timeout |
| Display ownership | unresolved | unresolved |
| Visible labels stale after exit | mitigation measured | owner saw correct labels in shadow mode; staleness still expected after longer sessions |
