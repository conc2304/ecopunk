# HUD-007 Phase 1 — Current-source verification (2026-11-27)

**Assessment: ready for domain review, with Mode-previous outstanding.** The current revision builds,
passes the focus tests and the desktop harness, and showed no regression that needed a production fix.

## Provenance

Branch `blueprint-emergence-updates`, HEAD `f67b253`. HUD-007 is uncommitted: 14 modified files in
`shared/src/hud-compositor/` and `sketches/experience_runtime/`, plus new `HudSelectorModel.h`,
`HudSlotChrome.h`, `test/hud_selector_desktop/` and HUD-007 documents. The untracked
`docs/reviews/adaptive-runtime-phase2-evidence/` belongs to other work and was left alone.
No Git state was changed.

## Build

ExperienceRuntime `make Release`: exit 0, no errors, no warnings in the changed files.

## Tests (test binaries rebuilt with `make -B`)

| Suite | Result |
|---|---|
| `hud_focus_navigator_tests` | 157/157 |
| `experience_runtime` `make test` (includes scene switch, session2 integration, focus, presentation) | exit 0, every suite passed |
| Shared Video: catalog / policy / resume / advance | 42, 116, 83, 25 — all passed |
| Shared Video: activation count / startup media | 33/33, 93/93 |
| HUD presentation + orbit (`test`) | 1435/1435, 57/57 |
| HUD real frame | 326/326 |
| HUD viewport, segmented bar, shell theme, layout | 357/357, 144/144, 39/39, exit 0 |
| HUD orbit config, orbit predominant, icons | 118/118, 33/33, 29/29 |
| HUD typography | 14/14, compiled without the stray linker argument (below) |
| HUD vitals | **342/348 — 6 failures** |
| InputRouter | no test target exists; routing is covered by the harness |

Two failures, neither in files HUD-007 changes (both test sources and
`HudPresentationProfile.cpp` match HEAD); not re-run on a clean HEAD checkout:

- `test-vitals`: six "passive: scene X declares no interactive region" checks. The test exempts only
  CRT Phosphor and the Gallery; six later scenes declare one.
- `test-typography`: the Makefile rule passes `hud_orbit_tests` to the linker.

## Focus and command matrix (harness, real runtime)

| Case | Result |
|---|---|
| Ring: controls → scene → mode → media → orbit A → orbit B (Blob has no parameter group) | Pass |
| Up/Down traversal changes no selection | Pass |
| Scene Left/Right → Previous/NextScene | Pass; rejected during a transition, not queued |
| Mode Right → `NextMode` | Pass on all 13 scenes with modes |
| Mode Left | Dim, refused, no command, on all 13 |
| Media Right/Left → Next/PreviousMedia | Pass on all 14; one command each, Left returns to the prior item |
| Raw Video mode stop | Skipped; mode focus falls back and is restored |
| Hidden HUD | Selector leaves the ring; no selection changes |
| Enter on a selector | No command |
| Settings and Orbit editor precedence, focus restoration | Pass |
| Left/Right on non-selectors | Still step focus |

Harness: **138/138**, 14-scene ring closed. Keys are injected through
`ExperienceRuntime::keyPressed`, so the OS keyboard path is not exercised.

## Presentation

Screenshots are in the session scratchpad (`verify/harness/`, not in the repository):
`ring-00…13.png` (night skin, Dark Moss), `skin-0-*` (Abyssal), `skin-1-*` (Plywood + Marble, day),
`skin-2-*`, all with the production typography preset. Inspected: `ring-00…12` (scenes 2–14),
scene 1 in the Abyssal and day-skin images, and `raw-video-no-mode.png`. `ring-13` and `skin-2-*`
were not opened.

- Labels share one left edge; the mode line is vertically centred.
- The dim mode left chevron is visible on the inspected skins, faint on dark ones.
- Longest title, SHRED RECONSTRUCTION, clears `[EXP 8/14]`. No clipping of selector labels seen.
- Navigation buttons dim while a content slot holds focus.
- Skinless presentation was not captured for this revision.

### Observations, not changed

1. **Orbit focus is faint on the day skin.** The shared chrome replaced a full-strength 1.6 px frame
   with a faint frame and corners. Owner judgement: keep, or strengthen the shared focus stroke.
2. Raw Video shows a bare `Mode:` caption in the empty mode region. By code reading this predates
   HUD-007 (the label falls back to its caption); HUD-007 shifts it to the selector's left edge.
3. Raw Video also shows an empty NEXT MODE housing and truncated parameter captions
   (`BRIGH…`, `SATUR…`); HUD-007 does not change either.

## Fixes made during verification

No production code. The harness gained per-scene Mode Left and Media Left checks and a skin cycle.

## Remaining manual checks

Physical keyboard: ring order, all three selectors, Settings and Orbit precedence, held-arrow
repeat. A live look at the pulse animation, which still images cannot show. ROCK Pi: not run.
