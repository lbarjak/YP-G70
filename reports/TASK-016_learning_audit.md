# TASK-016 A – Learning Audit

- **Task ID:** TASK-016, part A
- **Role:** Hermes Agent (audit, documentation)
- **Date:** 2026-12-16, inspection at 11:03–11:15 CET
- **Repository:** https://github.com/lbarjak/YP-G70
- **Method:** read-only local inspection of `~/.hermes/` (skills tree, bundled
  manifest, usage ledger, curator ledger and state, memory files, cron, session
  storage) plus the repository's own documentation. No skill was created, patched
  or deleted for this audit, no memory was written, and the session was not reset.

**Sanitisation:** this report contains names, file sizes, timestamps, counts and
short topical summaries only. No tokens, credentials, unrelated personal data or
raw memory dumps. Memory entries are paraphrased, not quoted verbatim.

## 1. Skills on disk

| Metric | Value |
|---|---|
| Skills (`SKILL.md` files) | **44** |
| Category directories under `~/.hermes/skills/` | 15 |
| Listed in `.bundled_manifest` (name:md5 pairs) | **43** |
| On disk but **not** bundled | **1** — `embedded-linux-arm-probing` |
| Bundled but missing on disk | none |
| Bundle install time (mtimes) | 2026-12-15 17:21 |

The bundled set spans Apple apps, autonomous agents, creative, DevOps, email,
media, note-taking, productivity, research, social media and software
development. All 43 carry the same install timestamp, which is what distinguishes
them from anything learned afterwards.

### Origin classification

| Origin | Count | Evidence |
|---|---|---|
| **Preinstalled (bundled)** | 43 | present in `.bundled_manifest` with a content hash; mtime 2026-12-15 17:21 |
| **Learned (agent-created)** | 1 | `.usage.json` → `created_by: "agent"`, `created_at 2026-12-15T17:20:32Z`; absent from the manifest |
| **Bundled but patched** | 1 | `blocked-page-recovery`, `patch_count: 1`, patched 2026-12-15T21:55Z |
| **Repository documentation (not skills)** | 45 tracked `.md` files | `docs/` 9 files (56,151 B), `reports/` 18 files (261,805 B), `tasks/` 15 specs, plus README/rules |

No `SKILL.md` lives inside the project repository — skills and project docs are
separate stores, and nothing in the repo depends on a skill file.

## 2. Actual use, not just existence

`~/.hermes/skills/.usage.json` tracks view/use/patch counters. Only three skills
have any recorded activity:

| Skill | created_by | views | uses | patches | last used |
|---|---|---|---|---|---|
| `embedded-linux-arm-probing` | agent | 4 | 4 | 19 | 2026-12-15T22:50Z |
| `blocked-page-recovery` | (bundled) | 1 | 1 | 1 | 2026-12-15T21:51Z |
| `github` | (bundled) | 1 | 1 | 0 | 2026-12-15T17:12Z |

The other 41 skills show no counters at all, i.e. they were never loaded in this
profile. That is the honest reading of "actual use from available logs": one
learned skill carried almost all of the reuse, one bundled skill was consulted
once for a blocked page, and `github` once for repository operations.

## 3. How the learning happened — ledger evidence

`~/.hermes/skills/.curator_ledger.jsonl`: **21 entries**, 12,619 B, spanning
2026-12-15T17:20:32Z → 22:50:33Z.

| Action | Count | Actor breakdown |
|---|---|---|
| `create` | 1 | curator 1 |
| `write_file` | 2 | curator 2 |
| `patch` | 18 | **agent 14**, curator 4 |

| Skill | Entries |
|---|---|
| `embedded-linux-arm-probing` | 20 |
| `blocked-page-recovery` | 1 |

Every entry carries `evidence.session_id` pointing at this project's session, so
all of this learning is traceable to the YP-G70 work rather than to some other
task.

**Important distinction.** `~/.hermes/skills/.curator_state` reports
`run_count: 0` and the note *"deferred first run — curator seeded, will run after
one interval"*. So the seven `curator`-actor entries are the skill-management
pipeline recording the calls, **not** a scheduled autonomous curator pass. Nothing
in this profile has yet been reorganised by the background curator. The fourteen
`agent` entries are updates the implementation agent wrote while doing the tasks.

So the accurate answer to "was anything learned autonomously?" is: **yes, in the
bounded sense** — the agent created one skill and repeatedly extended it during
task work without a human asking for each individual edit; **no, in the stronger
sense** — no independent curator run, no self-scheduled consolidation, and no
skill was created outside a task's scope.

## 4. Persistent memory

| File | Size | Entries | Last modified |
|---|---|---|---|
| `~/.hermes/memories/USER.md` | 478 B | 3 | 2026-12-15 23:50 |
| `~/.hermes/memories/MEMORY.md` | 298 B | 1 | 2026-12-15 23:50 |

Sanitised summary of what they hold:

- **USER.md** — the user owns this project and writes task specs as
  `tasks/TASK-NNN.md`; validates hardware physically himself and delegates
  architecture/review; writes to Hermes in Hungarian and expects deliverables in
  English; expects every task to end with an exact `KÉSZ`/`ELAKADT` line after the
  report is pushed.
- **MEMORY.md** — one environment fact: which MMC channels the eMMC, the microSD
  slot and the SDIO Wi-Fi sit on, and the rule to resolve channels through
  `/sys/class/mmc_host` rather than by block-device index.

Both files are small and entirely project/environment related. There is no
credential, no token, no unrelated personal data, and no raw conversation content
in either.

## 5. Scheduled work

| Item | State |
|---|---|
| `~/.hermes/cron/` job definitions | **none** (no job files present) |
| `cron/executions.db` | 24,576 B, mtime 2026-12-15 18:08 |
| ticker heartbeat | current (2026-12-16 11:05) — the scheduler is alive with no jobs |
| `cron/output/` | empty |

No recurring task has been created in this profile, so nothing runs unattended.

## 6. Current context usage and what survives a fresh session

| Question | Answer | Evidence |
|---|---|---|
| Exact token usage of this context | **unavailable** | no supported local counter; the CLI does not persist it to disk |
| Where the live conversation lives | in memory only | `~/.hermes/sessions/` is empty |
| On-disk traces of this session | pruned tool outputs | `~/.hermes/cache/pruned/`: 591 files, 0.7 MB |
| Session resets performed for this audit | **none** | as required by the task |

**Survives a fresh session:** the 44 skills (43 bundled + 1 learned), both memory
files, the repository itself (docs, reports, tasks, code), and the git history.
**Does not survive:** this conversation's context, the reasoning that produced it,
and anything only written to `build/` (gitignored artifacts).

That asymmetry is the practical point: durable value has to be in a skill, a
memory entry, a document or a commit — everything else is lost at the next
session.

## 7. Things the task asked me to mark explicitly

- **Unavailable evidence:** exact context/token accounting (§6); the curator's
  history before 2026-12-15T17:11Z (state says it was seeded then, and the ledger
  starts at 17:20); the contents of the empty sessions directory.
- **Not done, deliberately:** no skill created, patched or deleted for this audit;
  no memory write; no session reset; no curator run triggered.
- **One correction to my own first pass:** an early comparison script reported
  that *every* skill was missing from the bundled manifest. That was a bug in my
  matcher (the manifest format is `name:md5`), not a property of the store. The
  corrected comparison is the one in §1: exactly one skill is not bundled.

## 8. Conclusions

1. The store is 44 skills: 43 preinstalled, one learned, one bundled skill patched
   once. There are no orphans and no unlisted extras.
2. Reuse is concentrated: one learned skill absorbed 19 patches and nearly all
   recorded use; the other 42 bundled skills have never been loaded in this
   profile.
3. All learning is traceable to this project's session, and all of it was written
   during task work. The background curator has never run, so no consolidation or
   pruning by an independent process has occurred.
4. Memory is minimal and project-scoped (776 B across two files), which is
   appropriate: procedures belong in skills, and the memory budget is small.
5. Nothing scheduled, nothing unattended, and no secrets anywhere in the audit
   surface described here.
