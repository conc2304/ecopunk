# HUD-007 Phase 1 — Focusable scene, mode and media selectors

**Disposition: PARTIAL.** Mode-previous is blocked on a contract change. The current source ("Second
revision") builds in Release and passes the focus tests; the desktop harness has not been rerun on it.

## Behaviour

- Focus ring: controls row (unchanged order, same first engagement) → **scene → mode → media** →
  scene parameter group → Orbit A → Orbit B.
- On a focused selector, Left/Right step the item and Up/Down move focus. Left/Right on other stops
  still step focus. Enter on a selector does nothing. Selectors leave the ring while the HUD is hidden.
- Region IDs: scene `universal.scene_title`, mode `universal.media_title`, media `universal.primary_state`.

## Interfaces reused

| Need | Interface |
|---|---|
| Focus | `HudFocusNavigator` via `HudCompositorBridge` |
| Keys | `InputRouter::translateToDpad` / `translateToFocusInput` |
| Scene | `SceneManager::handleSceneSwitchCommand` (Next/PreviousScene) |
| Mode | `SceneManager::dispatchSceneCommand(NextMode)` |
| Media | `dispatchSceneCommand(Next/PreviousMedia)` → each scene → shared `VideoPlaybackService` |
| State | `HudFrameData` only; the HUD keeps no selection index |

## Capability gaps

- No `SceneCommand::PreviousMode`: left chevron dim, Left refused. See
  [proposal](hud-007-previous-mode-contract-change-proposal.md).
- Raw Video has no modes: its mode stop is hidden and mode focus falls back to media until a scene
  with modes returns.
- Media Left/Right follow Shared Video history semantics, not catalog index order.

## Evidence for the FIRST revision (built)

- Release build: exit 0.
- `hud_focus_navigator_tests`: 155/155.
- `test/hud_selector_desktop/run.sh`: 96/96, real runtime and 14-scene roster, keys injected through
  `ExperienceRuntime::keyPressed`; skins and typography preset were **not** enabled.
- Across the ring: NextMode accepted and published on all 13 scenes with modes; NextMedia on all 14.

## Second revision (current source)

- Release build: exit 0. `hud_focus_navigator_tests`: 157/157. Desktop harness: not rerun.
- App launched and exited with status 0. Its log shows scene Left and Right from the running app, each
  accepted; it shows no mode or media selector commands. No visual verdict is recorded.

- Mode left chevron visible (dim) wherever there is more than one mode. The project owner reported
  it still not visible; dim chevrons now use the `caption` colour instead of `muted`. **That last
  change is not built or checked**, so the build and test results above do not cover it.
- The three labels left-aligned at one inset; mode line vertically centred.
- Shared slot chrome: `HudSlotChrome.h` + `slotChromeState()` used by the selectors, the scene
  parameter group and the Orbit observations. Orbit and selectors gain blurred corner ticks.
  Navigation buttons keep their own focus look.
- Navigation dimming now also applies to labels drawn by the typography preset.
- Tests and harness updated to match (harness now enables skins and typography).

## Not run

SceneManager, Shared Video, InputRouter and presentation test targets.

## Manual checks

1. Desktop harness on the current source.
2. Physical keyboard: ring order, all three selectors, Settings and Orbit precedence.
3. Visual, day and night skins: alignment, chrome, nav dimming, long scene titles against `[EXP x/y]`
   (each title now has 32 px less width; the typography preset does not truncate it).
4. Held arrow key: OS auto-repeat sends one command per repeat, as `n`/`p` already do.

## Phase 2

Chevron presentation is already included. Nothing further needs a shared contract except
Mode-previous.

## Files

- Inspected: HUD focus navigator and region interaction, `InputRouter`, `ExperienceRuntime`,
  `SceneManager`, `SceneContract.h`, production scenes' command handling, Shared Video service, HUD
  region catalog, presentation profiles, resolver, renderer and widgets.
- New: `shared/src/hud-compositor/HudSelectorModel.h`, `HudSlotChrome.h`;
  `sketches/experience_runtime/test/hud_selector_desktop/`; this report and the proposal.
- Changed in `shared/src/hud-compositor/`: `HudFocusEmphasis.h`, `HudWidgetInput.h`,
  `HudWireframeRenderer.{h,cpp}`, `OrbitDraw.h`, `widgets/{HudWidgetBase.h,LabelWidget.cpp,SparklineWidget.cpp}`.
- Changed in `sketches/experience_runtime/`: `src/ExperienceRuntime.{h,cpp}`,
  `src/HudCompositorBridge.{h,cpp}`, `test/hud_focus_navigator_tests.cpp`, `test/Makefile.tests`.
- `ExperienceRuntime.{h,cpp}` and `Makefile.tests` also carry another work item's uncommitted
  adaptive-quality changes, left in place.

## Deviations and risks

- Mode-previous not delivered (contract). Focus look and Orbit chrome changed at the project
  owner's request during the session; geometry and skin manifests unchanged.
- A concurrent session builds the same sketch with an absolute `OF_ROOT`, which makes the shared
  openFrameworks library rebuild when the two alternate.

## Session close

```text
WORK ITEM: HUD-007 (not in the Work Registry)
PREVIOUS STATUS: not registered
NEW STATUS: not claimed

WHAT CHANGED: three focusable selectors; shared slot chrome
WHAT WAS PROVEN: first revision: Release build, 155/155 focus checks, 96/96 harness checks
WHAT WAS NOT PROVEN: current source in the harness; live mode and media input; visual check; Pi

NEW EVIDENCE: this report
NEW RISKS: long scene titles; Orbit appearance change
NEW BLOCKERS: PreviousMode contract

NEXT ACTION: rerun the harness and remaining test targets
NEXT GATE: visual and keyboard check

REGISTRY UPDATE REQUIRED: YES
ROADMAP UPDATE REQUIRED: NO
DECISION LOG UPDATE REQUIRED: NO
ARCHITECTURE HANDOFF REQUIRED: YES
```
