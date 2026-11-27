# Ecopunk Runtime — Canonical Work Registry

**Owner:** Architecture & Program Coordination (records); all domains (propose updates)
**Purpose:** The authoritative record of *accepted current project reality* — what work exists, what state it is in, what evidence supports that state, what is NOW / NEXT / LATER, what is blocked, and how durable it is in source control.
**Last reconciled:** 2026-10-06 (first-two-scene durability closure — see [`../reviews/first-two-scene-milestone-durability-closure-report.md`](../reviews/first-two-scene-milestone-durability-closure-report.md)); initial population 2026-10-05 ([`../reviews/work-registry-protocol-implementation-report.md`](../reviews/work-registry-protocol-implementation-report.md))

> **Plans describe intent. Reports describe evidence. The Work Registry describes accepted current reality.**
>
> **Status is evidence-derived, never conversation-derived.** Absence of an acceptance/evidence artifact means absence of proof. Never infer completion from elapsed time, authorization, or a generated prompt.

This is not a roadmap. Planned sequence lives in the [Master Roadmap](../Ecopunk-HUD-System-Master-Roadmap.md); approved decisions live in the [Decision Log](Decision-Log-v3.md). Ownership of project truth, conflict precedence, and the return-from-hiatus rule are defined in [Architecture Governance](01-architecture-governance.md#project-state-and-work-registry). Session-close reporting is defined in the [Cross-Domain Handoff Protocol](02-cross-domain-handoff-protocol.md#session-close-report).

---

# Project Frontier

```text
Current Phase:
Roadmap Phase 7 — Integrate the Second Scene and Prove Scene Switching.
Technically accepted 2026-10-06; durability closure in progress.

Last Architecture-Accepted Milestone:
First two-scene milestone — Blob ↔ Temporal in-process switching, 20 cycles
on the production stack (RT-003, RT-002; TEMP-004 and FX-004 VERIFIED).
Record: Architecture-Acceptance-First-Two-Scene-Milestone.md (2026-10-06).

Furthest Implemented Milestone:
Same — commits 59c24f4 (RT-003) and 597ee65 (TEMP-004 + RT-002 harness),
2026-10-05/06, on blueprint-emergence-updates. NOT YET PUSHED.

Furthest Verified Milestone:
RT-002 rerun after TEMP-004 — 20/20 cycles, 115,726 checks, 0 failures,
macOS desktop, 2026-10-05.

Next Architecture Gate:
DURABLE MILESTONE: push blueprint-emergence-updates (59c24f4, 597ee65, 6cefb46
+ the closure-reconciliation commit) to origin; Architecture then records the
durable milestone and RT-003 / RT-002 / TEMP-001 → CLOSED.

Current Blocking Uncertainty:
1. Raspberry Pi 3B+ feasibility — nothing has ever been built or measured on
   Pi hardware (PI-001).
2. Original Architecture ruling documents for RT-003 / TEMP-004 were never
   saved as files; their relayed decision text is now recorded verbatim in
   Architecture-Rulings-Relay-First-Two-Scene-Milestone.md (ARCH-003).

Current NOW Item:
First-two-scene durability: push (closure docs committed in 6cefb46; owner
commits the reconciliation follow-up and pushes — agents are prohibited from
Git mutation by .claude/CLAUDE.md).
```

---

# Registry Rules

## Lifecycle

```text
BACKLOG → READY → AUTHORIZED → IN_PROGRESS → IMPLEMENTED → VERIFIED → ACCEPTED → CLOSED

Side/terminal: BLOCKED · DEFERRED · SUPERSEDED · CANCELLED
```

| Status | Meaning |
|---|---|
| `BACKLOG` | Known work, not yet actionable. |
| `READY` | Scope and prerequisites understood enough to begin. |
| `AUTHORIZED` | The required owner / Architecture gate approved implementation. |
| `IN_PROGRESS` | Implementation or evidence gathering underway. |
| `IMPLEMENTED` | Repository change reported present; verification may remain. |
| `VERIFIED` | Required tests / runtime evidence passed. |
| `ACCEPTED` | Responsible domain (or Architecture, for Architecture-gated work) reviewed and accepted the evidence. |
| `CLOSED` | Accepted **and** required documentation / durability / source-control gates complete. |
| `BLOCKED` | Cannot proceed because a named dependency or gate is unmet. |
| `DEFERRED` | Intentionally postponed. |
| `SUPERSEDED` | A later decision made this work obsolete. |
| `CANCELLED` | Intentionally abandoned. |
| `UNKNOWN` | *Reconciliation placeholder, not a lifecycle state.* Current state cannot be determined from available evidence. Must name what evidence would resolve it. |

Work not requiring an Architecture gate may skip `AUTHORIZED` once its domain manager has approved it. No other step may be skipped.

## Evidence-derived status

| Event | Maximum resulting status |
|---|---|
| "We should do X" | `BACKLOG` / `READY` |
| "Architecture authorizes X" | `AUTHORIZED` |
| A coding-agent prompt was generated | **No change** |
| Coding agent reports code changed | `IMPLEMENTED` |
| Required tests / runtime proof pass | `VERIFIED` |
| Domain manager accepts evidence (no Architecture gate) | `ACCEPTED` |
| Architecture accepts milestone (Architecture-gated) | `ACCEPTED` |
| Acceptance + docs + required durability/source-control complete | `CLOSED` |

The last generated prompt is never proof of current state.

## Gates

When one status is too coarse, an item's gates are tracked in the [Gate Matrix](#gate-matrix):

`Implementation` · `Desktop Verification` · `Integration Verification` · `Architecture Acceptance` · `Pi Verification` · `Documentation` · `Source Control`

Allowed values: `NOT_STARTED` · `PENDING` · `PASS` · `FAIL` · `NOT_REQUIRED` · `UNKNOWN`

`Documentation: PENDING` is used when the acceptance or evidence artifact that justifies a status exists only outside the repository (e.g. a chat or `~/Downloads`), or a shared doc still contradicts the accepted state.

## Source State

| Value | Meaning |
|---|---|
| `UNTRACKED` | Exists only outside Git (local files, `~/Downloads`, chat). |
| `WORKTREE_ONLY` | In the working tree but not committed. |
| `COMMITTED` | In a commit on a branch. State the branch and whether it is pushed. |
| `MERGED` | Merged into the designated integration branch. |
| `RELEASED` | Part of a deployed / tagged release. |
| `NOT_APPLICABLE` | No repository artifact is involved. |
| `UNKNOWN` | Not determinable from evidence. |

- `IMPLEMENTED` does not imply `COMMITTED`; `VERIFIED` does not imply `MERGED`.
- Architecture must not treat required work as durable while it is `UNTRACKED` or `WORKTREE_ONLY`.
- An item may state the durability its dependents require (`Required Durability:`). **Interim default** until BUILD-001 is decided: `COMMITTED` on a branch pushed to `origin`.

**Current repository fact (2026-10-06, re-verified after the owner's commit):** all committed work lives on `blueprint-emergence-updates`. `origin/blueprint-emergence-updates` is still at `d25cc13`. Local is **3 commits ahead and unpushed**:
- `59c24f4` (RT-003);
- `597ee65` (TEMP-004 + RT-002);
- `6cefb46` "document status and pi build", 2026-10-06 09:37. It contains the first-two-scene closure documents (registry, acceptance record, rulings relay, two imported specs, closure report) **and** the Raspberry Pi pipeline's `sketches/experience_runtime/config.make` Linux linker branch.

The working tree was clean at verification, with no stashes. Local `main` and `initial-draft` are at `e12b39b` and have never been pushed. No integration branch is designated, so no item is `MERGED` — see BUILD-001.

## Work IDs

`<DOMAIN>-<###>`, never reused, never renumbered. Prefixes: `ARCH` · `BUILD` · `RT` · `HUD` · `ART` · `VIDEO` · `FX` · `PI` · `BLOB` · `TEMP` · `BLUE` · `CONTOUR` · `FRAG` · `QUAD`. A superseded item keeps its ID with status `SUPERSEDED` and a pointer to its replacement.

Off-repo evidence is cited as `OFF-REPO: ~/Downloads/<file>` and is never sufficient for `CLOSED`.

---

# NOW / NEXT / LATER

## Project-wide

| | Items |
|---|---|
| **NOW** | First-two-scene durability: commit + push `blueprint-emergence-updates` → RT-003 / RT-002 `CLOSED` |
| **NEXT** | PI-001 Pi build + baseline · ARCH-003 import off-repo evidence · BUILD-001 integration-branch policy · TEMP-004 acceptance · BLUE-001 planning |
| **LATER** | PI-002/PI-003 Pi measurements · TEMP-005 Temporal shutdown release · HUD Blueprint / Skin Package freeze (HUD-004, HUD-006) · remaining scene migrations · Dark Moss and remaining skins |

## Per domain

| Domain | NOW | NEXT | LATER |
|---|---|---|---|
| Architecture & Program Coordination | First-two-scene durability → CLOSED | ARCH-002 accept protocol · ARCH-003 · BUILD-001 | ARCH-004 doc reconciliation |
| ExperienceRuntime & SceneManager | — (RT-003 / RT-002 accepted; awaiting push) | Scene #3 hosting (BLUE-001) | — |
| HUD Runtime & Validation Studio | — | HUD-003 profile binding · HUD-002 domain acceptance | HUD-004 · HUD-005 · HUD-006 |
| Shared Video Playback | — | — | VIDEO-003 retire compatibility paths · VIDEO-004 media-load stalls (owner TBD) |
| Shared Effects & Shader Debugger | — | FX-004 domain acceptance | — |
| Raspberry Pi Runtime & Performance | PI-001 | PI-002 · PI-003 | Quality profiles, thermal soak |
| HUD Art Pipeline & Skin Production | HUD-004 (locate state) | — | ART-001 · ART-002 · ART-003 |
| Blob Scene Migration | BLOB-002 durability (commit + push, Pi evidence in-repo) → CLOSED | BLOB-003 detector hot path | — |
| Temporal Fields Scene Migration | — | TEMP-004 domain acceptance | TEMP-005 · TEMP-003 (deferred) |
| Blueprint Emergence Scene Migration | — | BLUE-001 planning (RT-002 accepted) | — |
| Contour Portrait Scene Migration | — | — | CONTOUR-001 |
| Fragment Trail Scene Migration | — | — | FRAG-001 |
| Quadrant Crosshair Scene Migration | — | — | QUAD-001 |

---

# Gate Matrix

`Impl` Implementation · `Desk` Desktop Verification · `Integ` Integration Verification · `Arch` Architecture Acceptance · `Pi` Pi Verification · `Docs` Documentation · `SC` Source Control

| ID | Status | Impl | Desk | Integ | Arch | Pi | Docs | SC |
|---|---|---|---|---|---|---|---|---|
| ARCH-001 | ACCEPTED | PASS | NOT_REQUIRED | NOT_REQUIRED | PASS | NOT_REQUIRED | PENDING | COMMITTED |
| ARCH-002 | IMPLEMENTED | PASS | NOT_REQUIRED | NOT_REQUIRED | PENDING | NOT_REQUIRED | PASS | COMMITTED |
| ARCH-003 | IN_PROGRESS | PASS | NOT_REQUIRED | NOT_REQUIRED | NOT_REQUIRED | NOT_REQUIRED | PASS | COMMITTED |
| ARCH-004 | READY | NOT_STARTED | NOT_REQUIRED | NOT_REQUIRED | PENDING | NOT_REQUIRED | NOT_STARTED | NOT_APPLICABLE |
| BUILD-001 | READY | NOT_STARTED | NOT_REQUIRED | NOT_REQUIRED | PENDING | NOT_REQUIRED | NOT_STARTED | NOT_APPLICABLE |
| RT-001 | ACCEPTED | PASS | PASS | PASS | PASS | NOT_STARTED | PENDING | COMMITTED |
| RT-002 | ACCEPTED | PASS | PASS | PASS | PASS | NOT_REQUIRED | PASS | COMMITTED |
| RT-003 | ACCEPTED | PASS | PASS | PASS | PASS | NOT_STARTED | PASS | COMMITTED |
| HUD-001 | ACCEPTED | PASS | PASS | PASS | PASS | NOT_STARTED | PASS | COMMITTED |
| HUD-002 | VERIFIED | PASS | PASS | UNKNOWN | NOT_REQUIRED | NOT_STARTED | PENDING | COMMITTED |
| HUD-003 | READY | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_REQUIRED | NOT_REQUIRED | NOT_STARTED | NOT_APPLICABLE |
| HUD-004 | UNKNOWN | UNKNOWN | NOT_REQUIRED | NOT_REQUIRED | PENDING | NOT_REQUIRED | UNKNOWN | UNKNOWN |
| HUD-005 | BACKLOG | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_APPLICABLE |
| HUD-006 | CLOSED | NOT_REQUIRED | NOT_REQUIRED | NOT_REQUIRED | PASS | NOT_REQUIRED | PASS | COMMITTED |
| ART-001 | BLOCKED | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_APPLICABLE |
| ART-002 | BACKLOG | NOT_STARTED | NOT_REQUIRED | NOT_REQUIRED | NOT_STARTED | NOT_REQUIRED | NOT_STARTED | NOT_APPLICABLE |
| ART-003 | BACKLOG | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_APPLICABLE |
| VIDEO-001 | ACCEPTED | PASS | PASS | PASS | PASS | NOT_STARTED | PASS | COMMITTED |
| VIDEO-002 | ACCEPTED | PASS | PASS | PASS | PASS | NOT_STARTED | PENDING | COMMITTED |
| VIDEO-003 | BACKLOG | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_REQUIRED | NOT_REQUIRED | NOT_STARTED | NOT_APPLICABLE |
| VIDEO-004 | BACKLOG | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_REQUIRED | NOT_STARTED | NOT_STARTED | NOT_APPLICABLE |
| FX-001 | ACCEPTED | PASS | PASS | PASS | PASS | NOT_STARTED | PASS | COMMITTED |
| FX-002 | ACCEPTED | PASS | PASS | NOT_REQUIRED | PASS | NOT_STARTED | UNKNOWN | COMMITTED |
| FX-003 | ACCEPTED | PASS | PASS | PASS | PASS | NOT_STARTED | PASS | COMMITTED |
| FX-004 | VERIFIED | NOT_REQUIRED | PASS | PASS | NOT_REQUIRED | NOT_REQUIRED | PASS | COMMITTED |
| BLOB-001 | ACCEPTED | PASS | PASS | PASS | PASS | NOT_STARTED | PENDING | COMMITTED |
| BLOB-002 | ACCEPTED | PASS | PASS | PASS | NOT_REQUIRED | PASS | PENDING | WORKTREE_ONLY |
| BLOB-003 | READY | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_REQUIRED | NOT_STARTED | NOT_STARTED | NOT_APPLICABLE |
| TEMP-001 | ACCEPTED | PASS | PASS | PASS | PASS | NOT_STARTED | PASS | COMMITTED |
| TEMP-002 | VERIFIED | PASS | PASS | NOT_REQUIRED | PENDING | NOT_REQUIRED | PENDING | COMMITTED |
| TEMP-003 | DEFERRED | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_REQUIRED | NOT_REQUIRED | NOT_STARTED | NOT_APPLICABLE |
| TEMP-004 | VERIFIED | PASS | PASS | PASS | NOT_REQUIRED | NOT_STARTED | PASS | COMMITTED |
| TEMP-005 | BACKLOG | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_REQUIRED | NOT_STARTED | NOT_STARTED | NOT_APPLICABLE |
| PI-001 | READY | NOT_STARTED | NOT_REQUIRED | NOT_REQUIRED | PENDING | NOT_STARTED | NOT_STARTED | NOT_APPLICABLE |
| PI-002 | BLOCKED | NOT_STARTED | NOT_REQUIRED | NOT_REQUIRED | PENDING | NOT_STARTED | NOT_STARTED | NOT_APPLICABLE |
| PI-003 | BLOCKED | NOT_STARTED | NOT_REQUIRED | NOT_REQUIRED | PENDING | NOT_STARTED | NOT_STARTED | NOT_APPLICABLE |
| PI-004 | IMPLEMENTED | PASS | PASS | PENDING | PENDING | PENDING | PENDING | WORKTREE_ONLY |
| PI-005 | IN_PROGRESS | NOT_REQUIRED | PENDING | PENDING | PENDING | PENDING | PENDING | WORKTREE_ONLY |
| BLUE-001 | BACKLOG | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_APPLICABLE |
| CONTOUR-001 | BACKLOG | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_APPLICABLE |
| FRAG-001 | BACKLOG | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_APPLICABLE |
| QUAD-001 | BACKLOG | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_STARTED | NOT_APPLICABLE |

---

# Work Items

## Architecture & Program Coordination

### ARCH-001 — Shared architecture and runtime contracts

Status: ACCEPTED
Owner: Architecture & Program Coordination
Architecture Gate: YES

Depends On:
- None

Current Evidence:
- [Scene-HUD-Contract-v1.md](Scene-HUD-Contract-v1.md), [01-architecture-governance.md](01-architecture-governance.md)
- [Decision-Log-v3.md](Decision-Log-v3.md) DEC-001 – DEC-018 (DEC-009 freezes the semantic slot model; DEC-012 the canonical HUD Blueprint policy)
- [../HUD-Semantic-Slot-Model-v1.md](../HUD-Semantic-Slot-Model-v1.md)

Next Gate:
None. Changes only through the contract-change process.

Next Action:
ARCH-004 — the slot-model and contract file headers still read "draft" / "ready for freeze"; the later DEC-009/DEC-012 decisions govern.

Blocked By:
None

Source State:
COMMITTED (`blueprint-emergence-updates`, pushed)

Last Updated:
2026-10-05

### ARCH-002 — Workspace-state protocol and Canonical Work Registry

Status: IMPLEMENTED
Owner: Architecture & Program Coordination
Architecture Gate: YES

Depends On:
- None

Current Evidence:
- This file; governance/handoff/chat-index updates
- [../reviews/work-registry-protocol-implementation-report.md](../reviews/work-registry-protocol-implementation-report.md)

Next Gate:
Architecture acceptance of the protocol.

Next Action:
Architecture reviews the protocol and the initial population; resolves the UNKNOWN items.

Blocked By:
None

Source State:
COMMITTED (`59c24f4`, `blueprint-emergence-updates`; not pushed)

Last Updated:
2026-10-06

### ARCH-003 — Bring off-repo Architecture evidence into the repository

Status: IN_PROGRESS
Owner: Architecture & Program Coordination
Architecture Gate: NO

Depends On:
- None

Current Evidence:
- **Imported 2026-10-06** (first-two-scene durability closure; copied unmodified, byte-identical to `~/Downloads`):
  - [temporal-production-migration-two-scene-runtime-acceptance-requirements.md](temporal-production-migration-two-scene-runtime-acceptance-requirements.md)
  - [blob-temporal-20-cycle-production-switching-acceptance.md](blob-temporal-20-cycle-production-switching-acceptance.md)
- **Recorded 2026-10-06:** the relayed decision text of the chat-only RT-003 authorization, RT-003 acceptance / RT-002 readiness, TEMP-004 authorization and RT-002 rerun instruction, in [Architecture-Rulings-Relay-First-Two-Scene-Milestone.md](Architecture-Rulings-Relay-First-Two-Scene-Milestone.md).
- The following accepted/authoritative artifacts still exist only in `~/Downloads` (UNTRACKED; outside the first-two-scene milestone scope): `experience-runtime-architecture-closure-review.md`, `blob-post-acceptance-hardening-architecture-handoff.md`, `shared-video-temporal-adapter-architecture-handoff.md`, `temporal-runtime-asset-reproducibility-architecture-handoff.md`, `temporal-pattern-vocabulary-architecture-handoff.md`, `Pre-Blob-Cross-Domain-Current-State-Baseline.md`, `Ecopunk-Architecture-Program-Coordination-Domain-Restart-Status-Report.md`, `experience-runtime-domain-restart-status-report.md`
- The "Shared Effect Knowledge v1 Freeze Specification" cited by the restart audit was not found in the repository or `~/Downloads`.
- Original documents never saved anywhere (only their relayed decision text survives — see the relay record above):
  - "Architecture Ruling — Blob + Temporal Stage B / RT-003 Authorization";
  - the TEMP-004 Architecture authorization;
  - the RT-003 ExperienceRuntime domain acceptance review (content never relayed; **not recoverable**).
- Resolved 2026-10-06: the first-two-scene acceptance grant is in-repo as [Architecture-Acceptance-First-Two-Scene-Milestone.md](Architecture-Acceptance-First-Two-Scene-Milestone.md) (full grant text appended from the second relay).

Next Gate:
None (documentation durability only).

Next Action:
Push `blueprint-emergence-updates`. Architecture decides whether the remaining `~/Downloads` artifacts above should be imported in a later pass. Architecture has ruled (2026-10-06) that the clearly labeled relay record is sufficient durable documentation for the missing original RT-003/TEMP-004 rulings, and that the unrecoverable RT-003 domain review is not a durability blocker.

Blocked By:
None

Source State:
COMMITTED (`6cefb46`, 2026-10-06 imports + relay record; **not pushed**); remaining items UNTRACKED

Last Updated:
2026-10-05

### ARCH-004 — Reconcile stale shared planning documents

Status: READY
Owner: Architecture & Program Coordination
Architecture Gate: YES

Depends On:
- ARCH-002 [IMPLEMENTED]

Current Evidence:
- Master Roadmap §3 "Current State" lists ExperienceRuntime, SceneManager, HudCompositor, shared video service, and the wireframe harness as "Not yet implemented"; all are ACCEPTED here.
- DEC-016 is headed "Approved / Frozen" but its Consequences text still describes the freeze as pending.
- `HUD-Semantic-Slot-Model-v1.md` header: "Architecture draft"; `Scene-HUD-Contract-v1.md` header: "Ready for freeze … pending final sign-off".
- `docs/blueprint_emergence_engineering_plan.md` (2026-06-22) §11 open questions all `_pending_`; seek-and-capture superseded by DEC-018.

Next Gate:
Architecture approves header/status-line corrections (no contract content changes).

Next Action:
Decide whether to annotate these docs with "superseded by / see registry" notes. Historical reports are not rewritten.

Blocked By:
None

Source State:
NOT_APPLICABLE

Last Updated:
2026-10-05

### BUILD-001 — Integration branch and merge policy

Status: READY
Owner: Architecture & Program Coordination
Architecture Gate: YES

Depends On:
- None

Current Evidence:
- `git branch -a -vv` (2026-10-05): `blueprint-emergence-updates` = `origin/blueprint-emergence-updates` = `d25cc13`; local `main` = `e12b39b` (2026-06-29), 14 commits behind, no `origin/main`.

Next Gate:
Architecture decision: integration branch, and whether `CLOSED` requires `MERGED`.

Next Action:
Decide the policy; until then the interim durability default (`COMMITTED`, pushed) applies.

Blocked By:
None

Source State:
NOT_APPLICABLE

Last Updated:
2026-10-05

## ExperienceRuntime & SceneManager

### RT-001 — ExperienceRuntime / SceneManager infrastructure

Status: ACCEPTED
Owner: ExperienceRuntime & SceneManager
Architecture Gate: YES

Depends On:
- ARCH-001 [ACCEPTED]

Current Evidence:
- [Architecture-Authorization-Temporal-Production-Scene-2.md](Architecture-Authorization-Temporal-Production-Scene-2.md) — "ExperienceRuntime infrastructure accepted"
- OFF-REPO: `~/Downloads/experience-runtime-architecture-closure-review.md` (recommended disposition: Accept)
- Code: `sketches/experience_runtime/src/ExperienceRuntime.*`, `SceneManager.*`

Next Gate:
None for infrastructure; Pi Verification via PI-001.

Next Action:
ARCH-003 — commit the closure review.

Blocked By:
None

Source State:
COMMITTED (`557edc3`, `d25cc13`; pushed)

Last Updated:
2026-10-05

### RT-002 — Blob ↔ Temporal 20-cycle production switching acceptance

Status: ACCEPTED
Owner: ExperienceRuntime & SceneManager
Architecture Gate: YES
Required Durability: COMMITTED, pushed to `origin` (interim default)

Depends On:
- BLOB-001 [ACCEPTED]
- TEMP-001 [ACCEPTED]
- RT-001 [ACCEPTED]
- RT-003 [ACCEPTED]
- TEMP-004 [VERIFIED]
- HUD-001 [ACCEPTED]

Current Evidence:
- [Architecture-Acceptance-First-Two-Scene-Milestone.md](Architecture-Acceptance-First-Two-Scene-Milestone.md) — "RT-002: ACCEPTED", "CONTRACT IMPACT: NONE", "DURABLE MILESTONE: PENDING" (2026-10-06)
- [../reviews/rt-002-rerun-after-temp004-report.md](../reviews/rt-002-rerun-after-temp004-report.md) — acceptance record (clean run B): 20/20 cycles, 115,726 checks, 0 failures; harness unchanged. Contaminated rerun 1 and clean run A are disclosed there.
- [../reviews/rt-002-blob-temporal-20-cycle-acceptance-report.md](../reviews/rt-002-blob-temporal-20-cycle-acceptance-report.md) — original run 4: 80,600 checks, 20 failures, all traced to TEMP-004 (historical)
- `sketches/experience_runtime/src/TwoSceneAcceptanceHarness.*` (`EXPERIENCE_RUNTIME_TWO_SCENE_ACCEPTANCE`, test-only); logs `docs/reviews/logs/rt002-*.log`; captures `docs/reviews/rt002-captures/`
- Governing specs (in-repo since 2026-10-06): [blob-temporal-20-cycle-production-switching-acceptance.md](blob-temporal-20-cycle-production-switching-acceptance.md), [temporal-production-migration-two-scene-runtime-acceptance-requirements.md](temporal-production-migration-two-scene-runtime-acceptance-requirements.md), [blob-temporal-blob-hud-acceptance-matrix.md](blob-temporal-blob-hud-acceptance-matrix.md); rerun instruction in [Architecture-Rulings-Relay-First-Two-Scene-Milestone.md](Architecture-Rulings-Relay-First-Two-Scene-Milestone.md) §4
- Pi Verification: **NOT_REQUIRED for this desktop acceptance** (Architecture, 2026-10-06). Pi behavior of the two-scene runtime remains open under PI-001/PI-002.

Next Gate:
CLOSED — once `597ee65` and this reconciliation are pushed to `origin`.

Next Action:
Repository owner commits the closure docs and pushes `blueprint-emergence-updates`; Architecture records CLOSED.

Blocked By:
None (durability action only)

Source State:
COMMITTED (`597ee65`, `blueprint-emergence-updates`; **not pushed**)

Last Updated:
2026-10-06

### RT-003 — Blob + Temporal in-process SceneManager switching

Status: ACCEPTED
Owner: ExperienceRuntime & SceneManager
Architecture Gate: YES
Required Durability: COMMITTED, pushed to `origin` (interim default)

Depends On:
- RT-001 [ACCEPTED]
- BLOB-001 [ACCEPTED]
- TEMP-001 [ACCEPTED]

Current Evidence:
- [Architecture-Acceptance-First-Two-Scene-Milestone.md](Architecture-Acceptance-First-Two-Scene-Milestone.md) — "RT-003: ACCEPTED" (2026-10-06)
- [../reviews/rt-003-blob-temporal-scenemanager-switching-report.md](../reviews/rt-003-blob-temporal-scenemanager-switching-report.md):
  - `scene_switch_controller_tests` 127/127;
  - `SceneSwitchHarness` 3 cycles, 5,351/5,351;
  - Blob lifecycle 895/895, Temporal lifecycle 295/295, all unit suites green;
  - no frozen-contract diff.
- Code: `sketches/experience_runtime/src/SceneManager.*`, `SceneSwitchController.h`, `ExperienceRuntime.*`, `SceneSwitchHarness.cpp`; logs `docs/reviews/logs/rt003-*.log`
- Domain Acceptance: PASS · Architecture Acceptance: PASS (Architecture, 2026-10-06). Authorization and acceptance decisions: [Architecture-Rulings-Relay-First-Two-Scene-Milestone.md](Architecture-Rulings-Relay-First-Two-Scene-Milestone.md) §1–§2. The RT-003 ExperienceRuntime domain review document itself is not recoverable (ARCH-003).

Next Gate:
CLOSED — once `59c24f4` is pushed to `origin`.

Next Action:
Same push as RT-002. Non-blocking follow-ups, not yet registered (not authorized):
- `Failed`-phase recovery policy;
- a scene-availability signal for the HUD scene controls. This one would need a contract proposal.

Blocked By:
None (durability action only)

Source State:
COMMITTED (`59c24f4`, `blueprint-emergence-updates`; **not pushed**)

Last Updated:
2026-10-06

## HUD Runtime & Validation Studio

### HUD-001 — HUD Runtime and canonical 1280×720 wireframe

Status: ACCEPTED
Owner: HUD Runtime & Validation Studio
Architecture Gate: YES

Depends On:
- ARCH-001 [ACCEPTED]

Current Evidence:
- [../reviews/hud-runtime-architecture-closure-review.md](../reviews/hud-runtime-architecture-closure-review.md) §30–31
- [../reviews/hud-final-narrow-closure-patch-report.md](../reviews/hud-final-narrow-closure-patch-report.md) — 1307/1307 checks
- [Architecture-Authorization-Temporal-Production-Scene-2.md](Architecture-Authorization-Temporal-Production-Scene-2.md) — "HUD Runtime infrastructure accepted"; DEC-017

Next Gate:
Pi Verification via PI-003.

Next Action:
None.

Blocked By:
None

Source State:
COMMITTED (`d25cc13`; pushed)

Last Updated:
2026-10-05

### HUD-002 — Temporal pattern vocabulary

Status: VERIFIED
Owner: HUD Runtime & Validation Studio
Architecture Gate: NO

Depends On:
- TEMP-001 [ACCEPTED]

Current Evidence:
- `shared/src/hud-compositor/HudVocabularyResolver.cpp` (Temporal pattern IDs, `d25cc13`)
- OFF-REPO: `~/Downloads/temporal-pattern-vocabulary-architecture-handoff.md` — all nine pattern IDs mapped, HUD tests green

Next Gate:
Domain acceptance by the HUD Runtime manager (not recorded).

Next Action:
HUD Runtime manager records acceptance or rejection.

Blocked By:
None

Source State:
COMMITTED (`d25cc13`; pushed)

Last Updated:
2026-10-05

### HUD-003 — Temporal HUD profile binding correction

Status: READY
Owner: HUD Runtime & Validation Studio
Architecture Gate: NO

Depends On:
- HUD-002 [VERIFIED]

Current Evidence:
- `shared/src/hud-compositor/HudPresentationProfile.cpp:213` binds `scene.temporal.metric.field_activity`, which production Temporal leaves absent
- `shared/src/hud-compositor-test/hud_presentation_tests.cpp:477` — `scene.temporal.metric.pattern` is not bound
- OFF-REPO: `~/Downloads/temporal-pattern-vocabulary-architecture-handoff.md` (presentation-profile mismatch section)

Next Gate:
Domain acceptance.

Next Action:
HUD Runtime manager writes a narrow binding-patch prompt. Escalate to Architecture only if a slot ID would change.

Blocked By:
None

Source State:
NOT_APPLICABLE

Last Updated:
2026-10-05

### HUD-004 — Skin Package Specification and Skin Loader contract

Status: UNKNOWN
Owner: HUD Art Pipeline & Skin Production (spec); HUD Runtime (loader contract)
Architecture Gate: YES

Depends On:
- HUD-001 [ACCEPTED]

Current Evidence:
- OFF-REPO (UNTRACKED): `~/Downloads/skin-package-loader-contract-v1-first-draft.md` — Skin Package Loader Contract v1, **first draft only**; not accepted or frozen. No Skin Package Specification v1 artifact located.
- OFF-REPO: restart audit §4 — "Skin Package Specification still in draft/freeze work"; `MediaViewportMesh` is the runtime clipping authority (no raster media mask).

Accepted sub-evidence — tools-only manifest validation foundation (does NOT complete HUD-004):
- Scope: OF-free, nonproduction `skin.json` parser/validator, shell-only fixture and headless tests in `tools/hud-skin-manifest/`. Compiled by no openFrameworks app (not `experience_runtime`, not Validation Studio, not any `shared/src` sweep).
- Acceptance: [Architecture-Acceptance-HUD-Skin-Manifest-Final-Schema-Alignment.md](Architecture-Acceptance-HUD-Skin-Manifest-Final-Schema-Alignment.md) — **ACCEPTED — Bounded tools-only implementation** (verbatim relay record, 2026-10-08). Earlier increments: foundation provisionally accepted, then hardened, under `~/Downloads` artifacts (UNTRACKED) cited in that record.
- Verification (desktop, macOS, 2026-10-08, reported by coding agent): `make -f Makefile.tests test` 394/394, 0 warnings; ASan/UBSan `-Wpedantic` 394/394, 0 warnings, exit 0.
- Implements the Architecture-ruled schema subset only: explicit caller-supplied Blueprint ID/version (fail-closed `SKIN_POLICY_BLUEPRINT_UNSET`, no default); strict JSON; unknown fields/classes rejected; shell required; `coordinateSpace: "canvas"`; mandatory `expectedWidth` = 1280 and `expectedHeight` = 720 on every declared shell/decoration/emissive asset; `skinId`/`skinVersion` grammar; all `..` segments and all symlinks rejected; atlas temporarily rejected.
- Does NOT establish: Skin Package v1 freeze, canonical Blueprint compatibility (HUD-006), image decoding/alpha/dimension validity, atlas/icon roles, production loader (HUD-005), Studio parity, GPU residency, or any Pi evidence.
- Durability: COMMITTED in `4bc1be7` on `blueprint-emergence-updates`, **not pushed**. Not durable under the interim default (pushed to `origin`) until pushed.

Next Gate:
Architecture freeze review (Governance review checkpoint "Skin Package Spec").

Next Action:
HUD Art / HUD Runtime managers record the loader-contract draft's real state here (resolves UNKNOWN to IN_PROGRESS or BACKLOG). Separately, the authorized repository owner pushes `4bc1be7` when ready.

Blocked By:
None (evidence gap). Canonical Blueprint identity now frozen by HUD-006 / DEC-019 (`ecopunk-hud-blueprint` / `1`); the tools-only validator still takes it as an explicit caller input (no default), and any compatibility reconciliation is a separate, unauthorized proposal.

Source State:
UNKNOWN (overall item). Foundation sub-evidence: COMMITTED (`4bc1be7`, `blueprint-emergence-updates`; not pushed).

Last Updated:
2026-10-08

### HUD-005 — Skin Loader implementation

Status: BACKLOG
Owner: HUD Runtime & Validation Studio
Architecture Gate: YES

Depends On:
- HUD-004 [UNKNOWN]

Current Evidence:
- No skin-loader code in `shared/` or `sketches/` (searched 2026-10-05). Roadmap Phase 12.

Next Gate:
READY once HUD-004 is frozen.

Next Action:
None until HUD-004 resolves.

Blocked By:
HUD-004

Source State:
NOT_APPLICABLE

Last Updated:
2026-10-05

### HUD-006 — HUD Blueprint v1 freeze

Status: CLOSED
Owner: HUD Art Pipeline & Skin Production
Architecture Gate: YES

Depends On:
- HUD-001 [ACCEPTED]
- (HUD-004 and PI-003 released as HUD-006 prerequisites by the identity freeze record: Pi budgets do not gate the identity freeze, and HUD-004 remains a separate open item.)

Current Evidence:
- [Architecture-Freeze-HUD-006-Canonical-Blueprint-Identity-v1.md](Architecture-Freeze-HUD-006-Canonical-Blueprint-Identity-v1.md) — **APPROVED** 2026-10-08: `blueprintId` `ecopunk-hud-blueprint`, `blueprintVersion` `1`, exact-match compatibility; baseline 1280×720, 19 regions (`HudRegionCatalog.cpp`, `557edc3`; "20" is an erratum), geometry `hud-wireframe-bounds-v1.md` and wireframe typography `hud-typography-metrics-v1.md` (both `d25cc13`), `MediaViewportMesh` clipping; production `MinimalSlice` (13) is a permitted subset; region gaps are the v1 safe-area policy. Imported unmodified from `~/Downloads`. DEC-019.
- [Architecture-Acceptance-HUD-006-Blueprint-Construction-Crosswalk-v1.md](Architecture-Acceptance-HUD-006-Blueprint-Construction-Crosswalk-v1.md) — **ACCEPTED — REVIEW COMPLETE** (verbatim relay, 2026-10-08) of [HUD-006-Blueprint-Construction-Crosswalk-v1-Runtime-Reviewed.md](HUD-006-Blueprint-Construction-Crosswalk-v1-Runtime-Reviewed.md) as the authoritative HUD Art construction reference (imported unmodified; checked against source at `dfbe169` in the relay record).
- [../reviews/hud-006-hud-004-source-verification-report.md](../reviews/hud-006-hud-004-source-verification-report.md) — read-only source verification at `dfbe169` cited by the freeze record (no builds/tests run).
- DEC-012 (one canonical Blueprint policy) — now identified by DEC-019.
- Deferred, nonblocking: `universal.timing` inset/text-budget documentation.
- Not established: final skin typography, Skin Package v1 (HUD-004), production loader (HUD-005), Pi skin budgets, explicit active-binding configuration per profile.

Closure:
CLOSED 2026-10-08 at the repository owner's direction. Architecture acceptance (freeze record, crosswalk acceptance), documentation (DEC-019, filed records) and local commit `1e5334f` are complete. **The owner explicitly waived the interim push-to-`origin` durability default for this item**; the commit is local only. This waiver applies to HUD-006 alone and does not change the default for other items.

Next Gate:
None.

Next Action:
None for HUD-006. An optional validator compatibility reconciliation may be proposed separately; not authorized.

Blocked By:
None

Required Durability: COMMITTED (local) — owner waiver of the interim push default, HUD-006 only

Source State:
COMMITTED (`1e5334f`, `blueprint-emergence-updates`; not pushed — push waived by owner).

Last Updated:
2026-10-08

### OC-004 — Scene visual-activity production integration (HUD region #6)

Status: IMPLEMENTED
Owner: HUD Runtime / Scene Observability (implementation: ExperienceRuntime + HUD Runtime)
Architecture Gate: YES

Depends On:
- Orbit Console v0.1 `sceneColor` publication pattern (same runtime-owned immutable-snapshot seam).

Current Evidence:
- [../reviews/oc-004-visual-activity-production-integration.md](../reviews/oc-004-visual-activity-production-integration.md) — implementation report: inspection matrix, before/after data path, tests, desktop five-scene evidence, default-off verification, outstanding ROCK Pi qualification parameters.
- [../reviews/oc-004-scene-visual-activity-probe.md](../reviews/oc-004-scene-visual-activity-probe.md) section 6 — the contract baseline. Architecture directed implementation against it ("OC-004 Contract Confirmation and Resume Authorization", delivered in the implementing session); that directive is not a filed repository document, so no Architecture acceptance record exists in the repo for the contract itself.
- [../reviews/oc-004-desktop-transition-closure.md](../reviews/oc-004-desktop-transition-closure.md) — real five-scene transition run, generation invalidation, delayed-readback discards, gauge state consistency (CONDITIONAL PASS: completion-time generation check not reachable on the real path; one unreproduced hardening hazard reported).
- [../reviews/oc-004-static-boundary-correction.md](../reviews/oc-004-static-boundary-correction.md) — preventative static-boundary fix (immediate invalidation at static entry; pending observations cannot become Valid in a static interval); unit-tested and confirmed on the real runtime path (uncommitted).
- Desktop only. Production sampling is OFF by default (`EXPERIENCE_RUNTIME_SCENE_VISUAL_ACTIVITY` unset).
- Not established: any ROCK Pi / Pi 3B behavior; the OC-004 performance acceptance thresholds, Pi cadence and Pi stale-period constants (unspecified in the repository).

Next Gate:
Architecture supplies the Pi acceptance criteria (see the report, section 10); supervised hardware qualification; Architecture review of the implementation.

Next Action:
Architecture to specify the missing qualification parameters; none authorized for hardware yet.

Blocked By:
Pi acceptance thresholds / cadence / stale-period values (Architecture); supervised Pi session (operator).

Required Durability: COMMITTED

Source State:
UNCOMMITTED (working tree, `blueprint-emergence-updates` at `03b3bb2` plus concurrent changes).

Last Updated:
2026-11-05

## HUD Art Pipeline & Skin Production

### ART-001 — Dark Moss skin production

Status: BLOCKED
Owner: HUD Art Pipeline & Skin Production
Architecture Gate: YES

Depends On:
- HUD-006 [CLOSED]
- HUD-004 [UNKNOWN]
- PI-003 [BLOCKED]

Current Evidence:
- DEC-008; Roadmap Phase 13. No production assets in the repository.

Next Gate:
READY once Blueprint and Skin Package Spec are frozen and Pi budgets are measured.

Next Action:
None.

Blocked By:
HUD-006, HUD-004, PI-003

Source State:
NOT_APPLICABLE

Last Updated:
2026-10-05

### ART-002 — Art-production pipeline formalization

Status: BACKLOG
Owner: HUD Art Pipeline & Skin Production
Architecture Gate: YES

Depends On:
- ART-001 [BLOCKED]

Current Evidence:
- Roadmap Phase 14. No artifacts.

Next Gate:
READY after ART-001.

Next Action:
None.

Blocked By:
ART-001

Source State:
NOT_APPLICABLE

Last Updated:
2026-10-05

### ART-003 — Remaining four skins

Status: BACKLOG
Owner: HUD Art Pipeline & Skin Production
Architecture Gate: YES

Depends On:
- ART-002 [BACKLOG]

Current Evidence:
- DEC-008 (Bioluminescent Tech, Botanical Drafting, Sunlit Solarpunk Glass, Plywood + Marble); Roadmap Phase 15.

Next Gate:
READY after ART-002.

Next Action:
None.

Blocked By:
ART-002

Source State:
NOT_APPLICABLE

Last Updated:
2026-10-05

## Shared Video Playback

### VIDEO-001 — Canonical VideoPlaybackService

Status: ACCEPTED
Owner: Shared Video Playback
Architecture Gate: YES

Depends On:
- ARCH-001 [ACCEPTED]

Current Evidence:
- DEC-011, DEC-013
- [../shared-video-playback-system-implementation-report.md](../shared-video-playback-system-implementation-report.md), [../shared-video-playback-engineering-session-2-report.md](../shared-video-playback-engineering-session-2-report.md) — 240/240 checks

Next Gate:
Pi Verification via PI-001.

Next Action:
None.

Blocked By:
None

Source State:
COMMITTED (`557edc3`; pushed)

Last Updated:
2026-10-05

### VIDEO-002 — Temporal specialized playback-history adapter seam

Status: ACCEPTED
Owner: Shared Video Playback
Architecture Gate: YES

Depends On:
- VIDEO-001 [ACCEPTED]

Current Evidence:
- DEC-014; [Architecture-Authorization-Temporal-Production-Scene-2.md](Architecture-Authorization-Temporal-Production-Scene-2.md) — "Shared Video Temporal specialized adapter seam accepted"
- OFF-REPO: `~/Downloads/shared-video-temporal-adapter-architecture-handoff.md` — 38/38 real GL adapter self-test

Next Gate:
Pi Verification via PI-002 (dual-decoder cost).

Next Action:
ARCH-003 — commit the handoff.

Blocked By:
None

Source State:
COMMITTED (`d25cc13`; pushed)

Last Updated:
2026-10-05

### VIDEO-003 — Retire temporary media compatibility paths

Status: BACKLOG
Owner: Shared Video Playback
Architecture Gate: NO

Depends On:
- VIDEO-001 [ACCEPTED]

Current Evidence:
- DEC-011 ("scene-local media folders and symlinks are temporary compatibility paths only"); e.g. `sketches/blueprint_emergence/bin/data/media/` symlinks.

Next Gate:
READY once remaining scene migrations no longer use local media paths.

Next Action:
None.

Blocked By:
None

Source State:
NOT_APPLICABLE

Last Updated:
2026-10-05

### VIDEO-004 — Multi-second media-load stalls

Status: BACKLOG
Owner: TBD (Shared Video Playback / Raspberry Pi Runtime & Performance — separate workstream from Blob rendering)
Architecture Gate: NO

Depends On:
- VIDEO-001 [ACCEPTED]

Current Evidence:
- BLOB-002 prompt: multi-second media-load stalls observed on Pi, explicitly out of scope there.
- Desktop: one 656 ms stall at Blob lifecycle harness startup (BLOB-002 lifecycle log, 2026-10-06).

Next Gate:
READY once an owner is assigned.

Next Action:
Assign ownership.

Blocked By:
None

Source State:
NOT_APPLICABLE

Last Updated:
2026-10-07

## Shared Effects & Shader Debugger

### FX-001 — Canonical shared effect-activity transport

Status: ACCEPTED
Owner: Shared Effects & Shader Debugger
Architecture Gate: YES

Depends On:
- ARCH-001 [ACCEPTED]

Current Evidence:
- DEC-015; [../experience-runtime-final-shared-effects-seam-proof-report.md](../experience-runtime-final-shared-effects-seam-proof-report.md) — 47/47 checks
- [Architecture-Authorization-Temporal-Production-Scene-2.md](Architecture-Authorization-Temporal-Production-Scene-2.md) — "`TFEffectPicker` accepted as Temporal's canonical production effect-activity producer"

Next Gate:
None.

Next Action:
None.

Blocked By:
None

Source State:
COMMITTED (`d25cc13`; pushed)

Last Updated:
2026-10-05

### FX-002 — Shared Effect Knowledge v1 (frozen)

Status: ACCEPTED
Owner: Shared Effects & Shader Debugger
Architecture Gate: YES

Depends On:
- FX-001 [ACCEPTED]

Current Evidence:
- DEC-016 ("Approved / Frozen"); [../shared-effect-knowledge-schema-v1.md](../shared-effect-knowledge-schema-v1.md)
- `assets/shared/video-effects/knowledge/effect-knowledge-pack.json`

Next Gate:
None. Documentation gate UNKNOWN: the "Freeze Specification" cited by the restart audit could not be located.

Next Action:
ARCH-003 — locate and commit the Freeze Specification.

Blocked By:
None

Source State:
COMMITTED (`d25cc13`; pushed)

Last Updated:
2026-10-05

### FX-003 — Production selector / eligibility increment 2

Status: ACCEPTED
Owner: Shared Effects & Shader Debugger
Architecture Gate: YES

Depends On:
- FX-002 [ACCEPTED]

Current Evidence:
- [shared-effects-selector-increment-2-architecture-handoff.md](shared-effects-selector-increment-2-architecture-handoff.md) — "ACCEPTED WITH NON-BLOCKING LIVE-RUNTIME PROOF FOLLOW-UP"
- [../shared-effects-production-selector-eligibility-increment-2-report.md](../shared-effects-production-selector-eligibility-increment-2-report.md)

Next Gate:
None. Integration Verification PASS via FX-004 (2026-10-06).

Next Action:
None.

Blocked By:
None

Source State:
COMMITTED (`d25cc13`; pushed)

Last Updated:
2026-10-06

### FX-004 — Live authored-preset observation in Temporal

Status: VERIFIED
Owner: Shared Effects & Shader Debugger
Architecture Gate: NO

Depends On:
- TEMP-001 [ACCEPTED]

Current Evidence:
- [Architecture-Acceptance-First-Two-Scene-Milestone.md](Architecture-Acceptance-First-Two-Scene-Milestone.md) — "FX-004: VERIFIED" (2026-10-06)
- [../reviews/rt-002-rerun-after-temp004-report.md](../reviews/rt-002-rerun-after-temp004-report.md) — `preset.dither.20260809_172713_1` naturally selected, applied and rendered under ExperienceRuntime
- [Architecture-Authorization-Temporal-Production-Scene-2.md](Architecture-Authorization-Temporal-Production-Scene-2.md) — "desirable … not a migration gate"

Next Gate:
Domain acceptance (Shared Effects manager).

Next Action:
Shared Effects manager records acceptance.

Blocked By:
None

Source State:
COMMITTED (`597ee65` evidence; not pushed)

Last Updated:
2026-10-06

## Blob Scene Migration

### BLOB-001 — Blob as production scene #1

Status: ACCEPTED
Owner: Blob Scene Migration
Architecture Gate: YES

Depends On:
- RT-001 [ACCEPTED]
- HUD-001 [ACCEPTED]
- VIDEO-001 [ACCEPTED]

Current Evidence:
- [blob-scene-migration-first-production-scene-acceptance-review.md](blob-scene-migration-first-production-scene-acceptance-review.md) — initial disposition "REQUIRES NARROW BLOB PATCH"
- [../reviews/blob-first-production-acceptance-narrow-patch-report.md](../reviews/blob-first-production-acceptance-narrow-patch-report.md) — "PASS — READY FOR FINAL BLOB ACCEPTANCE REVIEW"
- [../reviews/blob-post-acceptance-hardening-report.md](../reviews/blob-post-acceptance-hardening-report.md); parity captures in `docs/reviews/blob-parity-captures*/`
- Acceptance recorded in [Architecture-Authorization-Temporal-Production-Scene-2.md](Architecture-Authorization-Temporal-Production-Scene-2.md) ("Blob accepted as production scene #1") and OFF-REPO `~/Downloads/blob-post-acceptance-hardening-architecture-handoff.md` ("KEEP BLOB ACCEPTED")

Next Gate:
CLOSED — needs the final acceptance record in the repository (ARCH-003) and the BUILD-001 durability rule.

Next Action:
ARCH-003.

Blocked By:
None

Source State:
COMMITTED (`557edc3`, `d25cc13`; pushed)

Last Updated:
2026-10-05

### BLOB-002 — Blob fragment renderer result-FBO / composite bypass

Status: ACCEPTED
Owner: Blob Scene Migration
Architecture Gate: NO (Architecture-authorized increment inside the existing renderer boundary; no contract change)

Depends On:
- BLOB-001 [ACCEPTED]

Current Evidence:
- `VideoRegionEffectRenderer::render()` draws the effect shader straight into the bound scene target when fragment alpha and `effectAmount` are both 1 (production default). Fading fragments and reduced `effectAmount` keep the 3-stage path. `scratchSourceFbo` is retained. The direct path is now canonical production behavior; `EXPERIENCE_RUNTIME_BLOB_RENDER_LEGACY=1` forces the 3-stage path, and `EXPERIENCE_RUNTIME_BLOB_RENDER_PROFILE=1` logs stage timing.
- Desktop, 2026-10-06: A/B pixel harness 1404/1404 (production effect near-identical; fades bit-identical), [../reviews/logs/blob-render-direct-output-ab-harness-2026-10-06.log](../reviews/logs/blob-render-direct-output-ab-harness-2026-10-06.log)
- Desktop regressions, 2026-10-06: Blob lifecycle 895/895, GL restoration pass, RT-003 switch 5,351/0, RT-002 80,600/0 (logs `../reviews/logs/blob-render-direct-output-*-2026-10-06.log`)
- Pi A/B (operator-run, 2026-10-07) and Blob-domain acceptance: OFF-REPO (chat). The Pi numbers are not yet recorded in the repository.

Next Gate:
CLOSED — needs the Pi before/after numbers and the acceptance recorded in-repo, and the change committed and pushed.

Next Action:
Record Pi A/B results in-repo; owner commits and pushes.

Blocked By:
None

Source State:
WORKTREE_ONLY (`blueprint-emergence-updates`, uncommitted)

Last Updated:
2026-10-07

### BLOB-003 — Blob detector hot-path investigation and optimization

Status: READY
Owner: Blob Scene Migration
Architecture Gate: NO

Depends On:
- BLOB-002 [ACCEPTED]

Current Evidence:
- Pi profiling cited in the BLOB-002 prompt: detector ~14–15 ms/frame; tracker/region update negligible.

Next Gate:
Domain authorization of a detector investigation prompt.

Next Action:
Blob manager scopes the detector investigation.

Blocked By:
None

Source State:
NOT_APPLICABLE

Last Updated:
2026-10-07

## Temporal Fields Scene Migration

### TEMP-001 — Temporal as production scene #2

Status: ACCEPTED
Owner: Temporal Fields Scene Migration
Architecture Gate: YES

Depends On:
- BLOB-001 [ACCEPTED]
- VIDEO-002 [ACCEPTED]
- FX-001 [ACCEPTED]
- TEMP-002 [VERIFIED]

Current Evidence:
- Acceptance: "TEMP-001: ACCEPTED" is an Architecture decision in the RT-003 authorization relay, now recorded in-repo verbatim in [Architecture-Rulings-Relay-First-Two-Scene-Milestone.md](Architecture-Rulings-Relay-First-Two-Scene-Milestone.md) §1 (Documentation gate PASS as of 2026-10-06; the original ruling document was never saved). The 2026-10-06 [first-two-scene acceptance](Architecture-Acceptance-First-Two-Scene-Milestone.md) of RT-002, which depends on TEMP-001, is consistent with it.
- Re-verified 2026-10-05: Temporal lifecycle harness 295/295 (`docs/reviews/logs/temporal-lifecycle-harness-2026-10-05.log`, `rt003-temporal-lifecycle-harness-2026-10-05.log`)
- [Architecture-Authorization-Temporal-Production-Scene-2.md](Architecture-Authorization-Temporal-Production-Scene-2.md) — AUTHORIZED; lists the 10 acceptance proofs
- [../temporal-production-scene-2-migration-report.md](../temporal-production-scene-2-migration-report.md) — real launch, 295/295 lifecycle/reactivation checks, semantic mapping 34/34, Release builds green (macOS, reported 2026-08-10; not re-run since)
- `sketches/experience_runtime/src/TemporalProductionScene.*`, `TemporalLifecycleHarness.*` in `d25cc13`
- OFF-REPO: restart audit — "Temporal manager recommended conditional acceptance … unconditional Architecture acceptance not safely proven"; its open condition was source-control persistence, now confirmed (see Source State)

Next Gate:
CLOSED — prepared. Architecture ruled (2026-10-06) the labeled relay record sufficient documentation; the relay is committed in `6cefb46`. The only outstanding condition is the push.

Next Action:
Repository owner pushes; Architecture records CLOSED.

Blocked By:
None

Source State:
COMMITTED (`d25cc13`, 2026-08-10; pushed to `origin/blueprint-emergence-updates`)

Last Updated:
2026-10-06

### TEMP-002 — Temporal runtime asset reproducibility

Status: VERIFIED
Owner: Temporal Fields Scene Migration
Architecture Gate: YES

Depends On:
- None

Current Evidence:
- `scripts/sync-temporal-runtime-assets.py`; canonical sources `sketches/temporal-fields/data/{shaders,backgrounds}/` (both first committed in `d25cc13`)
- `python3 scripts/sync-temporal-runtime-assets.py --check` on 2026-10-05: `temporal-fields` and `experience_runtime` "up to date", exit 0
- OFF-REPO: `~/Downloads/temporal-runtime-asset-reproducibility-architecture-handoff.md` — "PASS — FUNCTIONALLY CLOSED"; noted files "not yet committed" (written 09:07, superseded by commit `d25cc13` at 09:09 on 2026-08-10)

Next Gate:
Architecture acceptance (recommended in the handoff).

Next Action:
Architecture accepts with TEMP-001; ARCH-003 commits the handoff.

Blocked By:
None

Source State:
COMMITTED (`d25cc13`; pushed)

Last Updated:
2026-10-05

### TEMP-003 — `TFPresetTimeline` production extraction

Status: DEFERRED
Owner: Temporal Fields Scene Migration
Architecture Gate: NO

Depends On:
- TEMP-001 [ACCEPTED]

Current Evidence:
- OFF-REPO: restart audit — Architecture accepted omission of `TFPresetTimeline` from production v1 as non-blocking.

Next Gate:
None until reprioritized.

Next Action:
None.

Blocked By:
None

Source State:
NOT_APPLICABLE

Last Updated:
2026-10-05

### TEMP-004 — Temporal stale playhead invalidation

Status: VERIFIED
Owner: Temporal Fields Scene Migration
Architecture Gate: NO — Architecture authorized the work (relay: [Architecture-Rulings-Relay-First-Two-Scene-Milestone.md](Architecture-Rulings-Relay-First-Two-Scene-Milestone.md) §3) and on 2026-10-06 specified "Architecture Review: NOT REQUIRED" for its status

Depends On:
- TEMP-001 [ACCEPTED]
- VIDEO-002 [ACCEPTED]

Current Evidence:
- [Architecture-Acceptance-First-Two-Scene-Milestone.md](Architecture-Acceptance-First-Two-Scene-Milestone.md) — "TEMP-004: VERIFIED — FOCUSED + INTEGRATED" (2026-10-06)
- Focused: [../reviews/temp-004-temporal-stale-playhead-fix-report.md](../reviews/temp-004-temporal-stale-playhead-fix-report.md) — 139/139, 0 stale frames over 5 reactivations + 3 media changes; `docs/reviews/logs/temp004-*.log`
- Integrated: [../reviews/rt-002-rerun-after-temp004-report.md](../reviews/rt-002-rerun-after-temp004-report.md) — 0 stale playhead presentations, 0 `texture is not allocated` warnings across 20 Temporal activations
- Code: `shared/src/TimeOffsetVideoBuffer.{h,cpp}`, `sketches/temporal-fields/src/TFFragmentTransition.cpp`, `TFVideoAdapterSelfTest.*`. No public API change; DEC-014 unchanged.
- Focused Verification: PASS · Integration Verification: PASS · Architecture Review: NOT REQUIRED (Architecture, 2026-10-06). Status stays VERIFIED as granted; under the lifecycle, a non-Architecture-gated item moves to ACCEPTED only by domain-manager acceptance.

Next Gate:
Optional: Temporal domain-manager acceptance (→ ACCEPTED). Not required for the first-two-scene milestone.

Next Action:
Push `597ee65` (durability).

Blocked By:
None

Source State:
COMMITTED (`597ee65`, `blueprint-emergence-updates`; **not pushed**)

Last Updated:
2026-10-06

### TEMP-005 — Temporal `shutdown()` resource release

Status: BACKLOG
Owner: Temporal Fields Scene Migration
Architecture Gate: NO

Depends On:
- TEMP-001 [ACCEPTED]

Current Evidence:
- `TemporalSceneCore::shutdown()` releases nothing; the decoder and history live until destruction ([TEMP-004 report](../reviews/temp-004-temporal-stale-playhead-fix-report.md) §9 risk 1; [RT-002 report](../reviews/rt-002-blob-temporal-20-cycle-acceptance-report.md) Risk 2). Proposed by both reports; non-blocking for the two-scene milestone.

Next Gate:
READY once the Temporal manager scopes it.

Next Action:
None.

Blocked By:
None

Source State:
NOT_APPLICABLE

Last Updated:
2026-10-06

## Raspberry Pi Runtime & Performance

### PI-001 — Pi build, deployment path, and baseline profiling

Status: READY
Owner: Raspberry Pi Runtime & Performance
Architecture Gate: YES (checkpoint "Pi baseline")

Depends On:
- RT-001 [ACCEPTED]

Current Evidence:
- No Pi build has ever existed: `PLATFORM_PI` "is never defined by any build in this repo" (`sketches/blueprint_emergence/src/BESettings.h:395`)
- [../hud-layout-integration-probe.md](../hud-layout-integration-probe.md) — "No sketch in this repo has ever been profiled on real Raspberry Pi 3B hardware"
- `shared/src/video-effects/knowledge/EffectSceneCompatibility.h` — `piValidated = false` everywhere
- No deploy script, systemd unit, or telemetry beyond fps/frameTimeMs

Next Gate:
Architecture "Pi baseline" checkpoint.

Next Action:
Pi domain manager writes the Roadmap Phase 9 build/deploy/baseline prompt. Highest feasibility risk in the project.

Blocked By:
None

Source State:
NOT_APPLICABLE

Last Updated:
2026-10-05

### PI-002 — Temporal dual-decoder cost on Pi

Status: BLOCKED
Owner: Raspberry Pi Runtime & Performance
Architecture Gate: YES

Depends On:
- PI-001 [READY]
- VIDEO-002 [ACCEPTED]

Current Evidence:
- DEC-014 follow-up: "Measure the dual-decoder cost on Pi hardware before feasibility claims." No measurement exists.

Next Gate:
READY once PI-001 produces a running Pi build.

Next Action:
None.

Blocked By:
PI-001

Source State:
NOT_APPLICABLE

Last Updated:
2026-10-05

### PI-003 — Pi HUD/skin texture, atlas, and residency budgets

Status: BLOCKED
Owner: Raspberry Pi Runtime & Performance
Architecture Gate: YES

Depends On:
- PI-001 [READY]

Current Evidence:
- OFF-REPO: restart audit — Blueprint freeze and Dark Moss are gated on "measured Pi texture/atlas/residency/emissive budgets". No measurement exists.

Next Gate:
READY once PI-001 produces a running Pi build.

Next Action:
None.

Blocked By:
PI-001

Source State:
NOT_APPLICABLE

Last Updated:
2026-10-05

### PI-004 — CRT Phosphor Lean profile: `mask_lut` fused-pass optimization and Pi qualification

Status: IMPLEMENTED
Owner: Raspberry Pi Runtime & Performance
Architecture Gate: UNKNOWN (Architecture to confirm)

Depends On:
- CRT Lean v2 candidate (Lean Stage 2): reported hardware-qualified for the bounded P0 configuration

Current Evidence:
- OFF-REPO (owner-reported; the 600 s run evidence was not available to the registering agent): v2 on ROCK Pi 4B, executable SHA-256 `ea220fd3b3cb0d62ac8b5359bd55ecb7aa14d1c6396150075cd0de11db6e43ad`, 1280x720, 600 s, median 42.50 ms (23.53 FPS), p95 49.05, p99 51.00, CPU peak 76.875 C, GPU peak 75 C, no new serious GPU/DRM faults, no GL errors, restoration complete.
- OFF-REPO: `~/crt-lean-validation/v3/` — desktop validation of `mask_lut` (off by default) and the v3 qualification package. macOS desktop only.
- OFF-REPO: v3 package `~/crt-lean-validation/v3/deploy/crt-lean-v3-masklut-deploy.tar.gz`, SHA-256 `fd3e11d4f26bf730e605aa681cb50b0821c642acf39c2c504d6ff873009a5fe2` (report: `docs/DESKTOP_REPORT.md` inside).
- Earlier operator-reported native build attempts stopped on a build-time memory guard; `-j1` was overridden by openFrameworks `JOBS = -j2`.
- OFF-REPO (build archive reviewed in the audit below): serial incremental v3 ARM64 build PASS on ROCK Pi 4B, executable SHA-256 `7dc4b77322e70fc8bcd618716728983e38f8edd28f92c1d640420f5b82d2c0d5`; 183 earlier objects not rebuilt; shared openFrameworks library, sources, monitored production files and v2 executable reported unchanged. Not launched by the build.
- OFF-REPO: `~/crt-lean-validation/v3/audit/PI-004_BUILD_RECOVERY.md` — findings, management disposition (native build recovery authorized; coding agent owns build recovery and measurement execution; GPU workloads not authorized), read-only collector and serial build script. Build script only partly rehearsed on desktop.
- OFF-REPO audit (`~/crt-lean-validation/v3/audit/PI-004_PI_EVIDENCE_AUDIT.md`): Pi package intact; corrected planner/verifier accepted; build archive confirms serial build PASS; plans A–C generated and dry-run afterwards (Checkpoint B report `cf6ee3a9…`). Supervisor tests 116 of 117 on the Pi; the failure is a stale `test_08` value (75.0 °C against the 78.0 °C limit).
- **Production drift (affects more than this item):** on 2026-11-26 17:34–17:35 the production source/asset tree on the ROCK Pi was overwritten with files matching the desktop working tree. Operator confirmed running `scripts/deploy.sh` to check that it still works with this branch. Production executable and installation settings unchanged (no completed production build observed); production not started since. The synced branch is unvalidated on the Pi; production disposition pending.
- Desktop side effect: a diagnostic repeat build rebuilt the Mac's shared openFrameworks release library and ofxOpenCv objects; no source change.
- Hardware note: this item's target is a ROCK Pi 4B (Mali-T860, Panfrost). The frontier and PI-001 describe Raspberry Pi 3B/3B+; not reconciled here.
- Operator-reported: `test_08` passes on a temporary copy with 78.5 °C (original package unchanged). Operator launched Gate A with `gateA_run.sh AUTHORIZED` on 2026-11-26 21:36: pasted output shows supervisor exit 0, no safety trigger, children and production verification OK, run-log check PASS (`mask_lut` built as RGBA32F and drawn on Panfrost). Archive `b13921db…` reviewed by the coding agent: no safety trigger, complete GPU-journal coverage with no fault, CPU/GPU peak 63.1 C, MemAvailable min 1471 MiB, 704 measured frames, production verification clean. Deviation: no runner `.sys.csv` (runner matches the process name `experience_runtime`, which Linux truncates to 15 characters), so the runner's own memory stop was inactive; the supervisor's 1 Hz limits were active and supply thermal/memory data. Gate B script prepared (`v3/audit/gateB_run.sh`). Operator reported the Gate A picture looked good.
- OFF-REPO (`v3/audit/PI-004_GATE_B_RESULT.md`): Gate B off/on/on/off, 150 s each, operator-launched, all supervised runs clean. Median frame time 42.26 ms off vs 40.80 ms on (3.5% lower; pairs 3.1% and 3.8%); **owner-approved 5% speed rule not met**. No temperature saving in these uncapped runs. Gate C not run; adoption decision pending.

- Owner decision (2026-11-26): include `mask_lut` in the final set of optimizations although the 5% speed rule was not met ("3% is better than 0%"). Gate C (thermal) and a 600 s stability run have not been done for `mask_lut`. No default or production setting changed.

Next Gate:
Domain-manager/Architecture review of the adoption decision; recommended before enablement: 600 s stability run of the final combined configuration.

Next Action:
Carry `mask_lut` into the PI-005 runs; decide the final combined configuration after PI-005.

Blocked By:
PI-005 outcome for the final configuration. Production-tree disposition open (tracked above; does not affect the isolated trees).

Source State:
WORKTREE_ONLY

Last Updated:
2026-11-26

### PI-005 — CRT Lean Stage 2: signal-resolution scale 0.5 on top of `mask_lut`

Status: IN_PROGRESS
Owner: Raspberry Pi Runtime & Performance
Architecture Gate: UNKNOWN (Architecture to confirm)

Depends On:
- PI-004 (same v3 executable; `mask_lut` on)

Current Evidence:
- Owner-authorized 2026-11-26. No source change or rebuild: existing selector `EXPERIENCE_RUNTIME_CRT_LEAN_SIGNAL_SCALE` (default 0.75).
- OFF-REPO (`~/crt-lean-validation/signal-scale/`): macOS desktop CRT-only cost, `mask_lut` off, Neon Drip 1280x720, 6 rounds: 0.625 -2.6% (4/6 faster), 0.5 -5.6% (5/6) against 0.75. Owner reports lower scales are nearly indistinguishable visually (desktop, informal).
- Pi plan and run scripts prepared (`signal-scale/pi/`): 60 s smoke at 0.5, then 150 s runs 0.75 / 0.5 / 0.5 / 0.75, `mask_lut` on, Neon Drip.
- Operator-reported: plans generated; 60 s smoke at 0.5 passed; owner found the picture acceptable and proceeded under the proposed rule (faster in both pairs by more than the 0.75 off/off difference, p95/p99 not more than 2% worse, picture acceptable, no faults).
- OFF-REPO (`~/crt-lean-validation/signal-scale/PI-005_RESULT.md`): four unattended supervised Pi runs passed. Median 40.47 ms at 0.75 vs 38.71 ms at 0.5 (4.4% lower; pairs 4.7% and 4.0%), `mask_lut` on, Neon Drip, 150 s runs. **Owner rule met.** No stability run.
- Promotion to production source (2026-11-26, desktop only, uncommitted): in-code dial `crt::kProductionQuality` (default Reduced = signal 0.5; Full = 0.75), `mask_lut` always on; the CRT scene uses the Lean pipeline for Phosphor Portrait / Original / Classic Mono and Reference for every other look; CRT profile/stage/scale/opt environment selectors, stage 1, trim shaders and test hooks removed; standalone sketch restored to HEAD. Runtime and sketch build; CRT unit tests 201/201; two 20 s desktop runs (one per renderer) without errors. `hud_vitals_tests` 342/348 (6 non-CRT scene checks fail). Not visually verified; not built or run on the Pi. The campaign Pi selectors no longer apply to new builds. `sketches/crt-lean-gl-tests` no longer matches the pipeline (deletion pending).
- Measurement-code removal (owner-directed, started 2026-11-26; affects acceptance harnesses of other work items): `ofApp` reduced to the production path (all harness, probe-driver, shot-schedule and capacity-capture wiring removed; start-scene options kept); runtime builds and a 20 s desktop run logged no errors. Owner deleted the unreferenced harness/measurement files with `wrapup/delete_harnesses.sh`; one of them (`SceneColorSamplerDiag.cpp`) defines production symbols (listing error) and was restored, leaving 72 removed. Runtime builds; 18 s desktop runs (default and CRT) logged no errors. Its diagnostic functions were then removed. All RT-004 timing-probe calls were removed from 12 production source files (shared, runtime and temporal-fields); `shared/src/Rt004StallProbe.h` is unreferenced and awaits owner deletion. Runtime builds; default, Temporal, Fragment and CRT desktop runs logged no GL errors (Fragment logs a missing backgrounds directory); lifecycle, scene-switch and scene-colour unit tests pass. `sketches/temporal-fields` does not build here (missing `SystemVitals.h` include path; not investigated). Owner continued with recommendations: group A (ring walk, readback timing, palette logging, RAW/FX co-issue) removed from sources and test makefile; groups D (placeholder `FakeScene`) and E (test accessors, diagnostic environment settings) pending; B (alternative colour sampling) and C (scene activity) kept. Runtime builds; default, Mosaic and CRT runs without errors (apart from the Fragment backgrounds path); five related test programs pass. Dead files listed in `wrapup/group_a_files.txt` await owner deletion.
- 2026-11-27: group D removed (placeholder scene path in `SceneManager`/runtime, developer scene keys, manual scene capture key); 110 unused `*ForTesting` runtime members removed (2 kept for unit tests). Runtime builds; 28 runtime test programs pass; a 160 s desktop run with 10 s scene cycling activated 12 scenes with no failed transition or GL error. Lifecycle test of the placeholder scene retired. Dead files in `wrapup/group_d_files.txt` await owner deletion. Remaining in group E: about 39 diagnostic environment settings and the Blob capacity bench. Timing-probe calls, test accessors, OC-003 measurement additions and diagnostic environment variables remain. Safety copy: `wrapup/pre_removal_*`.
- Owner decision (2026-11-27): campaign test results and artifacts are not to be retained. The off-repo `~/crt-lean-validation/` evidence, reports and safety copies cited in this entry and in PI-005 are no longer available; the measurements recorded here are the remaining record and cannot be re-verified from files.
- Owner direction (2026-11-26): the CRT optimization campaign (PI-004, PI-005) is to be wrapped up after this test suite; valuable signal scales become quality tiers behind an in-code dial (no level-of-detail system); measurement tooling to be wrapped up and source returned to a production-deployable level. Proposal: `~/crt-lean-validation/wrapup/WRAPUP_PLAN.md`; no source change yet.
- Owner request before the comparison: idle gap 600 s → 300 s for the timed runs, and unattended execution of the remaining runs (`scale_sequence.sh`; temperature, safety and no-retry rules unchanged; rehearsed on desktop with a stand-in run script).

Next Gate:
Domain-manager review; production validation of the cleaned build (including a stability run of at least 600 s).

Next Action:
Campaign wrap-up: quality tiers (0.75 / 0.5 with `mask_lut`), removal of measurement code, package and media cleanup (see `wrapup/WRAPUP_PLAN.md`).

Blocked By:
None

Source State:
WORKTREE_ONLY

Last Updated:
2026-11-26

## Remaining scene migrations

### BLUE-001 — Blueprint Emergence production migration (scene #3 candidate)

Status: BACKLOG
Owner: Blueprint Emergence Scene Migration
Architecture Gate: YES

Depends On:
- RT-002 [ACCEPTED]

Current Evidence:
- Standalone sketch already consumes `VideoPlaybackService` (`sketches/blueprint_emergence/src/ofApp.cpp:53-56`); DEC-018 retired the seek-and-capture requirement.
- Known risks: `bypassErosion = true` temp diagnostic (`ofApp.h:69`); nested-FBO hazard under an outer runtime FBO ([../hud-layout-integration-probe.md](../hud-layout-integration-probe.md)).

Next Gate:
READY after RT-002 (restart audit: "best after first two-scene milestone is proven"). Condition met 2026-10-06 (RT-002 ACCEPTED); the move to READY is Architecture's call.

Next Action:
None.

Blocked By:
None

Source State:
NOT_APPLICABLE

Last Updated:
2026-10-05

### CONTOUR-001 — Contour Portrait production migration

Status: BACKLOG
Owner: Contour Portrait Scene Migration
Architecture Gate: YES

Depends On:
- RT-002 [ACCEPTED]

Current Evidence:
- Still contains `ofVideoGrabber` camera path (`sketches/contour-portrait/src/ContourSource.h:35`); DEC-002 requires prerecorded-only. Not on the shared effects service ([../video-effect-second-wave-evaluation.md](../video-effect-second-wave-evaluation.md)).

Next Gate:
READY after RT-002.

Next Action:
None.

Blocked By:
None

Source State:
NOT_APPLICABLE

Last Updated:
2026-10-05

### FRAG-001 — Fragment Trail production migration

Status: BACKLOG
Owner: Fragment Trail Scene Migration
Architecture Gate: YES

Depends On:
- RT-002 [ACCEPTED]

Current Evidence:
- Local `ShaderLibrary`/`LFOBank`/`TriggerBus` forks collide with `shared/src` (root `CLAUDE.md`); chat index gates it on "shared-crosshair/fork prerequisites".

Next Gate:
READY after fork prerequisites are resolved.

Next Action:
None.

Blocked By:
None

Source State:
NOT_APPLICABLE

Last Updated:
2026-10-05

### QUAD-001 — Quadrant Crosshair production migration

Status: BACKLOG
Owner: Quadrant Crosshair Scene Migration
Architecture Gate: YES

Depends On:
- RT-002 [ACCEPTED]

Current Evidence:
- Production path migrated to shared effect catalog; `DebugMode` deliberately not migrated (root `CLAUDE.md`); same fork prerequisites as FRAG-001; [../quadrant-crosshair-reuse-analysis.md](../quadrant-crosshair-reuse-analysis.md).

Next Gate:
READY after fork prerequisites are resolved.

Next Action:
None.

Blocked By:
None

Source State:
NOT_APPLICABLE

Last Updated:
2026-10-05

---

# Registry Update Template

Submit with the session-close report when `REGISTRY UPDATE REQUIRED: YES`. The approver applies it here; historical reports are never edited to match.

```markdown
## Work Registry Update

Work Item:
Date:
Owner:

Previous Status:
Proposed Status:

Evidence:
- ...

Gate Changes:
- ...

Source State:
...

Dependencies Changed:
- ...

Next Action:
...

Architecture Review Required:
YES / NO
```

New items use the same field set as the entries above, take the next unused ID for their prefix, and start no higher than `READY` unless evidence says otherwise.

# Validation

No Markdown/registry validator exists in this repository. Checks for duplicate IDs, status vocabulary, required fields, and local link targets are optional future work (a small script under `scripts/`, alongside `check-video-effect-drift.py`).
