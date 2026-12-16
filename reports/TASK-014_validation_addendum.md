# TASK-014 validation addendum – owner report

Recorded 2026-12-16 for TASK-015 §"Record owner validation of TASK-014". The
statements below are the owner's, given after running the TASK-014 build on the
device; they are recorded here rather than being folded into the TASK-014 report,
which was written before the run.

## What the owner confirmed

| Item | Owner's statement |
|---|---|
| Status bar | **intact** – the application content sits below it and the strip is not overwritten |
| Touch | **works** – the on-screen controls respond inside the 480×762 viewport |
| Exit | **works** – leaving the application returns to Android |
| Android restoration after exit | **partial**, and **accepted**: stale regions may remain until the framework repaints them; pressing **Home restores the screen** |
| Wake behaviour | **pending** – not exercised yet (the 10-minute panel timeout test is still open) |

## Consequences

- TASK-014's two open device items ("HMI run with the new defaults" and "touch
  mapping on the panel") are now **HUMAN VALIDATED** by this report, not by
  Hermes, which never ran the HMI because the safety gate was unanswered.
- The partial-restoration behaviour is now a **known and accepted property**, not
  a defect: no snapshot is restored on exit on purpose (`docs/display.md` §"What
  happens on exit"), and Home forces a full framework repaint.
- The wake test remains **NOT TESTED**; the commands for it are in
  `reports/TASK-014_hmi_viewport.md` §8 and in `docs/display.md`.
