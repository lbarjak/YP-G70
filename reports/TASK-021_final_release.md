# TASK-021 – Final Project Closeout

- **Task ID:** TASK-021
- **Role:** Hermes Agent (documentation, one race fix)
- **Date:** 2026-12-16 (CET)
- **Repository:** https://github.com/lbarjak/YP-G70
- **Branch:** `feature/final-release` (from `feature/release-readiness`, **not merged, not tagged**)
- **Report commit:** `1b03d06` (the commit that introduced this report; the
  follow-up commit only replaces this placeholder with the identifier)

Owner approval covers the MIT licence and the project closeout. It does **not** cover
the merge: the working rules require explicit merge approval, so this task stops before
merging and tagging and presents the exact commit and the fast-forward plan (§8).

## 1. Licence

`LICENSE` added: standard MIT text, **Copyright (c) 2026 Barják László**, the project
owner. A short closing note states that third-party components keep their own licences
and are **not** relicensed by it.

`docs/THIRD_PARTY.md` updated from the other direction — the table header now reads
"Licence (distinct from the project)", the project is stated as MIT, and the
pre-publication checklist no longer says "decide the licence" but "the licence is
decided; keep this file in sync".

Third-party licences remain separate and permissive: LVGL (MIT), MQTT-C (MIT),
Montserrat subsets (OFL-1.1), kernel UAPI headers (GPL-2.0 WITH syscall-note,
compile-time only).

## 2. README corrections

| # | Was | Now |
|---|---|---|
| 1 | "an obsolete Android **tablet**" | "an obsolete Android **multimedia player**" — title, intro and hardware table; the Galaxy S WiFi 5.0 is a media player, not a tablet |
| 2 | `git clone <this repo>` | the real URL: `https://github.com/lbarjak/YP-G70.git` |
| 3 | "the simulator can stand in for the relay" | documented that it needs a **reachable broker** and its **own isolated, non-actuator session**, with the reason spelled out: pointing it at the demo session while Q2 is wired would present a simulated state as real feedback |
| 4 | "state: ON / OFF + availability" in the architecture diagram | "logical output state (Q2 bit, **not a contact sensor**)", plus a paragraph: the payload is what the PLC *program* reports; a welded contact, a blown fuse or a missing supply all still read `ON`; `availability` says the bridge is online, **not** that the installation is powered or safe |
| 5 | display ownership asserted, including "root would not change that" | measured part stated (compositor keeps the panel, app is a co-tenant), the root part labelled untested, "needs kernel work" labelled a working assumption |
| 6 | boot research presented as uniformly verified | split into **verified** (`kexec_load` is the `sys_ni_syscall` stub, SD is the fallback channel, USB boot is vendor-documented as debug-only) and **inference from primary documents** (OM strapping, secure-boot chain — no bootloader binary was ever obtained) |
| 7 | "the public exploit class is statically closed" | "statically closed (verified by disassembling the shipped libraries, not by running an exploit)" |

The "what is actually demonstrated" table and the limitations already refused to claim
sixteen tested outputs; that is unchanged.

## 3. Command-queue race

**Defect.** `lifecycle_tick()` read `g_net.cmd_pending` directly from the UI thread
while the worker thread wrote it under `n->mtx`. Benign in practice on this target
(a single aligned int), but a data race in principle, and the audit in TASK-020 flagged
it instead of fixing it.

**Fix.** `hmi_net_command_pending()` takes the same mutex the worker uses; the UI calls
it. No other direct reads remain (`grep g_net.cmd_pending` → none in `apps/hmi/`).

**Cancellation window — documented, not hidden.** `hmi_net_cancel_command()` can only
drop a command the worker has **not** taken yet. Once the worker dequeues it under the
mutex, the publish has been issued and cannot be recalled. So "cancelled" means "not
yet handed over", and the lifecycle does not rely on the cancel for correctness: it
invalidates every wired output's confirmed state, so even a command that escaped cannot
come back as a confirmed state on a screen nobody was watching. That is the honest
limit, and it is now written next to the function.

**Regression tests.** `tests/host/test_netqueue.c` — 15 checks: queue starts empty, a
command queues once, a second is refused while one is pending, cancel drops an untaken
command, cancelling twice is harmless, and the "worker already took it" case makes both
`pending()` and `cancel()` report that nothing can be recalled. NULL-safe.

## 4. Skill correction (2.0.1 → 2.0.2)

| Claim | Before | After |
|---|---|---|
| static glibc `dlopen` | "not available to a static binary `[V]` … glibc does not support static `dlopen`" — an impossibility we never tested | structural argument `[H]` (no dynamic loader in the process) plus an explicit `[N]`: **never attempted in this project**; the instruction is "do not design around it, verify on the target if you must have plugins" |
| wall time vs CPU | "blocks the calling thread **without burning the CPU**" — an unmeasured CPU claim | "blocks the caller — quote it as latency, never as load; how much CPU the call itself consumes was not measured `[N]`" |

Installed skill and published snapshot (`reports/skills/embedded-linux-arm-probing-consolidated/`)
are byte-identical at v2.0.2, `CHANGELOG.md` updated, manifest regenerated.

## 5. Photos — still pending, deliberately

No image was supplied locally: `docs/images/` contains only `README.md`. The README
therefore has **no image links at all** (nothing broken, nothing invented), the Photos
section states the two expected files, and `docs/images/README.md` keeps the checklist:
rear serial **over-painted with an opaque rectangle** (not blurred), EXIF/GPS stripped,
no private background, ~1000–1600 px, under ~500 KB.

When the owner drops the files in, the only edit needed is the two `![...]` lines
already written out in that README section.

## 6. Lifecycle status — unchanged, stated precisely

- **Opt-in** (`--lifecycle`); the default path is the pre-TASK-018 behaviour.
- Manual sleep → wake → **returns to the HMI**: owner-validated `[O]`.
- Automatic idle sleep: **not verified** `[N]` — the panel did not sleep during 6
  minutes of sampling, and forcing it needs input injection or a power-setting change,
  both excluded.
- Repeated cycles: **not verified** `[N]`.
- Detection windows unchanged: screen-off ≤0.5 s, keyguard ≤1 s, keyguard poll blocks
  the UI ~90 ms while the panel is on.

## 7. Fresh-checkout verification and test results

`scripts/fresh_check.sh` clones `feature/final-release` into a scratch directory with no
`third_party/` and no `build/`, runs the documented build and the whole suite, prints
the pins actually used, and checks the tree stays clean:

```
== clone ==                  branch=feature/final-release head=ae98fcd
third_party: absent (as expected)      build/: absent (as expected)
== build + test ==           (make build hmi sim stab test)
== artefacts ==
1053792 build/display_stab
1053792 build/lvgl_smoke
1184948 build/mqtt_hmi
40696   build/mqtt_relay_sim
== pins actually used ==
lvgl:   7f07a12      (pin: 7f07a129e8d77f4984fff8e623fd5be18ff42e74, v9.2.2)
mqtt-c: 102e59c
== clean tree after build == clean
FRESH_BUILD_OK
```

All nine suites were then run inside the fresh clone and pass there too:

```
test_evdev_decode 32   test_relay_view  41   test_lifecycle 35
test_hmi_model    65   test_outputs     61   test_netqueue  15
test_fbdev_page   29   test_config      72
test_viewport     41
```

Local suite, after the queue fix:

```
PASSED (32)  evdev decoder              PASSED (61)  sixteen-output isolation
PASSED (65)  HMI state model            PASSED (72)  runtime configuration
PASSED (29)  framebuffer page math      PASSED (35)  sleep/lock lifecycle
PASSED (41)  viewport                   PASSED (15)  command queue  (new)
PASSED (41)  relay view model
```

**391 checks, 0 failures, nine suites.** No test was weakened for the release.

## 8. Exact commit and fast-forward plan — awaiting approval

- **Code/documentation commit for this task:** `ae98fcd` ("Final closeout: MIT licence,
  README corrections, command-queue race fixed (TASK-021)")
- **Report commit:** the commit that carries this file, followed by one commit that
  only replaces this placeholder with its hash (the project's convention, because a
  commit cannot cite itself).
- **Branch tip to merge:** the final `feature/final-release` head, presented in the task
  summary and fetchable as `origin/feature/final-release`.

Proposed merge, to be run **only after** the owner/supervisor confirms:

```bash
git checkout main
git fetch origin
git merge --ff-only origin/feature/final-release     # linear history, no merge commit
git tag -a v1.0.0 -m "YP-G70 native HMI v1.0.0"      # optional, only if approved
git push origin main --follow-tags                   # no force, ever
```

Notes for the reviewer:

- The history is **linear**: 67 commits ahead of `main`, 20 stacked feature branches,
  no merges and no rewrites. `--ff-only` will succeed; if it ever refuses, that is a
  signal to stop and look, not to force.
- Nothing is deleted: the feature branches stay as the per-task record.
- The tag is optional and deliberately left to the owner.

## 9. Remaining limitations (unchanged, for the release note)

1. One output (Q2) tested end-to-end; fifteen slots exist and are inert by design.
2. Feedback is the PLC's logical output bit, not physical contact sensing.
3. No keep-awake APK (closed decision), so the panel can time out.
4. Sleep/lock triggers unverified (§6).
5. Partial restoration after exit is expected; Home repaints.
6. Not safety-rated; the project must not control anything where a wrong command harms.
7. First build needs network (pinned fetches), with retry and a full-clone fallback.

### 8.1 One process note

The first attempt to commit this report produced a commit whose message was a fragment
of shell code — a nested-heredoc mistake, not a content change. That commit had **not
been pushed**, so it was amended in place (message only, identical tree) before the
push, and the final history contains no rewritten shared commit. It is recorded here
because "never rewrite shared history" is the rule, and the exception was a local,
unpushed object.

## 10. What this task did not do

No merge, no tag, no branch deletion, no force push, no new features, no automated
relay command, no input injection, no device change of any kind (the previous task's
temporary deployment was the last one).

---

*Prepared by Hermes Agent. The licence and the closeout are the owner's approval; the
merge and the tag are still the owner's decision, and this task stops before them.*
