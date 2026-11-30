# Mosaic and Shred render-scale levels: direction check

**To:** Architecture Manager · **Date:** 2026-11-29 · **Prepared by:** implementing coding agent (this is a self-assessment, not an independent review)

**Full detail:** [implementation report](adaptive-quality-mosaic-shred-report.md) · [evidence folder](adaptive-quality-mosaic-shred-evidence/)

## 1. Summary and decisions requested

Mosaic Assembly and Shred Reconstruction can now switch live between 1280x720 (Original), 960x540 (Balanced) and 640x360 (Performance) internal rendering. The work is verified on desktop, off by default, uncommitted and not deployed.

**Assessment:** the implementation stayed inside the existing adaptive-quality design. Its value on the target hardware is unproven: nothing here has been measured on a ROCK Pi.

| # | Decision requested | Recommendation |
|---|---|---|
| 1 | Is the next step a Pi screening run at Original only? | Yes. It shows which cases need a lower level at all (about 45 minutes) |
| 2 | Should further scenes wait for Pi results from these two? | Yes. Avoid repeating the work before the benefit is known |
| 3 | Is a small per-effect pixel-scaling table inside the Shred scene acceptable? | Accept for this gated work; decide on a shared-catalog proposal before any level reaches production |
| 4 | Does Dynamic threshold calibration need its own work item before more levels become eligible? | Yes (see section 5) |
| 5 | Should this work receive a registry entry? | Yes; it has no registry ID |

## 2. Where the work stands

| Item | State |
|---|---|
| Modes covered | 27 (14 Mosaic, 13 Shred), all effective at all three levels: 81 of 81 on desktop |
| Original level | Pixel-identical to the previous code (`fc05858`) on sampled frames |
| Unit tests | All passed (adaptive 440/440) |
| New desktop modes | 308/308; gates off 5/5; legacy `pi` setting 9/9 |
| Older desktop modes, including Optical Lens and Contours | All passed |
| Repeated switching and forced allocation failure | No GL object or memory growth observed; failure keeps the previous level |
| Production | Unchanged. Levels require `EXPERIENCE_RUNTIME_MOSAIC_TIERS=1` or `EXPERIENCE_RUNTIME_SHRED_TIERS=1` |
| Pi build, frame rate, temperature, stability | **Not established** |
| Dynamic switching on hardware | **Not established** |

Unit tests and the older desktop modes ran before a final diagnostic addition to Shred (section 3). The three new desktop modes ran on the final source.

## 3. Architecture fit and deviations

**Kept**
- Reuses `SceneQualityRegistry`, `AdaptiveQualityRuntime` and `QualityTarget`. No frozen contract change, controller redesign or global Dynamic default change.
- Scene-local change: only render targets resize. Strip counts, effect timing, tessellation and colour readback cadence are unchanged.
- Existing `*_QUALITY=pi` settings keep precedence; the new levels report unavailable under them.
- Shared video-effect shaders are unchanged; the drift check passes.

**Added or departed**
- Two new headers (`RenderScaleProfiles.h`, `RenderScaleTargets.h`) intended for reuse.
- Shred scales some pixel-unit effect parameters through its own table, derived from catalog defaults. This sits outside the shared effect service.
- Pixel-unit appearance is not preserved for every effect (section 4).
- A diagnostic setting, `EXPERIENCE_RUNTIME_SHRED_EFFECT_POOL`, was added so Pi runs can limit which effects are active. It does nothing when unset.
- Builds and tests ran in a clean copy (`fc05858` plus this work). The working tree does not build because of unrelated, unfinished HUD work.
- No Linux or ARM build has been made.

## 4. Visual review and performance evidence

**Visual.** The owner reviewed the Shred effect comparison sheet and found the levels virtually identical except for dither. The sheet shows scaled-down images. Image-difference figures also flagged scanlines (uneven at Balanced), edge glow, ink outlines and threshold, so fine patterns should be checked at full size on the installation screen. Mosaic's tile colour shift at Performance (mean difference 4.99, maximum 28) has no recorded owner review.

**Dither** remains open: accept the difference, skip it at reduced levels, or change the shared shader under a separate proposal.

**Desktop draw time** (median of draw plus `glFinish`, ms; not Pi evidence, excludes decode, update and display):

| Case | Original | Balanced | Performance |
|---|---:|---:|---:|
| Mosaic Open-Slot | 0.685 | 0.672 | 0.672 |
| Mosaic Hierarchical | 0.649 | 0.519 | 0.424 |
| Shred, no effects | 0.526 | 0.374 | 0.271 |
| Shred, two effects | 1.322 | 0.878 | 0.566 |

Open-Slot barely changed, so lower resolution may not help tile-heavy modes. No shader code was optimized.

## 5. Next steps and risks

**Proposed sequence**
1. Pi screening at Original, eight cases. Existing proposed gates: 95th-percentile frame time at most 66.7 ms; median preferably at most 50 ms.
2. Paired runs at all three levels only for cases that are slow or hot (about 32 minutes per case).
3. Keep a lower level only if it improves median by at least 5 % over the next higher one in both orders, does not worsen 95th percentile by more than 2 %, passes visual review and runs without faults. Merge or drop the rest.
4. Dynamic switching, soak testing and thermal policy as separate work.

**Limits of the plan:** representative cases do not certify all 27 modes; only `pixel_sorting` and `edge_glow` are exercised; 60-second windows give early temperature readings only; update, draw and display costs are not separated.

**Risks**
- On the Optical Lens Pi results, 95th-percentile frame times (37-43 ms) sat above the 36 ms recovery limit with its 5 % allowance, so a scene that steps down under Dynamic is unlikely to step back up. Temperatures in earlier runs also passed the 72 C step-down point. Thresholds are uncalibrated.
- After optimization, lower Optical Lens levels gave small gains (Rising Bubbles median 35.7 ms at Original, 32.7-33.2 ms lower). Render-scale levels here may prove similarly marginal.
- A Panfrost GPU fault seen during Optical Lens testing is unexplained.
- Metaballs is disabled on the Pi; Phosphor Contours levels are unmeasured there.
- The new evidence folder is about 44 MB; decide what to commit.

## Session close

```text
WORK ITEM:                    Adaptive Runtime Batch 1, Mosaic and Shred render-scale levels (no registry ID)
PREVIOUS STATUS:              candidate only (inventory)
NEW STATUS:                   IMPLEMENTED (uncommitted, gated off)
WHAT CHANGED:                 live render-scale levels for two scenes, tests, evidence, Pi plan
WHAT WAS PROVEN:              desktop behaviour, rollback, resource stability, regressions
WHAT WAS NOT PROVEN:          Pi build, performance, thermals, stability, Dynamic on hardware, full visual acceptance
NEW EVIDENCE:                 implementation report and evidence folder
NEW RISKS:                    reduced-size effect appearance; Mosaic colour shift; possible low benefit
NEW BLOCKERS:                 Pi run not yet performed; working tree build broken by unrelated HUD work
NEXT ACTION:                  Pi screening run
NEXT GATE:                    hardware qualification
REGISTRY UPDATE REQUIRED:     YES
ROADMAP UPDATE REQUIRED:      NO
DECISION LOG UPDATE REQUIRED: NO (reassess after decisions 2-4)
ARCHITECTURE HANDOFF REQUIRED: YES (this direction check)
```
