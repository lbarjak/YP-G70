# TASK-020 – Release Readiness Audit and Documentation

- **Task ID:** TASK-020
- **Role:** Hermes Agent (audit, documentation, minimal fixes)
- **Date:** 2026-12-16 (CET)
- **Device:** Samsung YP-G70, `GINGERBREAD.XXKPL`, 480×800 panel
- **Repository:** https://github.com/lbarjak/YP-G70
- **Branch:** `feature/release-readiness` (from `feature/skill-consolidation`, **not merged, not tagged**)
- **Report commit:** `636ec96` (the commit that introduced this report; the
  follow-up commit only replaces this placeholder with the identifier)

## 1. Scope and constraints honoured

Audit and documentation for a **v1.0.0 candidate**, no new features. Constraints kept
throughout: no automated relay commands, no input injection, no PLC or Node-RED
change, no root, no SDK, no power-setting change, no reboot, no merge, no tag. The one
device interaction was an **approved temporary deployment** of the HMI binary to
`/data/local/tmp` to verify a lifecycle fix (§3.2); Q2 remains enabled and unloaded and
physical switching stays with the owner.

The lifecycle stays **opt-in**. The owner's manual sleep/wake→HMI return is recorded as
`[O]`; automatic idle sleep and repeated cycles remain `[N]`.

## 2. Code audit

| Area | Method | Verdict |
|---|---|---|
| Build from scratch | fresh clone, documented commands (`scripts/fresh_check.sh`) | **two defects found and fixed** (§3.1, §3.3) |
| Deployment instructions | executed against the device, incl. the toolbox `rm` behaviour | correct, and the old `rm -f` line is gone |
| Config validation | 72 host checks + two device refusals from TASK-017 | fail-closed, no output enabled by omission |
| Exact MQTT routing | code review + `hmi_config_route()` tests | exact match only, no wildcards, disabled outputs subscribe to nothing |
| Stale feedback | review + test (`freshness` reaches `hmi_model`) | decay uses the configured window `[V]` |
| Reconnect / pending commands | review + TASK-006 device runs | command queue cleared on every connect; a suspended command is cancelled |
| Lifecycle / input races | review; **initial grab** was wrong (§3.2); active-lock detection ≤1 s by design | fixed + documented window |
| Framebuffer bounds | review of every copy path | `base + page_bytes`, `top + view_bytes`, `viewport_rows()` guards; `present` refuses and counts |
| Cleanup | review of init failure paths and shutdown order | `munmap`/`free`/`close` on the `fail:` path; shutdown = net → input (releases grab) → display |

### Residual issues seen but deliberately not fixed

- `lifecycle_tick()` reads `g_net.cmd_pending` without the mutex. It is a single int
  read on ARM and the value is advisory (the cancel happens under the lock), so this
  is benign; making it an accessor is cosmetic, not a release blocker.
- The keyguard poll blocks the UI thread for ~90 ms once per second while the panel is
  on. Moving it to a thread is a feature, not a fix, and it would change the tested
  timing. Documented instead.
- A relay that publishes **only on change** leaves the HMI `UNKNOWN` after a resume
  until something changes (the model requires a *new* confirmed state). That is the
  safe direction, and the workaround is documented in the README limitations.

## 3. Defects found and fixed

Each was found by running the release check the way a stranger would, not by reading
the code again.

### 3.1 `make hmi` failed in a fresh clone: missing MQTT-C dependency

```
apps/hmi/hmi_net.c:17:10: fatal error: mqtt.h: No such file or directory
```

`$(HMI_OBJS)` depended on the LVGL pin but **not** on the pinned MQTT-C fetch; only the
library object did, and a working checkout always had `third_party/` already. Fixed by
making the MQTT-C header a prerequisite of the HMI objects, and by having the library
object depend on the fetched header rather than on `mqtt.c` (which does not exist
before the fetch, so make would abort with "no rule to make target").

### 3.2 The lifecycle took `EVIOCGRAB` before the screen state was known

With `--lifecycle`, `evdev_port_init()` still grabbed the touchscreen at startup and
released it a moment later when the first observation said "not ACTIVE yet". For that
window the app held the input device while the screen state was unknown — and a grab
held over a lock screen blocks its unlock. That is exactly the failure the lifecycle
exists to prevent.

Fixed with a tested seam (`hmi_lc_initial_grab(requested, lifecycle_on)`, four host
checks) and verified on the device:

```
evdev: initial grab deferred to the lifecycle (screen state unverified)
evdev: grab disabled by request, Android UI keeps receiving touches
hmi: lifecycle -> RESUMING (screen=on lock=unlocked observable=1 fresh=0)
hmi: STATE "ON"
hmi: lifecycle -> ACTIVE (screen=on lock=unlocked observable=1 fresh=1)
evdev: exclusive grab acquired
```

Default path unchanged: without `--lifecycle` the log still shows
`evdev: exclusive grab acquired (EVIOCGRAB=1)` at init, released at exit.

### 3.3 `make hmi` / `make stab` in a fresh clone: LVGL objects missing

Second fresh-clone failure, after the first fix: the link died with every `lv_*`
symbol undefined. `LVGL_OBJS` is computed with `$(shell find third_party/lvgl …)` at
**parse time**, so in a clone without `third_party/` the list is empty. `build`
already re-entered make after fetching for this reason; `hmi` and `stab` did not.
Both now fetch and re-enter make the same way.

## 4. Fresh-checkout verification

`scripts/fresh_check.sh` clones the branch into a scratch directory (no `third_party`,
no `build/`), runs the documented build and the full test suite, prints the pins that
were actually used and checks that the tree is still clean afterwards.

```
== clone ==                  branch=feature/release-readiness head=6915d40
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

All eight suites were then run from the fresh clone and pass there as well:

```
test_evdev_decode   PASSED (32)   test_relay_view  PASSED (41)
test_hmi_model      PASSED (65)   test_outputs     PASSED (61)
test_fbdev_page     PASSED (29)   test_config      PASSED (72)
test_viewport       PASSED (41)   test_lifecycle   PASSED (35)
```

The two defects above are the reason this step exists: neither is visible in a working
tree, and both would have hit the first person who cloned the repository. A third
defect was in the check itself — the first version piped `make` through `tail`, so a
failing build still printed the success marker. `set -o pipefail` and an explicit
`BUILD_FAILED` exit fixed that; it is worth stating because a green check that cannot
go red is worse than no check.

### 4.1 One run failed in the dependency fetch, not in the build

The second run of the check died before compiling anything:

```
fatal: could not open '.git/objects/pack/tmp_pack_ggzSjT' for reading: No such file or directory
fatal: fetch-pack: invalid index-pack output
fatal: could not fetch 8996730328defbf5c6aa36a999a1fb697125e9ea from promisor remote
make: *** [Makefile:101: build] Error 128
```

A `--filter=blob:none` clone is a *promisor* clone: objects are fetched lazily, and if
that transfer fails the tree is left half-cloned with no retry. `scripts/fetch_lvgl.sh`
now retries the filtered clone three times with backoff, then falls back to a full
clone, and still asserts the pinned commit before returning. Verified by running the
fetch into a scratch `DEST`, which produced `lvgl: ready, version 9.2.2, commit
7f07a12…`.

A first build therefore needs network access, and a bad link now fails with a clear
message after bounded retries instead of a dangling promisor error.

## 5. Host test results

```
PASSED (32)  evdev decoder
PASSED (65)  HMI state model
PASSED (29)  framebuffer page arithmetic
PASSED (41)  viewport
PASSED (41)  relay view model
PASSED (61)  sixteen-output isolation
PASSED (72)  runtime configuration
PASSED (35)  sleep/lock lifecycle        (+4 from the initial-grab seam)
```

**376 checks, 0 failures.** No test was weakened to make the audit pass.

## 6. Documentation

### 6.1 README (rewritten)

Replaces a document that still said "simulated relay", showed LVGL integration as
unchecked and used `--session` instead of the config file. The new one leads with the
v1.0.0-candidate status and the "experimental, not safety-rated" line, then: why, the
actual hardware table, **what is actually demonstrated** (one output end-to-end, not
sixteen), four coloured Mermaid diagrams, photos, prerequisites, build, deploy,
configure, run/stop, seven known limitations, licensing state, credits and the AI
workflow.

Diagrams (GitHub renders Mermaid natively):

| Diagram | Shows |
|---|---|
| System architecture | YP-G70 ↔ MQTT broker ↔ Node-RED ↔ Siemens LOGO!, with the feedback path back to the HMI |
| Software layers | app → view/model → LVGL → ports → kernel, with config feeding the app |
| Lifecycle | `ACTIVE`/`SUSPENDED`/`RESUMING` with the transition conditions |
| Workflow | owner → ChatGPT → Hermes → GitHub, with reports coming back |

No claim of sixteen tested outputs appears anywhere: the grid has sixteen slots, one
is wired, and the README says so in the results table and again in the limitations.

### 6.2 Photos — pending, deliberately

The owner's two photos are documented, not invented. `docs/images/README.md` gives the
exact filenames (`yp-g70-hmi.jpg`, `yp-g70-back.jpg`), the redaction checklist (serial
over-painted, not blurred; EXIF/GPS stripped; no private background) and the two-line
edit that inserts them. The README's Photos section states they are pending and
contains no `![...]` link, so nothing is broken in the meantime.

### 6.3 Licensing

**No project licence exists and none was chosen.** The README says so explicitly
("treat the repository as all rights reserved until the owner decides"), and
`docs/THIRD_PARTY.md` lists the four third-party components with licence and
obligation: LVGL (MIT), MQTT-C (MIT), Montserrat (OFL-1.1), Linux UAPI headers
(GPL-2.0 WITH syscall-note — compile-time only, no GPL code linked). Adding a
`LICENSE` file without the owner is exactly the kind of decision this task must not
make.

## 7. Skill corrected (2.0.0 → 2.0.1)

Corrected in the **installed** skill and in the published snapshot, verified
byte-identical (six files):

| Correction | Before | After |
|---|---|---|
| `dlopen()` | "impossible in a static build — no plugins, ever" | structural explanation (no dynamic loader, glibc does not support static `dlopen`) + the two real alternatives |
| NSS / `getaddrinfo()` | one image's failure and a linking property in one breath | the image-specific measurement and the static-link limitation stated separately, with "check the resolver files first" |
| Display ownership | "…and root would not change that `[V]`" | `[V]` for user space, `[N]` for root (never tested) with "do not reassert it" |
| Cost table | "median cost" | "median **wall time**", plus a note that a `dumpsys` call blocks the thread and must not be quoted as CPU load |

`CHANGELOG.md` added inside the skill (1.0.0 → 2.0.0 → 2.0.1) so the version number
finally means something. Published manifest regenerated with hashes.

## 8. Remaining blockers for a release tag

| # | Blocker | Type |
|---|---|---|
| 1 | **Only one output tested end-to-end** (Q2, unloaded) | scope — must be stated in the release, not fixed |
| 2 | **Sleep/lock triggers unverified**: automatic idle sleep, keyguard-locked suspension, repeated cycles | evidence — needs one owner session with `--lifecycle` |
| 3 | **No keep-awake**: the companion activity was closed by this task; the panel can time out | scope — closed |
| 4 | **No project licence** | owner decision |
| 5 | **Photos pending** | owner action |
| 6 | **Not safety-rated**, no certified behaviour under fault | statement — must stay in the README |
| 7 | Branch stack unmerged (59 commits, 20 branches) | owner decision (§9) |

## 9. Branch ancestry and proposed release plan

Ancestry: `main` (`97c0d51`) → 20 stacked feature branches, each cut from the previous
task's head; `feature/release-readiness` is **59 commits ahead of `main`** and contains
every task 001–020. No tags exist. Nothing has ever been force-pushed or rewritten.

Proposed plan (owner decides each step):

1. **Tag the candidate without merging**: `v1.0.0-rc1` on
   `feature/release-readiness`. Harmless, reversible, and gives the reports a fixed
   reference.
2. **One verification session** with `--lifecycle` (sleep → wake → unlock, twice) to
   move blocker #2 from `[N]` to `[O]` or to a documented defect.
3. **Decide the licence** and add `LICENSE` before anything is published as a release.
4. **Merge** `feature/release-readiness` into `main` **fast-forward only**, since the
   history is linear and stacked; there is no reason for a merge commit. Do it after
   step 1 so the tag survives regardless.
5. **Archive the research branches** (`bootloader-research`, `firmware-analysis`,
   `kexec-research`, `sd-boot-research`, `root-research`, `root-compatibility`) — their
   conclusions live in `docs/boot-research-conclusion.md` and the reports.
6. Optional, only if the owner wants it: squash the per-task branch list into a
   `branch-log.md` for future readers. The git history already tells the story.

## 10. What this task did not do

No merge, no tag, no release artefact, no PLC command, no input injection, no device
change beyond the temporary HMI deployment, no licence decision, no photos, no new
features, no further investigation of boot or APK work — both are closed.

---

*Prepared by Hermes Agent. Audit evidence is measured; every unverified item is
labelled `[N]`; the release is a candidate, not a claim of production safety.*
