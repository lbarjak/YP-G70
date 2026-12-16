# TASK-018 validation addendum – owner report

Recorded 2026-12-16 for TASK-019 §1 ("Record owner validation").

## What the owner confirmed

| Item | Owner's statement |
|---|---|
| Manual sleep/wake cycle | **works** — after a manual sleep and wake the HMI comes back |
| Automatic idle sleep | **not verified** — the device did not sleep on its own in the agent's sample window |
| Repeated cycles | **not verified** |
| TASK-017 real Q2 switching | **works** (unchanged from the previous record) |

## Consequences

- The lifecycle's **resume path is now human-validated** `[O]`: the app returning to a
  working HMI after a manual sleep/wake means the `SUSPENDED → RESUMING → ACTIVE`
  chain ran against a real keyguard at least once.
- The **trigger** (automatic idle sleep) and **repeated** cycles remain `[N]`. The
  detector window documented in `docs/sleep-state.md` therefore stays a stated
  limitation rather than a closed question.
- The feature stays **opt-in** (`--lifecycle`): one successful manual cycle is good
  evidence for the state machine, not enough to make it the default on a device where
  a false suspend would look exactly like a crash.
