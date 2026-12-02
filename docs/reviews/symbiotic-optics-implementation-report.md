# Symbiotic Optics implementation report

**Date:** 2026-11-30 · **For:** project owner and Scene Engineering · **Status:** implemented, desktop-verified, uncommitted
**Authority:** the Symbiotic Optics implementation prompt, narrowed by the owner's later decision to remove Botanical Symmetry, Fractured Conservatory, Symmetry Infection and Chromatic Fossils.

## Summary

Scene `symbiotic-optics` with two modes, **Basic Mirror** and **Mechanical Iris**, registered in the Production roster (15 scenes), above the Gallery / Raw Video tail. Start directly with `EXPERIENCE_RUNTIME_SYMBIOTIC_SCENE=1`.

| Mode | Controls | Primary HUD | Quality |
|---|---|---|---|
| Basic Mirror | Layout (X, Y, XY, Flip X Overlay); Overlay Opacity 0–100% in 10% steps, row hidden outside overlay | Mapping schematic, copy/layer count, blend % | Original only |
| Mechanical Iris | Symmetry 3/4/6/8; Aperture Travel 0–100% | Iris diagram from real wedge angles and opening, open %, phase | 2 / 1 / 0 satellites |

Render path: one pass, one draw call, one video sample per fragment, into the runtime's target. No FBO, readback, history or extra decoder.

## Files

New: `shared/src/symbiotic-optics/` (Frame, Modes, Director, Renderer), `shared/src/hud-compositor/HudSchematic.h`, `sketches/experience_runtime/src/SymbioticOpticsScene.{h,cpp}`, `sketches/experience_runtime/test/symbiotic_optics_tests.cpp`, `sketches/experience_runtime/test/symbiotic_desktop/`.
Modified: `HudFormattingService.cpp`, `HudPresentationProfile.cpp`, `widgets/SceneTelemetryWidget.cpp`, `hud_vitals_tests.cpp`, `ExperienceRuntime.{h,cpp}`, `ofApp.cpp`, `config.make`, `test/Makefile.tests`.

## Tests and results (macOS desktop)

- Release build: passed.
- `make -C test -f Makefile.tests test-symbiotic`: 4031 checks, 0 failed.
- HUD suites: `test` (presentation 1343/1343, orbit 68/68), `test-vitals` and `test-real` passed. Other HUD targets and older runtime harnesses were not run.
- `test/symbiotic_desktop/run.sh`: 144/144 on the two-mode build. It checks the four layouts and 0/50/100% overlay pixel by pixel against an asymmetric source, HUD row stepping and clamping, reseed, four media changes, quality tiers (fixed and dynamic with **injected** telemetry), 12 leave/return cycles, and GL errors.
- Evidence: `docs/reviews/symbiotic-optics-two-mode-evidence/` (screenshots, `harness.log`). `symbiotic-optics-evidence/` is from the earlier six-mode build (320/321; the failure was in a removed mode) and can be deleted.

## Desktop measurements

App with HUD, vsync-limited: 30.0 fps in both modes. Offscreen 1280×720, CPU+GPU with `glFinish` (baseline video draw 0.13 ms):

| Path | ms/frame | Vertices | Overdraw | Allocations/frame |
|---|---:|---:|---:|---:|
| Mirror (overlay) | 0.24 | 12 | 2.00 | 0 |
| Iris original | 0.23 | 3804 | 1.53 | 0 |
| Iris balanced | 0.20 | 2538 | 1.46 | 0 |
| Iris aggressive | 0.17 | 1272 | 1.39 | 0 |

Allocation counts cover update, emit and draw; the HUD schematic and HUD status do allocate. Over 10 lifecycle cycles program, FBO and buffer counts were stable and resident memory grew 0.7 MiB.

## Known defects

- Control captions truncate: "APERT…", "OVERL…".
- The HUD's shaped media viewport crops the iris satellites at the sides.
- No catalog thumbnails generated for the scene or its modes.

## Deviations

- Primary telemetry fits the existing 410×43 slot, so the diagram is about 71×40 px.
- Basic Mirror reseed steps through curated layout/opacity pairs, which changes the controls.
- Opacity is hidden, not shown disabled.
- Parameters persist in memory only, like other scenes.

## Risks and contracts

- No frozen contract changed and none requested. HUD-runtime changes: a generic `schematic.v1` variant, and the formatter skipping vocabulary lookup for `schematic:v1|` identifiers (otherwise its cache would grow every update). HUD Runtime review recommended.
- ROCK Pi and Raspberry Pi: **not built or measured**. GLES2 untested. Quality levels are marked experimental.
- A source link under `sketches/experience_runtime/src/` disappeared during the first baseline build and a commit landed mid-session, so other work was active in the repository.
- No commit, stage or push was made.

## Session close

```text
WORK ITEM: Symbiotic Optics (new; ID to be assigned)
PREVIOUS STATUS: UNKNOWN (not in registry as read this session)
NEW STATUS: VERIFIED (desktop only)

WHAT CHANGED: New two-mode scene, HUD schematic variant, registration, tests.
WHAT WAS PROVEN: Desktop build, listed tests, harness checks.
WHAT WAS NOT PROVEN: Any hardware performance; long-duration stability; older runtime harnesses.

NEW EVIDENCE: docs/reviews/symbiotic-optics-two-mode-evidence/
NEW RISKS: Unmeasured target hardware.
NEW BLOCKERS: None.

NEXT ACTION: Owner visual review; fix caption truncation; HUD Runtime review.
NEXT GATE: Authorized ROCK Pi run.

REGISTRY UPDATE REQUIRED: YES
ROADMAP UPDATE REQUIRED: NO
DECISION LOG UPDATE REQUIRED: NO
ARCHITECTURE HANDOFF REQUIRED: NO
```
