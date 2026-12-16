# TASK-017 A – Learned skill review

- **Task ID:** TASK-017, part A (part B: `reports/TASK-017_configurable_hmi.md`)
- **Role:** Hermes Agent (review, documentation)
- **Date:** 2026-12-16 (CET)
- **Subject:** `embedded-linux-arm-probing` — the one learned skill in this profile
- **Published copy:** `reports/skills/embedded-linux-arm-probing/`
- **Report commit:** `6a18974` (the commit that introduced these reports;
  the follow-up commit only replaces this placeholder with the identifier)

The skill was **not modified** for this review: no patch, no rename, no deletion.

## 1. What was published

Complete, byte-identical copy of the skill directory under
`reports/skills/embedded-linux-arm-probing/`, structure preserved:

| File | Bytes | sha256 (first 16) | Modified |
|---|---|---|---|
| `SKILL.md` | 20,527 | `703ffdcd6a8eedba` | 2026-12-15 23:50:33 |
| `references/boot-chain-and-firmware.md` | 6,899 | `083dd52109764d71` | 2026-12-15 23:38:59 |
| `references/legacy-arm-linux-notes.md` | 4,372 | `7a1a97264d76732a` | 2026-12-15 18:20:32 |
| `templates/fbdev_evdev_probe.c` | 5,456 | `2a111d4f7df7e909` | 2026-12-15 18:20:47 |
| **total** | **37,254** | | |

Byte-identity was verified with `sha256sum` on both copies after `cp -a`; all four
matched. Full hashes and the publication note are in
`reports/skills/embedded-linux-arm-probing/PUBLICATION.md`.

**Omissions: none.** No file, section or line was removed, and no text was
redacted — because the secret scan (§4) found nothing that needed it.

## 2. Provenance, usage and patch counts

| Fact | Value | Source |
|---|---|---|
| Created | 2026-12-15T17:20:32Z | `.usage.json` → `created_by: "agent"` |
| Skill size on disk | 20,527 B (SKILL.md), 37,254 B (whole directory) | `stat` |
| Recorded patches | **19** | `.usage.json` → `patch_count: 19` |
| Ledger entries for this skill | **20** | `.curator_ledger.jsonl` |
| …of which `create` | 1 | ledger |
| …of which `write_file` | 2 | ledger |
| …of which `patch` | 17 | ledger |
| Views / uses | 4 / 4 | `.usage.json` |
| Last patched / used | 2026-12-15T22:50:33Z / 22:50:06Z | `.usage.json` |
| Present in `.bundled_manifest` | no — this is the only non-bundled skill | TASK-016 audit |

One small discrepancy, stated rather than smoothed over: `usage.json` claims 19
patches while the ledger holds 17 `patch` entries for this skill (plus 1 `create`
and 2 `write_file`). The most likely explanation is that the initial creation write
was counted as a patch, but I cannot prove which accounting is authoritative —
the ledger is append-only and the counter is derived. Either way the scale is
right: **seventeen to nineteen recorded updates during one project's tasks.**

All entries carry `evidence.session_id` pointing at this project's session, so the
provenance is not in doubt: every line of this skill came out of the YP-G70 work.

## 3. Changes since the TASK-016 audit

**None.** The audit recorded `SKILL.md` at 20,527 B, mtime 2026-12-15 23:50,
`patch_count: 19`; today it is 20,527 B, mtime 2026-12-15 23:50:33, patch_count 19,
and the sha256 is unchanged. No task since TASK-016 wrote to it, which is also what
the ledger's last entry (22:50:33Z) implies.

## 4. Publication safety scan

Patterns scanned across all four files: 16-hex device serials, IPv4 addresses, MAC
addresses, token/secret/password/key assignments, private-key headers, e-mail
addresses, `/home/<user>` paths, and URLs with embedded credentials.

| Pattern | Hits | Assessment |
|---|---|---|
| 16-hex serial | 0 | — |
| IPv4 | 1 | false positive: the kernel version `2.6.35.7` |
| MAC address | 0 | — |
| token/secret/password/key assignment | 0 | — |
| private key header | 0 | — |
| e-mail | 0 | — |
| `/home/<user>` path | 0 | — |
| URL with credentials | 0 | — |

The skill talks about the device class, not about this specific unit: no serial
number, no broker address, no Wi-Fi credentials, no SSH keys, no personal names.
It is safe to publish as-is.

Deliberately **not** published: the contents of `~/.hermes/memories/*` (summarised
only, in the TASK-016 audit), the tool-call history, and any credentials or
environment files.

## 5. Device-specific versus transferable

The skill mixes two very different kinds of knowledge. Splitting it matters,
because a transferable rule is worth keeping and a device fact is worth dating.

### Transferable (would help on the next ARM/Android target)

| Rule | Why it generalises |
|---|---|
| Static linking first; no `ld-linux.so` on Android | true of every bionic target |
| Deploy only to a writable non-system dir, `chmod 755`, shell uid | the safe default anywhere |
| Never report a physical observation as verified; label VERIFIED / HUMAN VALIDATION REQUIRED / FAILED / NOT TESTED | process rule, device-independent |
| An unanswered safety gate is a NO, not consent | process rule |
| Choose the libc by measurement, not by documented minimum kernel | toolchain specs are build-time assumptions |
| Probe with binaries, not shell one-liners, and batch the cycle | old toolboxes are all partially installed |
| Decode touch from **observed events**, never from advertised capabilities | a general evdev lesson |
| Size `EVIOCGBIT` buffers to the highest bit queried | arithmetic, always true |
| Verify rendering by reading the buffer back | general |
| Binary dumps never through `adb shell` (CRLF mangling) | general for `adb shell` on old images |
| Never publish from inside an MQTT-C callback (non-recursive client mutex) | library fact |
| Keep the GUI thread off the socket; two bounded queues | architecture rule |
| Replay traces need a `@sleep` directive, not real sleeps | test-design rule |
| Report shape, commit-id-in-second-commit trick, branch/push/no-merge | workflow rule |

### Device-specific (true for this YP-G70 / S5PC110 / Android 2.3.6 class)

| Fact | Scope |
|---|---|
| `/dev/graphics/fb0` instead of `/dev/fb0`; `fb1..fb4` unconfigured | Samsung s3cfb images |
| 480×800 visible, 480×1600 virtual, `line_length` 1920, BGRA, 38-row status bar | this panel |
| 6.5 ms isolated / 14–16 ms sustained full-frame copy; 5 Hz ≈ +6 % CPU | this SoC |
| `kill -TERM` silently ignored; `rm -f` rejected; `grep`/`sed`/`head`/`uname` absent | this toolbox build |
| `opendir("/proc")` → `EINVAL` under static glibc 2.43 | this kernel/glibc pair |
| OM[5:4] straps, 96 KB SRAM BL1, `params_phys 0x30000100`, `sys_ni_syscall` aliasing | S5PC110 / 2.6.35 venturi |
| BCM4329 firmware path `/vendor/firmware/fw_bcm4329.bin` | this device |
| `dumpsys power` field names (`mPowerState`, `mScreenOffDelay`) | Android 2.3 |
| Montserrat fonts ASCII-only, so an en dash renders as nothing | LVGL 9 + bundled fonts |

The device-specific half is the majority by line count, which is expected for a
skill grown from one machine — but it is also the half that will age worst.

## 6. Contradictions and obsolete advice

Found by reading the published copy against what later tasks established. **Not
fixed**, because the task forbids modifying the skill during the review; this is
the input for a later rewrite.

1. **Snapshot-restore on exit vs. "never restore".** §7 offers "a snapshot of the
   visible buffer restored at exit (stale but complete)" as a cheap non-root fix.
   TASK-014 later decided the opposite and documented it as the design: nothing is
   restored on exit, because restoring fights the compositor and reintroduces stale
   content; Home is the accepted recovery. The skill still presents the rejected
   option first, with no note that it was tried and dropped.
2. **"PIL has no `raw`/`BGRA` decoder".** §6 tells the reader to convert pixels by
   hand. On the current host PIL 13.0.0 is installed and
   `Image.frombytes('RGBA', size, raw, 'raw', 'BGRA')` worked for every framebuffer
   conversion in TASK-014…016. The manual path is still a valid fallback, but the
   claim as written is false today, and `tools/raw_to_png.py`'s docstring repeats
   it.
3. **`input keyevent 3` as a redraw nudge.** §7 recommends it, while the project's
   standing constraints forbid the agent from injecting input (TASK-004 and every
   task since). It is acceptable only as a *human* step; the skill does not say so.
4. **"Put the topic namespace in one format constant".** §20 is right for a test
   harness, but TASK-017 replaces hard-coded wiring with a runtime configuration
   file, so this becomes "one format constant **in the shipped example**, validated
   config in general". As written it reads as an architecture rule against
   configurability.
5. **Numbering is broken.** Sections run `0,1,2,3,4,5,6,6b,7,9,20,8b`: 8 and 10–19
   are missing, `8b` sits after `20`, and "Boot chain and firmware (moved)" is
   placed *above* "When to Use", before the reader knows what the skill is for. A
   moved-section stub at the top of the file is a poor landing place.
6. **`version: 1.0.0` after 19 patches** — the front matter version was never
   bumped, so it conveys nothing.
7. **Duplication between §5 and §9** (touch decoding vs. boundary release) and
   between §6 and §7 (readback claims): the same rule appears twice with slightly
   different wording, which is how the two eventually drift apart.
8. **Unsupported claim carried as fact.** §9 says the blit is "contention bound
   with scan-out and the compositor, not bandwidth bound" — plausible and measured
   *timing* supports a difference between isolated and sustained copies, but the
   causal claim was never isolated experimentally. Should be phrased as a
   hypothesis.

## 7. Assessment

| Dimension | Verdict |
|---|---|
| Accuracy of device facts | high — each was measured on the unit and matches the reports |
| Transferability | mixed: process rules transfer, platform specifics do not |
| Structure | poor at the top (moved stub first, broken numbering, `8b` after `20`) |
| Freshness | two claims are demonstrably stale (§6 items 1–3) |
| Safety content | good: fail-closed discipline, evidence labelling, no secrets |
| Size | 37 KB total, with the two references carrying the depth — the right shape |

Recommended next step (for a future task, not this one): a rewrite that keeps the
transferable half as the spine, moves every device fact into a dated "S5PC110 /
Android 2.3.6" reference, deletes the moved-section stub, renumbers 0…n, and
corrects the three stale claims with a note on what replaced them.

## 8. What this review did and did not do

- **Did:** copy the skill verbatim, hash it, scan it for secrets and personal
  data, read it end to end, compare it against the reports from TASK-007…016, and
  record provenance, counts and discrepancies.
- **Did not:** modify, rename, archive or delete the skill; touch memory; publish
  memory contents, credentials or unrelated personal data; run any curator or
  consolidation action.
