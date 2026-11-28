# HUD-007 — Contract change proposal: `SceneCommand::PreviousMode`

**Status:** IMPLEMENTED 2026-11-28, directed by the project owner; Architecture ratification pending.
All 13 scenes with modes advertise and handle `PreviousMode`; desktop harness 166/166. The "Finding"
below describes the state before implementation. See also
[catalog contract extensions](hud-007-catalog-contract-extensions.md).

| Handoff field | |
|---|---|
| Source domain | HUD Runtime & Validation Studio |
| Target domain | Architecture; ExperienceRuntime / SceneManager; each scene owner |
| Contract impact | Proposed additive change |

## Finding

HUD-007 asks for previous **and** next mode on the focused Mode selector.
`shared/src/scene/SceneContract.h` defines `NextMode` only. No scene implements a backward step
through `executeCommand()`. The HUD therefore draws the Mode selector's left chevron dimmed and
refuses Left without dispatching.

Rejected workaround: issuing `NextMode` `count - 1` times. It is HUD-invented mode behaviour, runs
each intermediate mode's side effects (Phosphor Contours clears history per step), and fails where a
scene refuses a second step (Temporal refuses while a pattern transition is playing).

`stepOption(axisIndex, delta)` is not a substitute: it steps scene-advertised option axes, not modes.

## Proposed change

1. Append `PreviousMode` to `SceneCommand` (after `NextMode`; existing values unchanged).
2. A scene that can step backward advertises it in `capabilities()` and handles it in
   `executeCommand()` with the same preconditions as its `NextMode`. Others change nothing; their
   `default:` branch already returns `false`.
3. HUD: `modeSelectorState()` takes `previousAdvertised` and makes the left chevron active only then;
   `ExperienceRuntime::handleSelectorInput()` dispatches the command matching the direction.

No existing behaviour changes until a scene advertises the command.

## Per-scene work (from current `executeCommand()` bodies; backward support not verified)

| Scene | Current `NextMode` step | Expected backward work |
|---|---|---|
| Blob, Quadrant, Shred, Mosaic, Phosphor Contours | index arithmetic in the scene | modular decrement |
| CRT Phosphor, Shared Effects Gallery | `step(..., +1)` / `stepMode(+1)` | pass `-1` |
| Optical Lens, Temporal Seismograph, Novelty Atlas | `next()` on director / engine | engine needs a previous step |
| Fragment | `modeController().nextMode()` | controller needs a previous step |
| Temporal | `forceNextPattern()` | composition needs a previous pattern step and a ruling on the auto-advance timer |
| Blueprint | `requestNextMode()` (forward cycle, refused during DISSOLVE) | scene owner ruling on whether backward is meaningful |
| Raw Video | no modes | none |

## Acceptance criteria

Each advertising scene: Previous then Next returns to the starting mode; the same refusal conditions
apply in both directions; media selection is untouched.
