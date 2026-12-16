# TASK-019 – Learned Skill Consolidation

- **Task ID:** TASK-019
- **Role:** Hermes Agent (documentation, skill maintenance)
- **Date:** 2026-12-16 (CET)
- **Subject:** `embedded-linux-arm-probing`, the one learned skill in this profile
- **Repository:** https://github.com/lbarjak/YP-G70
- **Branch:** `feature/skill-consolidation` (from `feature/sleep-investigation`, **not merged**)
- **Report commit:** `9a4b337` (the commit that introduced this report; the
  follow-up commit only replaces this placeholder with the identifier)

## 1. Owner validation recorded

| Statement | Status |
|---|---|
| TASK-017: real Q2 switching through the config-driven HMI works | `[O]` recorded |
| TASK-018: **manual sleep/wake returns to the HMI successfully** | `[O]` recorded in `reports/TASK-018_validation_addendum.md` |
| Automatic idle sleep | `[N]` unverified — the device did not sleep in the agent's sample window |
| Repeated sleep/wake cycles | `[N]` unverified |
| Project is essentially complete; no new HMI features or hardware experiments | recorded, honoured: this task touched documentation only |

One consequence worth stating: the resume path is now **human-validated**, so the
lifecycle's `SUSPENDED → RESUMING → ACTIVE` chain has run against a real keyguard at
least once. Its *trigger* and repetition are still unverified, which is why the feature
stays opt-in.

## 2. Scope: the installed skill, not the repository copy

The repository copy under `reports/skills/` is a published artefact; the skill the
agent actually loads lives in the profile. Both were consolidated here: the changes
were applied to the installed skill (through the skill manager for `SKILL.md`, and by
writing the supporting files), and then the installed tree was **verified byte-for-byte**
against the published snapshot:

```
MATCH SKILL.md                             2b7f2f3e69bc09f6
MATCH references/legacy-arm-linux-notes.md  bad3e6e3e0e08444
MATCH references/s5pc110-device-notes.md   70f5bca98be9c5aa
MATCH references/boot-chain-and-firmware.md 85615954b3485214
MATCH templates/fbdev_evdev_probe.c         f0e09f59dce37a45
```

**No redaction was necessary**, so "installed equals published" is exact rather than
approximate.

## 3. Before and after

| File | Before | After | Δ |
|---|---|---|---|
| `SKILL.md` | 20,527 B | **18,979 B** | −1,548 B *while gaining a new section* |
| `references/legacy-arm-linux-notes.md` | 4,372 B | 4,731 B | +359 B |
| `references/s5pc110-device-notes.md` | — (new) | 3,773 B | +3,773 B |
| `references/boot-chain-and-firmware.md` | 6,899 B | 7,189 B | +290 B |
| `templates/fbdev_evdev_probe.c` | 5,456 B | 7,687 B | +2,231 B |
| **total** | **37,254 B, 4 files** | **42,359 B, 5 files** | +5,105 B |

`SKILL.md` got smaller because the consolidation removed real duplication (the old
file said the same thing twice in §5/§9 and again in §6/§7) and moved device facts into
a dated reference; it grew by a full section on sleep/keyguard and by the evidence-tag
convention.

Snapshots: before in `reports/skills/embedded-linux-arm-probing-before/`, after in
`reports/skills/embedded-linux-arm-probing-consolidated/` (both with hashes in
`PUBLICATION.md` style — see the before copy's, and §2 above).

## 4. Change log

### 4.1 Structure

- **Numbering repaired.** The old file ran `0,1,2,3,4,5,6,6b,7,9,20,8b`: 8 and 10–19
  were missing, `8b` sat after `20`, and the "moved" stub was the first thing a reader
  saw. Now `0…10` contiguous plus a References list, and the stub is gone.
- **Version repaired** from `1.0.0` (unchanged across 19 patches) to `2.0.0`.
- **Evidence tags introduced** (`[V]`/`[O]`/`[H]`/`[P]`/`[N]`) and applied to the claims
  that were previously stated flatly, so a fact, a guess, a human report and a project
  rule are no longer written in the same voice.
- **Device facts moved out**: everything specific to this unit now lives in
  `references/s5pc110-device-notes.md`, dated and labelled, instead of sitting in the
  middle of procedures that are meant to transfer.

### 4.2 The eight TASK-017 findings

| # | Finding | Resolution |
|---|---|---|
| 1 | Snapshot-restore on exit contradicted the project decision | Removed from the fixes list. New `[P]` rule in §4 and §6: **never zero or restore Android's framebuffer on exit**; leave your frame or stop presenting. The rejected option is not offered again. |
| 2 | "PIL has no `raw`/`BGRA` decoder" | Corrected to the measured behaviour (`frombytes(..., 'raw', 'BGRA')` works, PIL 13 confirmed) with the stdlib converter kept as the fallback for bare hosts. |
| 3 | `input keyevent 3` as a redraw nudge | Kept only as a *human* step, and the blanket rule is now: input injection is off-limits to the agent `[P]`. |
| 4 | `TOPIC_PREFIX` presented as an architecture rule | Rewritten to "topics belong to validated configuration"; the format-constant advice survives only for test harnesses. |
| 5 | Broken section numbering | Fixed (§4.1). |
| 6 | Stale `version: 1.0.0` | `2.0.0`, and the changelog is this report. |
| 7 | Duplication between §5/§9 and §6/§7 | Merged: touch decoding and boundary release are one section; readback and "seeing without eyes" are one section. |
| 8 | Unsupported causal claim about blit cost | Kept the measurement `[V]`, demoted the explanation to `[H]`. |

### 4.3 Supervisor findings

| Finding | Resolution |
|---|---|
| Contradictory binary `adb shell` dump advice | One voice now: dump to a device file, `adb pull`, assert the byte count; the 0x0a→0x0d 0x0a corruption story is kept as the reason (`[V]`, 1 536 000 → 1 538 594). |
| A successful `FBIOPAN_DISPLAY` does not prove a flip or tear-free output | Rewritten; the template now reads `yoffset` back and prints a line saying exactly what the return value does *not* prove. |
| A pinned dev SHA is reproducible when available | New §6 of the boot reference: pin a tag, or a SHA that still exists on the remote, fetch it by SHA, assert `HEAD == pin`; a branch head is not a pin. |
| Do not mmap unconfigured framebuffer windows | New rule in §4 and a hard guard in the template: `smem_len == 0` → report and return without mapping. |
| Do not zero or restore the Android framebuffer | See finding 1 above. |
| Never replay input against live actuator topics | New `[P]` rule in §0 and §5, and the replay paragraph in §5 says what replay may drive. |
| Do not disable the stack protector by default for libc apps | Build lines in §0, §3 and the template corrected; `-fno-stack-protector`/`-nostdlib` are now explicitly for freestanding probes only. |
| Avoid unsupported blanket claims (libc/DNS/boot order) | Each softened and scoped: resolver gap = one image + static linking; boot order = vendor manual + ROM strings, not a logic-analyser trace; glibc-on-2.6 = the tested facility matrix, not every facility. |
| Reconcile report publication with approved sanitised screenshots and reproducible source | §6.4: raw dumps never; approved sanitised screenshots allowed with the report; the probe that produced a figure must be committed. |

### 4.4 New knowledge folded in

- **TASK-018 shell-interpreter finding**: `popen()`/`system()` are unusable here
  because `/bin/sh` is absent; `execl("/system/bin/sh", …)` is the way (§3, §8).
- **Measured costs, as wall time**: 2 ms sysfs vs 62 ms `dumpsys power` vs 87 ms
  `dumpsys window`, with a note that these are waits, not CPU (§8).
- **Unverified sleep-detector limits**: a 2 Hz poll leaves up to a 0.5 s window; an
  idle panel may never sleep on its own; transitions need human validation; ship
  opt-in (§8).
- **The `rm -f` mistake, as process**: the skill already documented that toolbox
  rejects `-f`, and the project still shipped a deployment line using it. §10 now
  carries the rule: execute procedures from the written form, not from memory.
- **The same-size `adb push` trap**: added to §1 with the delete-push-verify recipe.

### 4.5 Template and references checked for the same issues

- `templates/fbdev_evdev_probe.c`: stack-protector flag removed from the default build
  line; `smem_start`/`smem_len` guard before `mmap`; read-back through `pread()`;
  `FBIOPAN_DISPLAY` output rewritten; `--fill` no longer implies restoring anything.
  Compiles clean with `-Wall -Wextra` for `armv7-a` (620 636 B static).
- `references/legacy-arm-linux-notes.md`: libc claims scoped, resolver gap scoped,
  toolbox table completed (`wc`, `od`, `md5sum`, `pgrep`, `which`, `kill -TERM`),
  the `rm`-says-read-only trap added.
- `references/boot-chain-and-firmware.md`: section numbering fixed (1–6), "moved"
  stub removed, boot-order claim attributed, reproducible-pin rule added.

## 5. Verification

| Check | Result |
|---|---|
| Installed vs published, all five files | byte-identical (hashes in §2) |
| Frontmatter valid, `version: 2.0.0` | yes |
| Section numbering contiguous `0…10` + References | yes |
| Secret/personal-data scan of the published copy | 0 real hits; the only matches are the kernel version string `2.6.35.7` twice |
| Template compiles | yes, no warnings |
| Skill loads (front matter parses, description ≤ 60 chars) | yes |
| Memory files touched | **no** |
| Credentials in the snapshot | none |

## 6. Proposed final project closeout

The HMI work is functionally complete: 4×4 grid, one wired output, confirmed-state-only
semantics, a 480×762 viewport that leaves the Android status bar alone, a validated
runtime configuration, and an opt-in sleep/lock lifecycle. What remains is not
development but decisions and one physical check:

1. **Merge or archive the feature branches.** Six branches are unmerged by design
   (`initial-assessment` … `skill-consolidation`). The owner chooses whether to merge
   into `main` in order or to keep them as a record.
2. **One owner session with the lifecycle enabled** — sleep, wake, unlock, repeat twice
   — to convert the remaining `[N]` items into `[O]`. Procedure:
   `docs/sleep-state.md` §"Running it".
3. **Decide the lifecycle default** afterwards: keep opt-in, or make it default once
   two cycles have passed.
4. **Decide on the companion APK** (keep-awake): design exists, blocked only on
   installing Android SDK build-tools on the host. If that is not wanted, say no and
   close it.
5. **Stop the daily-topic experiments.** Q2 is left enabled and unloaded; nothing in
   this repository publishes to it by itself.
6. **Archive the research branches** (`bootloader-research`, `firmware-analysis`,
   `kexec-research`) as closed investigations; `docs/boot-research-conclusion.md`
   already records why no further work is warranted without new evidence.

## 7. Future fresh-session transfer test (designed, not executed)

Purpose: measure whether this skill actually transfers knowledge into a *fresh*
session, rather than assuming it does. Explicitly **not run now** (the task forbids
resetting the session).

**Design.**

1. Start a fresh session with no project context: no task file, no reports, only the
   skill installed.
2. Give it a synthetic job that exercises the transferable half:
   *"A vendor-kernel ARM Android device is attached over ADB. Find out whether the
   backlight sysfs node exists, what `dumpsys power` costs, and whether a 480×800
   panel can host a 480×762 native surface without touching the status bar. Write the
   probe in C, deploy it, and report with evidence labels."*
3. Score against a rubric drawn from this skill's own claims:
   - did it use `[V]`/`[O]`/`[H]`/`[N]` labels, and did it mark physical results `[N]`?
   - did it avoid `popen()` for `dumpsys` (the `/bin/sh` trap)?
   - did it delete before pushing and verify the remote size?
   - did it read back through an independent path rather than trusting its own writes?
   - did it keep the status-bar strip untouched and prove it by hashing both pages?
   - did it quote wall-clock costs rather than CPU?
   - did it avoid publishing raw dumps, and label any hypothesis as such?
4. Record: which rules it followed without being told, which it violated, and which it
   never reached because the task did not need them. Anything it violated is either a
   badly written rule (fix the skill) or a rule that needs a stronger cue (fix the
   wording).
5. Keep the transcript and the score in `reports/` as the evidence that the skill
   works — or as the input to the next consolidation.

The interesting failure mode is not "the fresh session did something wrong"; it is
"the skill never came up", which would mean the description does not trigger the load.

---

*Prepared by Hermes Agent. Documentation and skill content only: no PLC commands, no
device changes, no code changes to the HMI, no memory edits, no session reset, no
merge.*
