# Adaptive Runtime: mode-aware quality foundation and Optical Lens integration

**To:** ExperienceRuntime Engineering owner (consult: Optical Lens Engineering) · **From:** coding agent · **Date:** 2026-11-28

> **Close-out (2026-11-28):** sections 1-9 record the first delivery. Section 10 and the close-out in section 11 supersede
> their statements about the experimental setting, Pi evidence and Pill Rows.

## 1. Summary

| Item | Status |
|---|---|
| Per-mode profile lists, tier fallback, mode-change handling | **Implemented**, uncommitted |
| Optical Lens Rising Bubbles and Pill Rows tiers, registered behind `EXPERIENCE_RUNTIME_EXPERIMENTAL_QUALITY=1` | **Desktop verified** (injected telemetry, real video) |
| Hardware eligibility, performance gain, thermal effect | **Not established** |
| Public or frozen contracts | **No change; no Tier C conflict found** |

Without the flag Optical Lens is not registered and renders its authored density.

## 2. Source and build identity

- Branch `blueprint-emergence-updates`, HEAD `cd9eb9e471efbf357a80da2ac9a1067e9acf2021`, plus the uncommitted changes below. No other source changes were present.
- Changed-file and executable SHA-256: `adaptive-mode-quality-evidence/source-and-build-sha256.txt`.
- Build: `make Release APPNAME=experience_runtime_adaptive` on macOS.

## 3. Discrepancies between the assignment and current source

| Assignment | Source | Handling |
|---|---|---|
| Missing tier fallback | Confirmed: an unmapped setting disabled adaptation for the scene | Fixed |
| "Feature remains opt-in" | Since `cd9eb9e`, Dynamic is the default setting and needs no variable (`EXPERIENCE_RUNTIME_ADAPTIVE_QUALITY=0` disables it) | Default left unchanged. The new Optical tiers have their own opt-in |
| Menu IDs | `dynamic`, `original`, `balanced`, `performance`, stored as `renderQuality` | Preserved; `performance` maps to Optical's `aggressive` |
| Original = full-fidelity reference | Contours registers `original` = PiSafe 640x360; Desktop quality has no tiers | Left as is, pending a separate migration |

## 4. Behaviour

- **Capability key:** `QualityTarget::qualityCapabilityKey()`. Optical returns the catalog ID of the composition being rendered. A scene has one default list; only differing keys need their own.
- **Eligibility:** each profile carries `eligible` and `experimental`. Ineligible profiles are listed but never requested.
- **Resolution (fixed choices):** best eligible profile at or below the request; otherwise the cheapest eligible one. A substitution is flagged `fallback` and logged. Nothing eligible: unavailable, scene left alone.
- **Default-only scenes:** `balanced` and `performance` now report a fallback to `default` instead of "disabled".
- **Dynamic:** ranges over the eligible profiles. A single-tier mode stays active; pressure there is logged as a suppressed cooldown. The reduced level carries into the next multi-tier mode.
- **Mode change:** a pending request is cancelled and frame evidence and the 5 s warm-up restart. Thermal history, time of last change, rate limit and failure budget are kept. The check runs again after the scene update, before the draw.
- **Failure vs unsupported:** unsupported tiers are never sent to the scene and do not count as failures.
- **Effective outside the eligible set:** Dynamic replaces it with the top eligible profile once; if that fails it reports unavailable and does not retry for that instance and mode. Previously it only disabled.
- **Optical acknowledgement:** "applied" means the lens limit is in force. Lenses then fade over a few seconds.

## 5. Changed files (`sketches/experience_runtime/`)

| File | Change |
|---|---|
| `src/SceneQualityRegistry.h` | capability lists, eligibility flags, `resolveTier`, capability key |
| `src/AdaptiveQualityRuntime.h` | mode-aware reconcile, fallback reporting, `afterSceneUpdate` |
| `src/AdaptiveQualityController.h` | `changeCapability` |
| `src/ExperienceRuntime.{h,cpp}` | flag, Optical registration, post-update reconcile, test accessor |
| `src/OpticalLensScene.{h,cpp}` | capability key; limit applied immediately; reduced IDs refused in single-tier modes; test accessors |
| `test/adaptive_quality_tests.cpp`, `test/adaptive_desktop/*` | new tests and Optical harness modes |

The inventory report and CSV were regenerated with the new Optical status.

## 6. Tests and results

| Check | Result |
|---|---|
| Runtime `test` target | passed |
| `adaptive_quality_tests` | 420/420 |
| Harness `optical` (flag on, shortened test timings) | 131/131 |
| Harness `optical-off` (flag unset) | 8/8 |
| Harness `off`, `cycles` (Contours regression) | 7/7, 175/175 |
| Harness `defaults`, `real` | 7/7, 2/2 |
| Built app, Optical start, 175 s each with flag 1 and 0, real telemetry | no error lines; modes cycled; fallbacks logged; ended by timer |

No source file changed after the passing runs. The first `optical` run was 130/131: the harness expected the authored density to stop submitting faded bubbles, which it does not; the expectation was corrected.

Four earlier unit checks asserted the replaced behaviour (disable on unmapped or unregistered settings) and were rewritten.

### Lens counts (dial defaults; same seed, time and video frame)

| Mode | Profile | Submitted lenses | Visible lens area* | Region area fraction | Path |
|---|---|---:|---:|---:|---|
| Rising Bubbles | original | 12 | 0.291 | 0.390 | regions |
| | balanced | 6 | 0.234 | 0.178 | regions |
| | aggressive | 4 | 0.154 | 0.117 | regions |
| Pill Rows | original | 24 | 2.059 | 1.374 | **full frame** |
| | balanced | 18 | 1.455 | 0.979 | **full frame** |
| | aggressive | 12 | 1.039 | 0.692 | regions |

\* canvas-height units, weighted by presence, including off-screen lenses.

- **Running scene:** visible counts were 8 / 6 / 4 (bubbles) and 24 / 18 / 12 (pills).
- **Minimum dial:** all three tiers show 3 bubbles. Original still submitted 8 (faded ones); the reduced tiers submitted 3.
- **Layout:** surviving lenses had identical position, radius and rotation across tiers, and `original` matched the no-profile render pixel for pixel.
- **Stale intent:** cancellation on mode change is covered by unit tests. In the app the frame order executes or re-checks a request before a faded mode change completes, so the harness did not provoke it; cancellation on scene change is covered by `cycles`.
- **Video:** same service object throughout; clips advanced by the normal media timer; playhead progressing.
- **Resources:** textures 28, programs 3 and framebuffer count unchanged over five rounds of mode switching; resident memory 143.4-143.8 MiB.
- **Settings:** automatic changes did not rewrite the file.

Screenshots and logs are in `adaptive-mode-quality-evidence/`. Compare `optical-<mode>-<profile>.png`; those pairs share one frame.

## 7. Risks and limits

- **Pill Rows balanced may save little:** its area estimate (0.98) stays above the 0.80 limit, so it keeps the full-frame pass with 18 lenses. Only a hardware measurement can say.
- **Rising Bubbles aggressive looks sparse:** in the captured frame only two of four bubbles are on screen. Visual acceptance is open.
- Tiers at the minimum bubble dial report as applied with no visible difference.
- A fixed choice that fails to apply is tried again after each mode change.
- Entering a multi-tier mode can start at the stored level for a moment before fading to the wanted one.
- With the flag set, `EXPERIENCE_RUNTIME_OPTICAL_QUALITY` no longer decides the level.
- Fallbacks are logged and held in runtime status, not shown on the Settings page; its note still names only Contours.
- Desktop and synthetic evidence only; thresholds remain uncalibrated.

## 8. Proposed Pi measurement (not executed; needs authorization)

**Question:** do these tiers reduce frame time on the ROCK Pi 4B, and by enough to matter?

| Item | Proposal |
|---|---|
| Build | one isolated serial build of this source; production tree, executable and settings untouched; record hashes |
| Conditions | 1280x720, one fixed clip, dials default, mode and media auto-cycle off, fixed settings (no Dynamic) |
| Optical runs | Rising Bubbles and Pill Rows, `original` / `balanced` / `performance`, 120 s each, order ABC then CBA (12 runs). Set the mode at start with `EXPERIENCE_RUNTIME_OPTICAL_START_MODE`, with the experimental flag |
| Contours runs | one preset (Topology): Desktop reference, then PiSafe row-cache 640x360 and 480x270, 120 s each, ABC then CBA (6 runs); 320x180 excluded |
| Idle gap | 300 s between runs |
| Record | frame time median, p95, p99; CPU and GPU temperature, cooling state; GPU fault journal; resident memory; Optical render path |
| Safety | CPU 80 °C, GPU 78 °C, stop on any GPU fault, no retry; enforced by `adaptive-mode-quality-evidence/pi_measure.sh` (the repo has no thermal supervisor; the script is not yet run on a Pi) |
| Frame log | Mesa `GALLIUM_HUD` dump (the runtime logs no frame times); draws a small overlay in every run |
| Time | about 2.5 h: each run adds the 60 s splash screen and 15 s warm-up to the 120 s measured, plus 90 min of gaps |
| Decision rule (to approve) | a tier is a candidate if its median is at least 5% below the next higher tier in both orders, p95 is not more than 2% worse, and the owner accepts the picture |

Startup selectors, the per-run mode setting and the supervisor's availability on the Pi must be confirmed before running.

## 9. Completion

- **Deviations:** the global Dynamic default was left as found (section 3). Stale-intent cancellation on mode change is unit-tested only.
- **Contract changes requested:** none.
- **Recommended next step:** owner review of the two Optical tier pairs, then authorize section 8.

```text
WORK ITEM:                  Mode-aware quality and Optical Lens integration (no registry ID)
NEW STATUS:                 IMPLEMENTED; desktop evidence; uncommitted
WHAT WAS PROVEN:            section 6
WHAT WAS NOT PROVEN:        Pi behaviour, any performance gain, thermal effect, visual acceptance
NEXT GATE:                  Owner / domain review
REGISTRY UPDATE REQUIRED:   YES
```

## 10. Follow-up: Optical Lens performance (2026-11-28)

**Pi evidence that prompted it** (ROCK Pi 4B, one pass, Original / Balanced / Performance, median ms): Rising Bubbles 53 / 35 / 33; Pill Rows 265 / 203 / 58. The Pill Rows Performance run ended with a Panfrost page fault when the app was stopped (195 s, the run's time limit); remaining runs did not execute.

**Owner direction:** Pill Rows should cover less of the canvas; about 20 fps is the lowest acceptable rate; a mode that cannot prove 15 fps at Original should not run on the Pi. This replaces the earlier assumption that Original keeps the previous Pill Rows look.

| Change | Effect |
|---|---|
| Each lens rectangle is drawn with only the lenses whose rectangles intersect it | 0 pixel difference from drawing every lens in every rectangle (192 frames, fixed test image). Pill Rows loops over 1 lens per pixel in the lens pass |
| Off-screen lenses skipped | Enabled; no pixel difference in the first comparison run |
| Drawing method chosen from estimated work on on-screen area | Pill Rows uses lens regions at all three levels on desktop. Cost constants are a loose estimate, not calibrated |
| Pill Rows geometry: radius and lengths reduced | Lens area at Original 2.06 to 1.16 canvas-height units (about 44% less) |
| Mode disabling (`EXPERIENCE_RUNTIME_OPTICAL_DISABLED_MODES`, built-in ARM Linux list) | Metaballs disabled on ARM Linux; skipped in cycling, unavailable and not selectable. Desktop tested |
| Render path logged on change | Lets Pi runs confirm the method |

**Existing limit, not introduced here:** lens regions differ from the single full-frame pass at individual pixels (up to 127 of 255 on the hard-edged test image, mean at most 0.02). Region rendering now also covers cases that used the full-frame pass.

**Desktop results:** unit tests passed (adaptive 420/420); app build passed; harness `optical` 144/144 and `optical-off` 8/8. One earlier run was invalid after a startup step timed out. Images: `adaptive-mode-quality-evidence/pill-rows-resize/` (before and after use different video frames).

**Pass rule used:** at Original, 95% of frames at 15 fps or better (p95 at most 66.7 ms); the 20 fps target is reported on the median.

**Pi result** (`adaptive-mode-quality-evidence/pi-results-2026-11-28.md`): six modes pass at Original with medians of 33-38 ms; Pill Rows went from 265 to 37 ms. Metaballs fails (98 ms median, 111 ms p95) and is disabled.

## 11. Close-out of the Optical Lens campaign and quality tiers

| Item | State |
|---|---|
| Optical Lens levels | **Active by default** for Rising Bubbles and Pill Rows; `EXPERIENCE_RUNTIME_OPTICAL_TIERS=0` rolls back. This replaces `EXPERIENCE_RUNTIME_EXPERIMENTAL_QUALITY` |
| Prototype setting `EXPERIENCE_RUNTIME_OPTICAL_QUALITY` | Removed |
| Phosphor Contours levels | Unchanged: experimental, PiSafe only, not enabled by the supervisor, not measured on a Pi |

Committed evidence: the Pi results, `pi_measure.sh` and `pill-rows-resize/`. The section 6 screenshots, logs and hash file stay in the local working tree only.

**Close-out verification** (clean copy of `cd9eb9e` plus only the committed source files): unit tests passed (adaptive 420/420, HUD skin loader 149/149); runtime and standalone `optical-lens` builds passed; harness `off` 7/7, `cycles` 175/175, `defaults` 7/7, `real` 2/2, `optical` 144/144, `optical-off` 14/14 (after correcting how the new disabled-mode check read the mode). A fresh checkout needs the empty folder `test/skin_fixtures/skins/pressed-not-file/controls/scene_next/pressed.png` created by hand, or one HUD skin loader check fails; this predates this work.

**Not closed (follow-up work):**

1. Dynamic thresholds are uncalibrated. Pi p95 at every level (37-43 ms) is above the 36 ms recovery limit with a 5% allowance, so a scene that steps down is unlikely to step back up. Earlier 195 s runs reached 74 C, above the 72 C step-down point. Choosing a fixed level, or `EXPERIENCE_RUNTIME_ADAPTIVE_QUALITY=0`, avoids automatic changes.
2. Automatic switching has never been observed on a Pi; no soak run.
3. Cooldown is a proposal only.
4. Shutdown GPU fault unexplained.
5. HUD thumbnails for Pill Rows show the old geometry.
6. Other scenes have no current Pi measurements against the frame-rate rule.
7. Not deployed to the installation; Pi results come from an isolated copy that predates the default-on change.

```text
WORK ITEM:                  Optical Lens performance and quality tiers (no registry ID)
NEW STATUS:                 IMPLEMENTED; desktop tests and operator-run Pi frame times
WHAT WAS PROVEN:            sections 6, 10 and the Pi results file
WHAT WAS NOT PROVEN:        automatic switching on Pi, thermal behaviour, stability over time, deployment
NEXT GATE:                  Owner / domain review
REGISTRY UPDATE REQUIRED:   YES
```
