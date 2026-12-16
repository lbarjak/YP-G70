# Changelog — embedded-linux-arm-probing

## 2.0.2 — 2026-12-16 (TASK-021, final closeout)

- **`dlopen()`**: the "not available to a static binary" line is now an argument
  (`[H]`, no dynamic loader in the process) plus an explicit note that it was **never
  attempted in this project** (`[N]`). The instruction is "do not design around it;
  verify on the target if you must have plugins", not a claim of impossibility.
- **Wall time vs CPU**: the cost table was already labelled wall time; the sentence
  that followed ("without burning the CPU") was itself an unmeasured CPU claim and is
  replaced by "blocks the caller — quote it as latency; CPU cost not measured `[N]`".
- No other content changed; project licence is MIT from here on, which the skill does
  not need to restate.


## 2.0.1 — 2026-12-16 (TASK-020, release-readiness corrections)

- **`dlopen()`**: "impossible / no plugins, ever" replaced by a structural explanation
  (no dynamic loader in a static process, glibc does not support static `dlopen`) with
  the two real alternatives named. The old wording read as a law about all builds.
- **NSS / `getaddrinfo()`**: explicitly scoped — the failure was measured on *one*
  image, and the static-linking limitation is stated separately, so neither is
  generalised into "DNS is dead on Android".
- **Display ownership**: the claim that *root would not change it* was never tested;
  demoted to `[N]` and the instruction is now "do not reassert it".
- **Cost table**: header now says "median wall time", with an explicit note that a
  `dumpsys` call is latency (it blocks the thread) and must never be quoted as CPU
  load.
- Version bumped so the installed skill and the published snapshot can be told apart
  from 2.0.0.

## 2.0.0 — 2026-12-16 (TASK-019, consolidation)

- Numbering repaired (`0…10` plus references; the old file ran `0,1,2,3,4,5,6,6b,7,9,20,8b`).
- Evidence tags introduced: `[V]` verified, `[O]` human observation, `[H]` hypothesis,
  `[P]` project policy, `[N]` not tested.
- Device-specific facts moved to `references/s5pc110-device-notes.md`, dated.
- Duplication between the touch and display sections merged; the "moved" stub removed.
- TASK-017 review findings resolved: no snapshot restore, PIL/BGRA corrected, input
  injection limited to humans, `TOPIC_PREFIX` demoted, version repaired, blit-cost
  explanation demoted to a hypothesis.
- Supervisor findings resolved: one voice on binary dumps, `FBIOPAN_DISPLAY`
  acceptance is not a flip, pinned-SHA nuance, no mmap of unconfigured windows, no
  replay against live actuators, no `-fno-stack-protector` by default, blanket claims
  scoped, publication rule for approved screenshots.
- New sections: shell-interpreter trap (`/bin/sh` absent), sleep/keyguard measurement
  and lifecycle, deployment verification, the `rm -f` process lesson.

## 1.0.0 — 2026-12-15

- Created during the YP-G70 project and grown by 19 patches: essentially an in-flight
  notebook of one device's behaviour rather than a procedure collection.
