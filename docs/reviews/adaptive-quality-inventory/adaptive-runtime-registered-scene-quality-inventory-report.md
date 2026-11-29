# Adaptive Runtime: registered scene and mode quality inventory

> **2026-11-28 close-out:** Optical Lens rows and notes here and in the CSV predate its Pi measurement. Its levels are now
> active by default, Metaballs is disabled on ARM Linux, and Pill Rows geometry changed. See
> `../adaptive-runtime-mode-aware-quality-report.md` sections 10-11.

**To:** Adaptive Runtime & Thermal Resilience Manager · **From:** coding agent (ExperienceRuntime and Scene Engineering) · **Date:** 2026-11-28 · **Method:** read-only source inspection and analysis of existing records. Nothing was built or run.

## 1. TL;DR, identity and coverage

- 14 scenes, 102 rows (101 named modes plus Raw Video, which has no mode model). Single-tier recommendation: 38 rows. Priority counts: P1 14, P2 34, P3 16, P4 6, no change 32.
- **Largest likely opportunities:** Phosphor Contours (as launched it runs full Desktop quality), Quadrant Crosshair and Blueprint `ghost_layers` (full-canvas internal passes plus synchronous readbacks), and the two Optical Lens prototype modes.
- **Several scenes need no tiers:** Temporal Seismograph, Novelty Atlas, Raw Video and most Gallery effects.
- **A generic runtime output scale is not recommended:** most cost is in internal targets or the CPU, and a smaller scene target would not shrink them.
- **Menu gap:** reduced tiers need an opt-in (PiSafe for Contours, the experimental flag for Optical Lens) that production does not set. As launched, no render-quality choice changes any scene.
- **Update (2026-11-28, uncommitted work on top of `cd9eb9e`):** the runtime now resolves tiers per mode with a reported fallback, and Optical Lens Rising Bubbles and Pill Rows are registered behind `EXPERIENCE_RUNTIME_EXPERIMENTAL_QUALITY=1` (desktop only). The menu-gap bullet above and sections 3 and 6 reflect this where marked; other evidence still describes `cd9eb9e`. See `docs/reviews/adaptive-runtime-mode-aware-quality-report.md`.
- **Evidence limit:** the only whole-roster Pi timing covers one mode per scene on an older binary. Every tier below is a candidate, with no measured saving unless cited.

### Source identity

| Item | Value |
|---|---|
| Repository | `apps/myApps/EcopunkVideoCollage`, branch `blueprint-emergence-updates` |
| HEAD | `cd9eb9e471efbf357a80da2ac9a1067e9acf2021` |
| Dirty state at inspection | only untracked `docs/reviews/adaptive-runtime-phase2-evidence/`; this inventory adds its own folder |
| Concurrent edits | none observed in source during the probe |
| Symlinked source | `sketches/experience_runtime/src/BlueprintSceneCore.cpp` links to the `blueprint_emergence` sketch |

### Registration evidence

`ofApp::setup()` (`sketches/experience_runtime/src/ofApp.cpp`) installs the **Production** roster on every branch except the Fragment and Quadrant startup variables, which pass **Full** (the first five scenes only). `ExperienceRuntime::installProductionScenes` (`ExperienceRuntime.cpp:49-101`) registers in ring order: Blob, Temporal, Blueprint, Fragment, Quadrant, then (Production only) CRT, Contours, Shred, Mosaic, Optical, Seismograph, Atlas, Gallery, Raw. Scenes are concrete runtime members; there is no factory. Scene auto-cycle and manual Next/Previous use the same ring.

**Condition to note:** starting with `EXPERIENCE_RUNTIME_FRAGMENT_SCENE` or `EXPERIENCE_RUNTIME_QUADRANT_SCENE` yields a five-scene ring. All other startup variables only choose the first scene. No registered scene is excluded from automatic cycling. The CSV records the Production condition. No platform-conditional registration was found.

| Scene ID | Modes | Default | Selection |
|---|---|---|---|
| blob-region-prototype | 4 | desaturated_background | NextMode / selectMode over kBackgroundModes |
| temporal-fields | 9 | bsp (first pattern) | NextMode over TFComposition patterns (external mode cycle) |
| blueprint_emergence | 6 | ghost_layers | NextMode steps Grammar; refused during DISSOLVE |
| fragment-trail | 4 | time_slice (enum order); ring entered effect_varied | NextMode over FTContentMode (4) |
| quadrant-crosshair | 7 | motion_drift | NextMode: 5 crosshair presets then LINEWORK, RELAY |
| crt-phosphor | 4 | phosphor_portrait / original_phosphor / classic_mono | NextMode steps composition; STRUCTURE (6) and PALETTE (8) are orthogonal selectors |
| phosphor-contours | 4 | topology | NextMode over 4 presets; DENSITY and DECAY selectors |
| shred-reconstruction | 13 | shred | NextMode over 13 modes |
| mosaic-assembly | 14 | OPEN_SLOT_PUZZLE | NextMode over 14 modes |
| optical-lens | 7 | portrait_capsule | NextMode over 7 compositions |
| temporal-seismograph | 5 | line | NextMode over 5 modes; SAMPLE and TIME selectors; history kept across modes |
| novelty-atlas | 6 | field_notes | NextMode over 6 compositions |
| shared-effects-gallery | 18 | desaturate | NextMode over curated canonical effects |
| raw-video | 1 | (none) | no modes; BRIGHTNESS / CONTRAST / SATURATION dials |

Excluded for coverage only: `FakeScene` (not registered), standalone sketches, CRT planned compositions `contour_emission` and `signal_collapse` (`implemented=false`), hidden CRT palette `theme_primary_secondary`, CRT behaviour axis (not exposed by the scene's controls), Gallery `caustics`, splash and maintenance apps, tools. Dials, presets, selectors and Blueprint/Atlas internal variants are not counted as modes.

### Platform conditions that change cost

| Condition | Effect |
|---|---|
| Frame cap | 30 FPS with vsync (`ExperienceRuntime.cpp:643-644`) |
| `PLATFORM_PI` | referenced by MotionExtraction and Quadrant brightness sampling; no build file defines it, so Pi builds take the desktop branches |
| Supervisor | sets no quality variables, so every scene runs its default profile |
| Source video | ingest scales clips above 540 lines down to 540; the ring clip is 960x540. Older assets were not audited |

## 2. Opportunity matrix

`Original` is what the production launch does today. "one tier" means no distinct lower profile is recommended. P1 first, P4 measure first.

| Scene / mode | Support now | Likely cost | Original | Balanced | Aggressive | Conf. | Effort | Priority | Validation |
|---|---|---|---|---|---|---|---|---|---|
| blob-region-prototype/natural_background | none | CPU blob detection every 2nd frame, plus effect fill | video background; detector 320x180 every 2nd frame; max 10 fragments | processEveryNFrames 3 | processEveryNFrames 3 + maxActiveFragments 6 | medium | S | P2 | detector CPU time, track stability, frame p50/p95 per clip |
| blob-region-prototype/desaturated_background | none | CPU blob detection every 2nd frame, plus effect fill | full-frame desaturate pass; detector 320x180/2; max 10 fragments | processEveryNFrames 3 | processEveryNFrames 3 + maxActiveFragments 6 | medium | S | P2 | detector CPU time, track stability, frame p50/p95 per clip |
| blob-region-prototype/no_background | none | CPU blob detection every 2nd frame, plus effect fill | no background; fragments only; detector 320x180/2 | processEveryNFrames 3 | one tier | medium | S | P3 | detector CPU time, track stability, frame p50/p95 per clip |
| blob-region-prototype/analysis_overlay | none | detector + overlay draw calls | effect background + dim + instrument overlay; director changes fragment cap (3-10) and palette over time | processEveryNFrames 3 | processEveryNFrames 3 + cap min(director cap, 6) | medium | S | P3 | detector CPU time, track stability, frame p50/p95 per clip |
| temporal-fields/bsp | none | shared decoder/downscale/upload CPU | 9 patterns over shared 3 s history (about 72 frames, 640x360 CPU pixels), 6 playheads uploaded on demand; BSP split rectangles | playhead pool 6 -> 5 | one tier | low | M | P3 | CPU split (decode, downscale, upload, draw) before choosing knobs |
| temporal-fields/blob_grid | none | full-canvas composite + uploads | 9 patterns over shared 3 s history (about 72 frames, 640x360 CPU pixels), 6 playheads uploaded on demand; grid + full-canvas composite FBO | playhead pool 6 -> 5 | skip composite pass only if proven invisible | low | M | P3 | CPU split (decode, downscale, upload, draw) before choosing knobs |
| temporal-fields/bands | none | uploads; fill is fixed by canvas coverage | 9 patterns over shared 3 s history (about 72 frames, 640x360 CPU pixels), 6 playheads uploaded on demand; 10 bands per zone | bandCount 10 -> 8 | one tier | low | M | P3 | CPU split (decode, downscale, upload, draw) before choosing knobs |
| temporal-fields/column_grid | none | shared uploads | 9 patterns over shared 3 s history (about 72 frames, 640x360 CPU pixels), 6 playheads uploaded on demand; 6 columns | one tier | one tier | low | M | no change | CPU split (decode, downscale, upload, draw) before choosing knobs |
| temporal-fields/telescoping_frames | none | overdraw + uploads | 9 patterns over shared 3 s history (about 72 frames, 640x360 CPU pixels), 6 playheads uploaded on demand; 6 rings (overdraw) | ringCount 6 -> 5 | ringCount 4 | low | M | P3 | CPU split (decode, downscale, upload, draw) before choosing knobs |
| temporal-fields/particle_field | none | overlapping particle fill | 9 patterns over shared 3 s history (about 72 frames, 640x360 CPU pixels), 6 playheads uploaded on demand; up to 60 particles, spawn 1.0/s, sorted, shader | max particles 60 -> 45 | max particles 30 | low | M | P3 | CPU split (decode, downscale, upload, draw) before choosing knobs |
| temporal-fields/ecological_succession | none | shared uploads | 9 patterns over shared 3 s history (about 72 frames, 640x360 CPU pixels), 6 playheads uploaded on demand | one tier | one tier | low | M | no change | CPU split (decode, downscale, upload, draw) before choosing knobs |
| temporal-fields/network_growth | none | node fill + uploads | 9 patterns over shared 3 s history (about 72 frames, 640x360 CPU pixels), 6 playheads uploaded on demand; up to 60 live nodes | maxNodeCount 60 -> 45 | maxNodeCount 30 | low | M | P3 | CPU split (decode, downscale, upload, draw) before choosing knobs |
| temporal-fields/temporal_tides | none | shared uploads | 9 patterns over shared 3 s history (about 72 frames, 640x360 CPU pixels), 6 playheads uploaded on demand | one tier | one tier | low | M | no change | CPU split (decode, downscale, upload, draw) before choosing knobs |
| blueprint_emergence/ghost_layers | none | motion extraction fill + synchronous readback | full classic pipeline with motion extraction 1280x720 x2 + per-frame readback | extraction targets 640x360; readback every 2nd frame; skip unused delayed pass (parity fix, belongs in Original too) | extraction 320x180; readback every 4th frame | medium | M | P1 | update wall time, GPU time, motion look, side-by-side |
| blueprint_emergence/editorial_collage | none | vector/text draws over video; unmeasured | collage elements on 24x13 grid | one tier | one tier | low | S | P4 | frame p50/p95 per grammar (none measured beyond ghost_layers) |
| blueprint_emergence/strata | none | vector/text draws over video; unmeasured | self-contained grammar | one tier | one tier | low | S | P4 | frame p50/p95 per grammar (none measured beyond ghost_layers) |
| blueprint_emergence/contact_sheet | none | vector/text draws over video; unmeasured | 3x2 cells | one tier | one tier | low | S | P4 | frame p50/p95 per grammar (none measured beyond ghost_layers) |
| blueprint_emergence/exploded_view | none | vector/text draws over video; unmeasured | 4-5 displaced parts | one tier | one tier | low | S | P4 | frame p50/p95 per grammar (none measured beyond ghost_layers) |
| blueprint_emergence/section_cut | none | vector/text draws over video; unmeasured | self-contained grammar | one tier | one tier | low | S | P4 | frame p50/p95 per grammar (none measured beyond ghost_layers) |
| fragment-trail/time_slice | none | CPU history/upload; fragment overdraw | 6 playheads over 10 s 640x360 history; up to 11x2 fragments | maxFragments 11 -> 8 | maxFragments 6 (history length unchanged) | low | S | P3 | CPU split first; fragment count sweep |
| fragment-trail/effect_varied | none | CPU history/upload; per-fragment effects | 6 playheads over 10 s 640x360 history; up to 11x2 fragments | maxFragments 11 -> 8 | maxFragments 6 (history length unchanged) | low | S | P3 | CPU split first; fragment count sweep |
| fragment-trail/effect_param_variant | none | CPU history/upload; fragment overdraw | 6 playheads over 10 s 640x360 history; up to 11x2 fragments | maxFragments 11 -> 8 | maxFragments 6 (history length unchanged) | low | S | P3 | CPU split first; fragment count sweep |
| fragment-trail/backdrop_effect | none | full-canvas backdrop effect plus fragments | 6 playheads over 10 s 640x360 history; up to 11x2 fragments | maxFragments 8 | maxFragments 6; cheaper backdrop effect NOT substituted | low | S | P3 | CPU split first; fragment count sweep |
| quadrant-crosshair/motion_drift | none | full-canvas erosion x4 + motion extraction + readback | 4 quadrant erosion FBO pairs at 1280x720; motion extraction 2 x 1280x720 + 160x90 accum, 60-frame history, readback per new frame | erosion targets 640x360; extraction targets 640x360; readback every 2nd frame | erosion 320x180; extraction 320x180; readback every 4th frame | medium | M | P1 | update wall and GPU time; side-by-side ghost layers |
| quadrant-crosshair/motion_scan | none | full-canvas erosion x4 + motion extraction + readback | 4 quadrant erosion FBO pairs at 1280x720; motion extraction 2 x 1280x720 + 160x90 accum, 60-frame history, readback per new frame | erosion targets 640x360; extraction targets 640x360; readback every 2nd frame | erosion 320x180; extraction 320x180; readback every 4th frame | medium | M | P1 | update wall and GPU time; side-by-side ghost layers |
| quadrant-crosshair/motion_hunt | none | full-canvas erosion x4 + motion extraction + readback | 4 quadrant erosion FBO pairs at 1280x720; motion extraction 2 x 1280x720 + 160x90 accum, 60-frame history, readback per new frame | erosion targets 640x360; extraction targets 640x360; readback every 2nd frame | erosion 320x180; extraction 320x180; readback every 4th frame | medium | M | P1 | update wall and GPU time; side-by-side ghost layers |
| quadrant-crosshair/motion_nervous | none | full-canvas erosion x4 + motion extraction + readback | 4 quadrant erosion FBO pairs at 1280x720; motion extraction 2 x 1280x720 + 160x90 accum, 60-frame history, readback per new frame | erosion targets 640x360; extraction targets 640x360; readback every 2nd frame | erosion 320x180; extraction 320x180; readback every 4th frame | medium | M | P1 | update wall and GPU time; side-by-side ghost layers |
| quadrant-crosshair/motion_orbit | none | full-canvas erosion x4 + motion extraction + readback | 4 quadrant erosion FBO pairs at 1280x720; motion extraction 2 x 1280x720 + 160x90 accum, 60-frame history, readback per new frame | erosion targets 640x360; extraction targets 640x360; readback every 2nd frame | erosion 320x180; extraction 320x180; readback every 4th frame | medium | M | P1 | update wall and GPU time; side-by-side ghost layers |
| quadrant-crosshair/linework | none | as above plus line-art effects incl. CPU ridgeline | 4 quadrant erosion FBO pairs at 1280x720; motion extraction 2 x 1280x720 + 160x90 accum, 60-frame history, readback per new frame | erosion targets 640x360; extraction targets 640x360; readback every 2nd frame | erosion 320x180; extraction 320x180; readback every 4th frame | low | M | P1 | update wall and GPU time; side-by-side ghost layers |
| quadrant-crosshair/relay | none | full-canvas erosion x4 + motion extraction + readback | 4 quadrant erosion FBO pairs at 1280x720; motion extraction 2 x 1280x720 + 160x90 accum, 60-frame history, readback per new frame | erosion targets 640x360; extraction targets 640x360; readback every 2nd frame | erosion 320x180; extraction 320x180; readback every 4th frame | medium | M | P1 | update wall and GPU time; side-by-side ghost layers |
| crt-phosphor/phosphor_portrait | Lean signal scale exists (0.75 / 0.5); set at setup only | full-resolution fragment passes (base, composite, mode pass) | Lean, signal 0.5 (default look); Reference for other selectors | none: Original already uses 0.5 | Lean signal 0.375 (new value, unreviewed) | low | M | P2 | current-build timing per path and structure |
| crt-phosphor/raster_excavation | compile-time dial kProductionQuality (Full 0.75 / Reduced 0.5), Lean look only | full-resolution fragment passes (base, composite, mode pass) | Reference + full-res excavation history pair | Reference: base/history at 0.75 linear (new support) | Reference: 0.5 linear (new support; likely visible mask change) | low | L | P2 | current-build timing per path and structure |
| crt-phosphor/phosphor_memory | compile-time dial kProductionQuality (Full 0.75 / Reduced 0.5), Lean look only | full-resolution fragment passes (base, composite, mode pass) | Reference + full-res memory history pair | Reference: base/history at 0.75 linear (new support) | Reference: 0.5 linear (new support; likely visible mask change) | low | L | P2 | current-build timing per path and structure |
| crt-phosphor/signal_columns | compile-time dial kProductionQuality (Full 0.75 / Reduced 0.5), Lean look only | full-resolution fragment passes (base, composite, mode pass) | Reference + full-res column pass | Reference: base/history at 0.75 linear (new support) | Reference: 0.5 linear (new support; likely visible mask change) | low | L | P2 | current-build timing per path and structure |
| phosphor-contours/topology | registered QualityTarget (PiSafe only): original, balanced, performance | full-resolution structure and persistence passes (Desktop) | Desktop quality 1280x720 as launched (registered ID "original" means PiSafe 640x360) | PiSafe contour 640x360 + row-cache | PiSafe contour 480x270 + row-cache | medium | M | P1 | Pi run per mode and level; visual review |
| phosphor-contours/isolines | registered QualityTarget (PiSafe only): original, balanced, performance | full-resolution structure and persistence passes (Desktop) | Desktop quality 1280x720 as launched (registered ID "original" means PiSafe 640x360) | PiSafe contour 640x360 + row-cache | PiSafe contour 480x270 + row-cache | medium | M | P1 | Pi run per mode and level; visual review |
| phosphor-contours/scanlines | registered QualityTarget (PiSafe only): original, balanced, performance | full-resolution structure and persistence passes (Desktop) | Desktop quality 1280x720 as launched (registered ID "original" means PiSafe 640x360) | PiSafe contour 640x360 + row-cache | PiSafe contour 480x270 + row-cache | medium | M | P1 | Pi run per mode and level; visual review |
| phosphor-contours/strata | registered QualityTarget (PiSafe only): original, balanced, performance | full-resolution structure and persistence passes (Desktop) | Desktop quality 1280x720 as launched (registered ID "original" means PiSafe 640x360) | PiSafe contour 640x360 + row-cache | PiSafe contour 480x270 + row-cache | medium | M | P1 | Pi run per mode and level; visual review |
| shred-reconstruction/shred | setup-time env profile "pi" | up to 3 full-frame effect passes + overdraw | 18 strips | internal targets 960x540 | internal targets 640x360, max 1 effect slot | medium | M | P2 | frame p50/p95 with 0, 1, 2 active effects |
| shred-reconstruction/echo | setup-time env profile "pi" | up to 3 full-frame effect passes + overdraw | 16 strips | internal targets 960x540 | internal targets 640x360, max 1 effect slot | medium | M | P2 | frame p50/p95 with 0, 1, 2 active effects |
| shred-reconstruction/scan | setup-time env profile "pi" | up to 3 full-frame effect passes + overdraw | 22 strips | internal targets 960x540 | internal targets 640x360, max 1 effect slot | medium | M | P2 | frame p50/p95 with 0, 1, 2 active effects |
| shred-reconstruction/fault | setup-time env profile "pi" | up to 3 full-frame effect passes + overdraw | 14 strips | internal targets 960x540 | internal targets 640x360, max 1 effect slot | medium | M | P2 | frame p50/p95 with 0, 1, 2 active effects |
| shred-reconstruction/accordion | setup-time env profile "pi" | up to 3 full-frame effect passes + overdraw | 18 strips | internal targets 960x540 | internal targets 640x360, max 1 effect slot | medium | M | P2 | frame p50/p95 with 0, 1, 2 active effects |
| shred-reconstruction/magnet | setup-time env profile "pi" | up to 3 full-frame effect passes + overdraw | strip field; see engine build | internal targets 960x540 | internal targets 640x360, max 1 effect slot | medium | M | P2 | frame p50/p95 with 0, 1, 2 active effects |
| shred-reconstruction/conveyor | setup-time env profile "pi" | up to 3 full-frame effect passes + overdraw | 3 lanes of 10 | internal targets 960x540 | internal targets 640x360, max 1 effect slot | medium | M | P2 | frame p50/p95 with 0, 1, 2 active effects |
| shred-reconstruction/recursive | setup-time env profile "pi" | nested fragment overdraw + effects | 12 strips with nested 5 | internal targets 960x540 | internal targets 640x360, max 1 effect slot | medium | M | P2 | frame p50/p95 with 0, 1, 2 active effects |
| shred-reconstruction/weave | setup-time env profile "pi" | overlapping fragments + effects | 20 strips both axes | internal targets 960x540 | internal targets 640x360, max 1 effect slot | medium | M | P2 | frame p50/p95 with 0, 1, 2 active effects |
| shred-reconstruction/symmetry | setup-time env profile "pi" | up to 3 full-frame effect passes + overdraw | 20 strips | internal targets 960x540 | internal targets 640x360, max 1 effect slot | medium | M | P2 | frame p50/p95 with 0, 1, 2 active effects |
| shred-reconstruction/moire | setup-time env profile "pi" | many thin overlapping stripes | 24-80 stripes by dial (pi cap 48) | internal targets 960x540 | internal targets 640x360, max 1 effect slot | medium | M | P2 | frame p50/p95 with 0, 1, 2 active effects |
| shred-reconstruction/block | setup-time env profile "pi" | up to 3 full-frame effect passes + overdraw | islands over strips (up to 5) | internal targets 960x540 | internal targets 640x360, max 1 effect slot | medium | M | P2 | frame p50/p95 with 0, 1, 2 active effects |
| shred-reconstruction/interrupt | setup-time env profile "pi" | up to 3 full-frame effect passes + overdraw | 20 strips | internal targets 960x540 | internal targets 640x360, max 1 effect slot | medium | M | P2 | frame p50/p95 with 0, 1, 2 active effects |
| mosaic-assembly/OPEN_SLOT_PUZZLE | setup-time env profile "pi" | source+desaturate fill; CPU tessellation | 1280x720 source + desaturate; tiles on 16x9 grid; background black | source/desaturate 960x540 | 640x360 + colour readback 2 Hz | medium | S | P2 | GPU vs CPU split; side-by-side |
| mosaic-assembly/MIRROR_QUARTET | setup-time env profile "pi" | source+desaturate fill; CPU tessellation | 1280x720 source + desaturate; tiles on 16x9 grid; background black | source/desaturate 960x540 | 640x360 + colour readback 2 Hz | medium | S | P2 | GPU vs CPU split; side-by-side |
| mosaic-assembly/KALEIDOSCOPE_FIELD | setup-time env profile "pi" | source+desaturate fill; CPU tessellation | 1280x720 source + desaturate; tiles on 16x9 grid; background solid | source/desaturate 960x540 | 640x360 + colour readback 2 Hz | medium | S | P2 | GPU vs CPU split; side-by-side |
| mosaic-assembly/CHROMATIC_OCCUPATION | setup-time env profile "pi" | source+desaturate fill; CPU tessellation | 1280x720 source + desaturate; tiles on 16x9 grid; background desaturated | source/desaturate 960x540 | 640x360 + colour readback 2 Hz | medium | S | P2 | GPU vs CPU split; side-by-side |
| mosaic-assembly/DISSOLVING_GRID | setup-time env profile "pi" | source+desaturate fill; CPU tessellation | 1280x720 source + desaturate; tiles on 16x9 grid; background black | source/desaturate 960x540 | 640x360 + colour readback 2 Hz | medium | S | P2 | GPU vs CPU split; side-by-side |
| mosaic-assembly/ECHO_MATRIX | setup-time env profile "pi" | source+desaturate fill; CPU tessellation | 1280x720 source + desaturate; tiles on 16x9 grid; background desaturated | source/desaturate 960x540 | 640x360 + colour readback 2 Hz | medium | S | P2 | GPU vs CPU split; side-by-side |
| mosaic-assembly/CHECKERBOARD_EXCHANGE | setup-time env profile "pi" | source+desaturate fill; CPU tessellation | 1280x720 source + desaturate; tiles on 16x9 grid; background black | source/desaturate 960x540 | 640x360 + colour readback 2 Hz | medium | S | P2 | GPU vs CPU split; side-by-side |
| mosaic-assembly/CELLULAR_GROWTH | setup-time env profile "pi" | source+desaturate fill; CPU tessellation | 1280x720 source + desaturate; tiles on 16x9 grid; background desaturated | source/desaturate 960x540 | 640x360 + colour readback 2 Hz | medium | S | P2 | GPU vs CPU split; side-by-side |
| mosaic-assembly/HIERARCHICAL_MOSAIC | setup-time env profile "pi" | source+desaturate fill; CPU tessellation | 1280x720 source + desaturate; tiles on 16x9 grid; background solid | source/desaturate 960x540 | 640x360 + colour readback 2 Hz | medium | S | P2 | GPU vs CPU split; side-by-side |
| mosaic-assembly/CHROMATIC_EXCAVATION | setup-time env profile "pi" | source+desaturate fill; CPU tessellation | 1280x720 source + desaturate; tiles on 16x9 grid; background video | source/desaturate 960x540 | 640x360 + colour readback 2 Hz | medium | S | P2 | GPU vs CPU split; side-by-side |
| mosaic-assembly/DOMINO_TRANSLATION | setup-time env profile "pi" | source+desaturate fill; CPU tessellation | 1280x720 source + desaturate; tiles on 16x9 grid; background black | source/desaturate 960x540 | 640x360 + colour readback 2 Hz | medium | S | P2 | GPU vs CPU split; side-by-side |
| mosaic-assembly/SYMMETRY_COLLAPSE | setup-time env profile "pi" | source+desaturate fill; CPU tessellation | 1280x720 source + desaturate; tiles on 16x9 grid; background solid | source/desaturate 960x540 | 640x360 + colour readback 2 Hz | medium | S | P2 | GPU vs CPU split; side-by-side |
| mosaic-assembly/TRAVELING_APERTURE | setup-time env profile "pi" | source+desaturate fill; CPU tessellation | 1280x720 source + desaturate; tiles on 16x9 grid; background solid | source/desaturate 960x540 | 640x360 + colour readback 2 Hz | medium | S | P2 | GPU vs CPU split; side-by-side |
| mosaic-assembly/BLOCK_SLIDE | setup-time env profile "pi" | source+desaturate fill; CPU tessellation | 1280x720 source + desaturate; tiles on 16x9 grid; background desaturated | source/desaturate 960x540 | 640x360 + colour readback 2 Hz | medium | S | P2 | GPU vs CPU split; side-by-side |
| optical-lens/portrait_capsule | registered single tier under the experimental flag; lower requests fall back to original | per-pixel lens shader area | 2 lenses, large capsule | one tier | one tier | low | M | no change | current-build timing per composition; stats path and area fraction |
| optical-lens/specimen_lens | registered single tier under the experimental flag; lower requests fall back to original | per-pixel lens shader area | 2-3 lenses, one large | one tier | one tier | low | M | no change | current-build timing per composition; stats path and area fraction |
| optical-lens/drift_field | registered single tier under the experimental flag; lower requests fall back to original | per-pixel lens shader area | 1-4 lenses by dial | one tier | one tier | low | M | no change | current-build timing per composition; stats path and area fraction |
| optical-lens/rising_bubbles | registered, experimental opt-in: original / balanced / aggressive | per-pixel lens shader area | 3-12 bubbles by dial | bubbleFraction 0.75 (minimum 3) | bubbleFraction 0.5 (minimum 3) | medium | S | P1 | Pi timing per tier (proposal in the mode-aware report); visual review |
| optical-lens/metaballs | registered single tier under the experimental flag; lower requests fall back to original | full-frame merged SDF with exp per lens per pixel | 7 merged lenses, forced full-frame pass | lens pass at 0.75 linear into a new FBO, upscaled | 0.5 linear | low | M | P2 | current-build timing per composition; stats path and area fraction |
| optical-lens/pill_rows | registered, experimental opt-in: original / balanced / aggressive | per-pixel lens shader area | 24 pills (4 per row) | 3 per row | 2 per row | medium | S | P1 | Pi timing per tier (proposal in the mode-aware report); visual review |
| optical-lens/bounce | registered single tier under the experimental flag; lower requests fall back to original | per-pixel lens shader area | 2-8 balls by dial | one tier | one tier | low | M | no change | current-build timing per composition; stats path and area fraction |
| temporal-seismograph/line | none | shared runtime floor (video, HUD) | line gate curtain | one tier | one tier | medium | none | no change | none for tiers |
| temporal-seismograph/zigzag | none | shared runtime floor (video, HUD) | segmented curtain | one tier | one tier | low | none | no change | none for tiers |
| temporal-seismograph/horizontal | none | shared runtime floor (video, HUD) | horizontal curtain | one tier | one tier | medium | none | no change | none for tiers |
| temporal-seismograph/dual-fall | none | shared runtime floor (video, HUD) | two strips | one tier | one tier | medium | none | no change | none for tiers |
| temporal-seismograph/radial | none | full-frame polar shader | full-frame polar shader over history | one tier | one tier | low | none | P4 | timing of the radial pass |
| novelty-atlas/field_notes | none | shared runtime floor | video + annotations | one tier | one tier | medium | none | no change | none for tiers |
| novelty-atlas/contact_sheet | none | shared runtime floor | up to 5 specimens, desaturate | one tier | one tier | low | none | no change | none for tiers |
| novelty-atlas/lens | none | shared runtime floor | 512x288 crop + chromatic aberration | one tier | one tier | low | none | no change | none for tiers |
| novelty-atlas/split_reveal | none | shared runtime floor | reduced plate + enlargement | one tier | one tier | low | none | no change | none for tiers |
| novelty-atlas/differential | none | shared runtime floor | several 256x144 blend passes + heatmap | one tier | one tier | low | none | no change | none for tiers |
| novelty-atlas/color_trays | none | shared runtime floor | video + cards | one tier | one tier | low | none | no change | none for tiers |
| shared-effects-gallery/desaturate | none | 1 sample | 1280x720 source copy + 1280x720 effect pass + draw; periodic raw reveal | one tier | one tier | low | S | no change | per-effect timing |
| shared-effects-gallery/invert | none | 1 sample | 1280x720 source copy + 1280x720 effect pass + draw; periodic raw reveal | one tier | one tier | low | S | no change | per-effect timing |
| shared-effects-gallery/solarize | none | 1 sample | 1280x720 source copy + 1280x720 effect pass + draw; periodic raw reveal | one tier | one tier | low | S | no change | per-effect timing |
| shared-effects-gallery/scanlines | none | 1 sample | 1280x720 source copy + 1280x720 effect pass + draw; periodic raw reveal | one tier | one tier | low | S | no change | per-effect timing |
| shared-effects-gallery/recolor | none | 1 sample | 1280x720 source copy + 1280x720 effect pass + draw; periodic raw reveal | one tier | one tier | low | S | no change | per-effect timing |
| shared-effects-gallery/threshold | none | 1 sample | 1280x720 source copy + 1280x720 effect pass + draw; periodic raw reveal | one tier | one tier | low | S | no change | per-effect timing |
| shared-effects-gallery/dither | none | 2 sample sites + pattern math | 1280x720 source copy + 1280x720 effect pass + draw; periodic raw reveal | one tier | one tier | low | S | no change | per-effect timing |
| shared-effects-gallery/channelshift | none | 3 samples | 1280x720 source copy + 1280x720 effect pass + draw; periodic raw reveal | one tier | one tier | low | S | no change | per-effect timing |
| shared-effects-gallery/heatmap_recolor | none | 1 sample + palette math | 1280x720 source copy + 1280x720 effect pass + draw; periodic raw reveal | one tier | one tier | low | S | no change | per-effect timing |
| shared-effects-gallery/hue_rotate | none | 1 sample + colour math | 1280x720 source copy + 1280x720 effect pass + draw; periodic raw reveal | one tier | one tier | low | S | no change | per-effect timing |
| shared-effects-gallery/ascii_solarpunk | none | 2 samples + glyph math | 1280x720 source copy + 1280x720 effect pass + draw; periodic raw reveal | effect target 960x540, raw reveal from full-res source | effect target 640x360 | low | S | P3 | per-effect timing |
| shared-effects-gallery/bioluminescence | none | 3 sample sites | 1280x720 source copy + 1280x720 effect pass + draw; periodic raw reveal | effect target 960x540, raw reveal from full-res source | effect target 640x360 | low | S | P3 | per-effect timing |
| shared-effects-gallery/chromatic_aberration | none | 3 samples | 1280x720 source copy + 1280x720 effect pass + draw; periodic raw reveal | one tier | one tier | low | S | no change | per-effect timing |
| shared-effects-gallery/edge_glow | none | 9 samples | 1280x720 source copy + 1280x720 effect pass + draw; periodic raw reveal | effect target 960x540, raw reveal from full-res source | effect target 640x360 | low | S | P3 | per-effect timing |
| shared-effects-gallery/ink_outlines | none | 3 sample sites | 1280x720 source copy + 1280x720 effect pass + draw; periodic raw reveal | one tier | one tier | low | S | no change | per-effect timing |
| shared-effects-gallery/pixel_drift | none | 1 sample + noise math | 1280x720 source copy + 1280x720 effect pass + draw; periodic raw reveal | one tier | one tier | low | S | no change | per-effect timing |
| shared-effects-gallery/pixel_sorting | none | 17-iteration sample loop | 1280x720 source copy + 1280x720 effect pass + draw; periodic raw reveal | effect target 960x540, raw reveal from full-res source | effect target 640x360 | low | S | P3 | per-effect timing |
| shared-effects-gallery/water_refraction | none | 1 sample + wave math | 1280x720 source copy + 1280x720 effect pass + draw; periodic raw reveal | one tier | one tier | low | S | no change | per-effect timing |
| raw-video/(none) | none | shared video upload and HUD | 1280x720 intermediate + 1 draw (+ adjust shader off identity) | one tier | one tier | medium | S | no change | A/B of direct draw if pursued |

## 3. Per-scene and per-mode detail

Values are read from current source. Anything not stated is unknown. Allocation formats are RGBA8 unless noted. Acknowledgement for every candidate: the scene reports a profile only after its resources or counts are in place (`QualityTarget::effectiveQualityProfile`). Rollback is returning to the previous profile at the same between-frames boundary.

**How each candidate would be acknowledged and applied**

| Knob family | Apply boundary | Acknowledge by | History / resources |
|---|---|---|---|
| Element counts, cadence | between frames | stored count in force | none; fade where the scene already fades |
| Internal target size (no history) | between frames, build new target before dropping old | allocated size and status | transient extra target |
| Internal target size with history | same | same | history cleared or explicitly rescaled; visible discontinuity |
| Decoder history length | not recommended live | n/a | reset and refill |

### Blob (`blob-region-prototype`)

Evidence: sketches/experience_runtime/src/BlobProductionScene.cpp:21-27,164-195; sketches/blob-region-prototype/src/BlobSceneCore.cpp; shared/src/BlobDetector.h:36-47; shared/src/BlobDetector.cpp:80; shared/src/VideoRegionEffectRenderer.cpp:20-34

- CPU detector on decoder pixels: 320x180 analysis, every 2nd frame, abs-diff, erode 1 / dilate 2 (per-clip presets override threshold, area and morphology), up to 12 blobs; then tracker.
- Up to 10 region fragments, each with a single-pass effect chosen under an effect-cost budget (cap 10.00); direct draw at full alpha, 3-stage scratch path while fading.
- Scratch FBO pair grows to the largest request (1280x720 RGBA8 observed in the ring log) for the background effect; a second pair serves fragments.
- Draw target 1280x720; no scene-owned history.

| Mode ID | Name | Visual risk | Safe application / transition | Eligibility | Recommendation |
|---|---|---|---|---|---|
| natural_background | Natural Background | low-medium: box motion updates less often | none (CPU settings; no reallocation) | candidate only; not eligible (unimplemented, unmeasured) | Cadence only. Keep analysis size so per-clip presets stay valid. |
| desaturated_background | Desaturated Background | low-medium: box motion updates less often | none (CPU settings; no reallocation) | candidate only; not eligible (unimplemented, unmeasured) | Best Blob candidate (production default mode). |
| no_background | No Background | low-medium: box motion updates less often | none (CPU settings; no reallocation) | candidate only; not eligible (unimplemented, unmeasured) | Two tiers. |
| analysis_overlay | Analysis Overlay | medium: director composition must keep priority over the tier cap | none (CPU settings; no reallocation) | candidate only; not eligible (unimplemented, unmeasured) | Apply the tier cap as an upper bound on the director value, never replace it. |

### Temporal Fields (`temporal-fields`)

Evidence: sketches/temporal-fields/src/TemporalSceneCore.cpp:30-75; sketches/temporal-fields/src/TFSettings.h:45-92,183-197; shared/src/TimeOffsetVideoBuffer.cpp:189-325; sketches/experience_runtime/src/TemporalProductionScene.cpp:70-135

- A second decoder (follower of the canonical selection, DEC-014) is downscaled on the CPU to 640x360 into a 3 s history; 8 quantise bands; 6 playhead textures uploaded when changed.
- Patterns draw video fragments plus ambient texture, moire underlay and HUD layers; transitions snapshot into two full-canvas FBOs (TFComposition.cpp:88-148).
- Inactive release closes the decoder and drops history; activation reloads and refills.
- Ring p50 44.2 ms with high CPU in update and draw (shared by all patterns): decoder + downscale + uploads, a hypothesis.

| Mode ID | Name | Visual risk | Safe application / transition | Eligibility | Recommendation |
|---|---|---|---|---|---|
| bsp | BSP | medium: temporal offsets are the mode identity | low for counts; high if history size changes (reset and refill) | candidate only; not eligible (unimplemented, unmeasured) | Profile the shared history/upload cost first; element counts second. |
| blob_grid | Blob Grid | medium: temporal offsets are the mode identity | low for counts; high if history size changes (reset and refill) | candidate only; not eligible (unimplemented, unmeasured) | Profile the shared history/upload cost first; element counts second. |
| bands | Bands | medium: temporal offsets are the mode identity | low for counts; high if history size changes (reset and refill) | candidate only; not eligible (unimplemented, unmeasured) | Profile the shared history/upload cost first; element counts second. |
| column_grid | Column Grid | medium: temporal offsets are the mode identity | low for counts; high if history size changes (reset and refill) | not applicable (single tier) | Profile the shared history/upload cost first; element counts second. |
| telescoping_frames | Telescoping Frames | medium: temporal offsets are the mode identity | low for counts; high if history size changes (reset and refill) | candidate only; not eligible (unimplemented, unmeasured) | Profile the shared history/upload cost first; element counts second. |
| particle_field | Particle Field | medium: temporal offsets are the mode identity | low for counts; high if history size changes (reset and refill) | candidate only; not eligible (unimplemented, unmeasured) | Profile the shared history/upload cost first; element counts second. |
| ecological_succession | Ecological Succession | medium: temporal offsets are the mode identity | low for counts; high if history size changes (reset and refill) | not applicable (single tier) | Profile the shared history/upload cost first; element counts second. |
| network_growth | Network Growth | medium: temporal offsets are the mode identity | low for counts; high if history size changes (reset and refill) | candidate only; not eligible (unimplemented, unmeasured) | Profile the shared history/upload cost first; element counts second. |
| temporal_tides | Temporal Tides | medium: temporal offsets are the mode identity | low for counts; high if history size changes (reset and refill) | not applicable (single tier) | Profile the shared history/upload cost first; element counts second. |

### Blueprint Emergence (`blueprint_emergence`)

Evidence: sketches/blueprint_emergence/src/BlueprintSceneCore.cpp:129-157,249-345; shared/src/MotionExtraction.cpp:34-45,97-120,197-206; sketches/blueprint_emergence/src/BEFragment.cpp:360-400; sketches/blueprint_emergence/src/BESettings.h:301

- ghost_layers runs MotionExtraction on each live-texture update: two extraction passes into 1280x720 targets (the 640x360 branch needs PLATFORM_PI, which no build file defines), accumulate 160x90, a 60-frame 160x90 history, and a synchronous readToPixels every frame.
- Blueprint draws only the accumulation result; no use of the delayed-frame result was found.
- Other grammars return early: no motion extraction, annotations or erosion; they draw the shared texture only.
- Erosion FBOs are allocated but bypassed. Up to 4 fragments; effect overlays use fragment-sized FBO pairs.
- Ring (ghost_layers): update wall 29.9 ms against 10.8 ms CPU, consistent with a readback stall (hypothesis; the wait can move elsewhere).
- Identity note: hudStatus can report modeId "perpetual" while the catalog ID stays ghost_layers (BlueprintProductionScene.cpp:127-129); the classic composition can pick that cycle variant at cycle start. Selection must use catalog IDs.

| Mode ID | Name | Visual risk | Safe application / transition | Eligibility | Recommendation |
|---|---|---|---|---|---|
| ghost_layers | Ghost Layers (classic; includes perpetual variant) | low-medium: softer motion glow; shared class also used by Quadrant | medium: FBO reallocation clears motion history; fragments holding the motion texture must be re-pointed | candidate only; not eligible (unimplemented, unmeasured) | Quick win: parity fix first, then resolution/cadence. MotionExtraction lacks a size parameter today. |
| editorial_collage | Editorial Collage | low | low | not applicable (single tier) | No tier until measured. |
| strata | Strata | low | low | not applicable (single tier) | No tier until measured. |
| contact_sheet | Contact Sheet | low | low | not applicable (single tier) | No tier until measured. |
| exploded_view | Exploded View | low | low | not applicable (single tier) | No tier until measured. |
| section_cut | Section Cut | low | low | not applicable (single tier) | No tier until measured. |

### Fragment Trail (`fragment-trail`)

Evidence: sketches/experience_runtime/src/FragmentProductionScene.cpp; sketches/fragment-trail/src/FTFragmentPool.h:47,78; sketches/fragment-trail/src/FTBackgroundLayer.cpp:40-62; shared/src/TimeOffsetVideoBuffer.h:34-40; shared/src/TimeOffsetVideoBuffer.cpp:189-325

- Dedicated follower decoder, 640x360 CPU history of maxHistorySeconds 10 (about 240 frames; about 166 MB per source comment), 6 playhead textures.
- Background video layer, up to maxFragments 11 x trail 2 fragments, optional per-fragment effect shader, hex-grid and radar overlays.
- Ring (effect_varied): p50 39.0 ms, CPU about 17-19 ms in update and in draw: history downscale and uploads suspected.

| Mode ID | Name | Visual risk | Safe application / transition | Eligibility | Recommendation |
|---|---|---|---|---|---|
| time_slice | Time Slice | medium: shorter, sparser trail | low: live count setting; changing history size would reset the trail | candidate only; not eligible (unimplemented, unmeasured) | Fragment count only; do not shorten history until profiled. |
| effect_varied | Effect Varied | medium: shorter, sparser trail | low: live count setting; changing history size would reset the trail | candidate only; not eligible (unimplemented, unmeasured) | Fragment count only; do not shorten history until profiled. |
| effect_param_variant | Effect Param Variant | medium: shorter, sparser trail | low: live count setting; changing history size would reset the trail | candidate only; not eligible (unimplemented, unmeasured) | Fragment count only; do not shorten history until profiled. |
| backdrop_effect | Backdrop Effect | medium: shorter, sparser trail | low: live count setting; changing history size would reset the trail | candidate only; not eligible (unimplemented, unmeasured) | Fragment count only; do not shorten history until profiled. |

### Quadrant Crosshair (`quadrant-crosshair`)

Evidence: sketches/experience_runtime/src/QuadrantProductionScene.cpp:70-140; sketches/quadrant-crosshair/src/QuadrantSceneCore.cpp:95-200; sketches/quadrant-crosshair/src/MotionExtraction.cpp:9-60,196-205; sketches/quadrant-crosshair/src/Quadrant.cpp:40-60,160-182,184-245; sketches/quadrant-crosshair/src/QuadrantManager.h:37; sketches/quadrant-crosshair/src/CrosshairSystem.cpp:9-13

- Every update runs an erosion pass for each of 4 quadrants into full-canvas RGBA FBOs (8 targets, 4 full-frame passes).
- Per new video frame: two full-canvas motion extraction passes, accumulate and history at 160x90, synchronous readback.
- Draw: motion overlay, then per quadrant (scissored) erosion layer, raw video, shader slots; HUD layer off; 24x18 grid texture upload.
- Ring (motion_drift): p50 47.9 ms, update wall 38.2 ms against 11.5 ms CPU: GPU wait inside update (hypothesis: erosion fill + readback).
- The five motion presets share rendering; they differ in crosshair motion and therefore pacing.

| Mode ID | Name | Visual risk | Safe application / transition | Eligibility | Recommendation |
|---|---|---|---|---|---|
| motion_drift | DRIFT | low-medium: softer ghost and motion layers; erosion must stay quadrant-aligned | medium: reallocation clears erosion and motion history | candidate only; not eligible (unimplemented, unmeasured) | Highest-value resolution target after Contours: internal ghost layers only. |
| motion_scan | SCAN | low-medium: softer ghost and motion layers; erosion must stay quadrant-aligned | medium: reallocation clears erosion and motion history | candidate only; not eligible (unimplemented, unmeasured) | Highest-value resolution target after Contours: internal ghost layers only. |
| motion_hunt | HUNT | low-medium: softer ghost and motion layers; erosion must stay quadrant-aligned | medium: reallocation clears erosion and motion history | candidate only; not eligible (unimplemented, unmeasured) | Highest-value resolution target after Contours: internal ghost layers only. |
| motion_nervous | NERVOUS | low-medium: softer ghost and motion layers; erosion must stay quadrant-aligned | medium: reallocation clears erosion and motion history | candidate only; not eligible (unimplemented, unmeasured) | Highest-value resolution target after Contours: internal ghost layers only. |
| motion_orbit | ORBIT | low-medium: softer ghost and motion layers; erosion must stay quadrant-aligned | medium: reallocation clears erosion and motion history | candidate only; not eligible (unimplemented, unmeasured) | Highest-value resolution target after Contours: internal ghost layers only. |
| linework | LINEWORK | low-medium: softer ghost and motion layers; erosion must stay quadrant-aligned | medium: reallocation clears erosion and motion history | candidate only; not eligible (unimplemented, unmeasured) | Highest-value resolution target after Contours: internal ghost layers only. |
| relay | RELAY | low-medium: softer ghost and motion layers; erosion must stay quadrant-aligned | medium: reallocation clears erosion and motion history | candidate only; not eligible (unimplemented, unmeasured) | Highest-value resolution target after Contours: internal ghost layers only. |

### CRT Phosphor (`crt-phosphor`)

Evidence: sketches/experience_runtime/src/CrtPhosphorScene.cpp:20-180; shared/src/crt-phosphor/CrtRegistries.h:24-40,189-210; shared/src/crt-phosphor/CrtPhosphorPipeline.h:249-300,460-545,580-740

- Both pipelines are allocated at setup and not released on deactivate.
- Lean path (only Portrait x Original x Classic Mono): picture signal at production scale 0.5, bloom pair, two full-res history targets, mask lookup.
- Reference path (everything else): full-res source, base and two history targets, bloom pair; mode-local full-res pair (Excavation, Memory) or mode output (Columns).
- Selectors change the path: any non-default structure or palette moves Portrait onto the Reference path.
- Ring p50 63.6 ms predates promotion of the reduced Lean default (PI-005, 2026-11-26).

| Mode ID | Name | Visual risk | Safe application / transition | Eligibility | Recommendation |
|---|---|---|---|---|---|
| phosphor_portrait | Phosphor Portrait | medium: phosphor structure aliases when downscaled | medium: reallocation clears persistence | candidate only; not eligible (unimplemented, unmeasured) | Two tiers at most. Never present 0.75 as a lower tier: it costs more than Original. |
| raster_excavation | Raster Excavation | medium: phosphor structure aliases when downscaled | medium: reallocation clears persistence | candidate only; not eligible (unimplemented, unmeasured) | Defer Reference scaling until measured. |
| phosphor_memory | Phosphor Memory | medium: phosphor structure aliases when downscaled | medium: reallocation clears persistence | candidate only; not eligible (unimplemented, unmeasured) | Defer Reference scaling until measured. |
| signal_columns | Signal Columns | medium: phosphor structure aliases when downscaled | medium: reallocation clears persistence | candidate only; not eligible (unimplemented, unmeasured) | Defer Reference scaling until measured. |

### Phosphor Contours (`phosphor-contours`)

Evidence: sketches/experience_runtime/src/PhosphorContoursScene.cpp:40-200; shared/src/phosphor-contours/PhosphorContoursPipeline.h:105-168,260-460,545-575; shared/src/phosphor-contours/PhosphorContoursParams.h:82-110; shared/src/phosphor-contours/README.md

- Production launch (supervisor sets no variables) is Desktop quality: source, contour, raster, 2 history, final at 1280x720; structure and bloom at 320x180; 2 bloom pairs; persistence.
- PiSafe: contour 640x360 (current), 480x270 or 320x180; structure/bloom 160x90; 1 bloom pair; no persistence. Row-cache raster optional.
- Passes: luma, 2 blur pairs, structure, raster, accumulate (when persisting), bright, bloom, final; a 16x9 synchronous readback every 8 frames.
- Runtime adapter registered: original/balanced/performance = 640x360 / 480x270 / 320x180, available only under PiSafe.

| Mode ID | Name | Visual risk | Safe application / transition | Eligibility | Recommendation |
|---|---|---|---|---|---|
| topology | TOPOLOGY | high for Desktop->PiSafe (persistence and resolution); low-medium between PiSafe levels | low between PiSafe levels (verified live on desktop for original/balanced and the 320x180 level); high for Desktop<->PiSafe (full reallocation, history reset) | registered, opt-in by PiSafe; not Pi qualified | Decide the ID mapping (Desktop as Original) before enabling on Pi. 320x180 stays unmeasured and unreviewed. |
| isolines | ISOLINES | high for Desktop->PiSafe (persistence and resolution); low-medium between PiSafe levels | low between PiSafe levels (verified live on desktop for original/balanced and the 320x180 level); high for Desktop<->PiSafe (full reallocation, history reset) | registered, opt-in by PiSafe; not Pi qualified | Decide the ID mapping (Desktop as Original) before enabling on Pi. 320x180 stays unmeasured and unreviewed. |
| scanlines | SCANLINES | high for Desktop->PiSafe (persistence and resolution); low-medium between PiSafe levels | low between PiSafe levels (verified live on desktop for original/balanced and the 320x180 level); high for Desktop<->PiSafe (full reallocation, history reset) | registered, opt-in by PiSafe; not Pi qualified | Decide the ID mapping (Desktop as Original) before enabling on Pi. 320x180 stays unmeasured and unreviewed. |
| strata | STRATA | high for Desktop->PiSafe (persistence and resolution); low-medium between PiSafe levels | low between PiSafe levels (verified live on desktop for original/balanced and the 320x180 level); high for Desktop<->PiSafe (full reallocation, history reset) | registered, opt-in by PiSafe; not Pi qualified | Decide the ID mapping (Desktop as Original) before enabling on Pi. 320x180 stays unmeasured and unreviewed. |

### Shred Reconstruction (`shred-reconstruction`)

Evidence: sketches/experience_runtime/src/ShredReconstructionScene.cpp:41-212; sketches/experience_runtime/src/ShredEngine.h:66-95,410,505-610,952-965,1247-1260

- Source and desaturate at 1280x720, plus up to 2 active effect passes into their own 1280x720 targets (4 targets allocated); fragments are batched textured quads per source texture.
- Existing switch EXPERIENCE_RUNTIME_SHRED_QUALITY=pi (setup only): targets 640x360, strip counts about 65%, fewer structures, and effects restricted to those marked piSafe (no such mark found, so likely none).
- Fill dominates: desaturate plus up to 2 full-frame effects; strip counts change CPU and vertices only.

| Mode ID | Name | Visual risk | Safe application / transition | Eligibility | Recommendation |
|---|---|---|---|---|---|
| shred | Shred / Misassembly | medium: softer fragments | medium: reallocate 4 targets between frames; engine layout must NOT be rebuilt | candidate only; not eligible (unimplemented, unmeasured) | Split the existing profile: render scale only for tiers; do not change strip counts or effect eligibility live. |
| echo | Echo Wave | medium: softer fragments | medium: reallocate 4 targets between frames; engine layout must NOT be rebuilt | candidate only; not eligible (unimplemented, unmeasured) | Split the existing profile: render scale only for tiers; do not change strip counts or effect eligibility live. |
| scan | Venetian Reconstruction | medium: softer fragments | medium: reallocate 4 targets between frames; engine layout must NOT be rebuilt | candidate only; not eligible (unimplemented, unmeasured) | Split the existing profile: render scale only for tiers; do not change strip counts or effect eligibility live. |
| fault | Fault Line | medium: softer fragments | medium: reallocate 4 targets between frames; engine layout must NOT be rebuilt | candidate only; not eligible (unimplemented, unmeasured) | Split the existing profile: render scale only for tiers; do not change strip counts or effect eligibility live. |
| accordion | Accordion | medium: softer fragments | medium: reallocate 4 targets between frames; engine layout must NOT be rebuilt | candidate only; not eligible (unimplemented, unmeasured) | Split the existing profile: render scale only for tiers; do not change strip counts or effect eligibility live. |
| magnet | Magnetic Sorting | medium: softer fragments | medium: reallocate 4 targets between frames; engine layout must NOT be rebuilt | candidate only; not eligible (unimplemented, unmeasured) | Split the existing profile: render scale only for tiers; do not change strip counts or effect eligibility live. |
| conveyor | Cascade / Conveyor | medium: softer fragments | medium: reallocate 4 targets between frames; engine layout must NOT be rebuilt | candidate only; not eligible (unimplemented, unmeasured) | Split the existing profile: render scale only for tiers; do not change strip counts or effect eligibility live. |
| recursive | Recursive Shred | medium: softer fragments | medium: reallocate 4 targets between frames; engine layout must NOT be rebuilt | candidate only; not eligible (unimplemented, unmeasured) | Split the existing profile: render scale only for tiers; do not change strip counts or effect eligibility live. |
| weave | Cross-Weave | medium: softer fragments | medium: reallocate 4 targets between frames; engine layout must NOT be rebuilt | candidate only; not eligible (unimplemented, unmeasured) | Split the existing profile: render scale only for tiers; do not change strip counts or effect eligibility live. |
| symmetry | False Symmetry | medium: softer fragments | medium: reallocate 4 targets between frames; engine layout must NOT be rebuilt | candidate only; not eligible (unimplemented, unmeasured) | Split the existing profile: render scale only for tiers; do not change strip counts or effect eligibility live. |
| moire | Moire Stack | medium: softer fragments | medium: reallocate 4 targets between frames; engine layout must NOT be rebuilt | candidate only; not eligible (unimplemented, unmeasured) | Split the existing profile: render scale only for tiers; do not change strip counts or effect eligibility live. |
| block | Block + Shred | medium: softer fragments | medium: reallocate 4 targets between frames; engine layout must NOT be rebuilt | candidate only; not eligible (unimplemented, unmeasured) | Split the existing profile: render scale only for tiers; do not change strip counts or effect eligibility live. |
| interrupt | Interrupted Reconstruction | medium: softer fragments | medium: reallocate 4 targets between frames; engine layout must NOT be rebuilt | candidate only; not eligible (unimplemented, unmeasured) | Split the existing profile: render scale only for tiers; do not change strip counts or effect eligibility live. |

### Mosaic Assembly (`mosaic-assembly`)

Evidence: sketches/experience_runtime/src/MosaicAssemblyScene.cpp:35-215; sketches/experience_runtime/src/MosaicEngine.h:31-60,288-292

- Source and desaturate passes at 1280x720 every frame, 16x9 colour downscale with synchronous readback at 4 Hz.
- Tiles are tessellated on the CPU into two meshes (opaque core plus antialiased rim), up to 640 tiles plus ghosts.
- Existing switch EXPERIENCE_RUNTIME_MOSAIC_QUALITY=pi (setup only): 640x360 source/desaturate, readback 2 Hz; the engine flag is stored but unused.
- Ring (open-slot): p50 30.4, p95 42.8 ms, draw CPU about 12 ms (tessellation suspected).

| Mode ID | Name | Visual risk | Safe application / transition | Eligibility | Recommendation |
|---|---|---|---|---|---|
| OPEN_SLOT_PUZZLE | Open-Slot Puzzle | low: source clip is 960x540 or smaller | low: reallocate 2 targets between frames; layout and timers untouched | candidate only; not eligible (unimplemented, unmeasured) | Quick win: same knob serves all modes. Skip the desaturate pass where neither background nor tiles use it (parity). |
| MIRROR_QUARTET | Mirror Quartet | low: source clip is 960x540 or smaller | low: reallocate 2 targets between frames; layout and timers untouched | candidate only; not eligible (unimplemented, unmeasured) | Quick win: same knob serves all modes. Skip the desaturate pass where neither background nor tiles use it (parity). |
| KALEIDOSCOPE_FIELD | Kaleidoscope Field | low: source clip is 960x540 or smaller | low: reallocate 2 targets between frames; layout and timers untouched | candidate only; not eligible (unimplemented, unmeasured) | Quick win: same knob serves all modes. Skip the desaturate pass where neither background nor tiles use it (parity). |
| CHROMATIC_OCCUPATION | Chromatic Occupation | low: source clip is 960x540 or smaller | low: reallocate 2 targets between frames; layout and timers untouched | candidate only; not eligible (unimplemented, unmeasured) | Quick win: same knob serves all modes. Skip the desaturate pass where neither background nor tiles use it (parity). |
| DISSOLVING_GRID | Dissolving Grid | low: source clip is 960x540 or smaller | low: reallocate 2 targets between frames; layout and timers untouched | candidate only; not eligible (unimplemented, unmeasured) | Quick win: same knob serves all modes. Skip the desaturate pass where neither background nor tiles use it (parity). |
| ECHO_MATRIX | Echo Matrix | low: source clip is 960x540 or smaller | low: reallocate 2 targets between frames; layout and timers untouched | candidate only; not eligible (unimplemented, unmeasured) | Quick win: same knob serves all modes. Skip the desaturate pass where neither background nor tiles use it (parity). |
| CHECKERBOARD_EXCHANGE | Checkerboard Exchange | low: source clip is 960x540 or smaller | low: reallocate 2 targets between frames; layout and timers untouched | candidate only; not eligible (unimplemented, unmeasured) | Quick win: same knob serves all modes. Skip the desaturate pass where neither background nor tiles use it (parity). |
| CELLULAR_GROWTH | Cellular Growth | low: source clip is 960x540 or smaller | low: reallocate 2 targets between frames; layout and timers untouched | candidate only; not eligible (unimplemented, unmeasured) | Quick win: same knob serves all modes. Skip the desaturate pass where neither background nor tiles use it (parity). |
| HIERARCHICAL_MOSAIC | Hierarchical Mosaic | low: source clip is 960x540 or smaller | low: reallocate 2 targets between frames; layout and timers untouched | candidate only; not eligible (unimplemented, unmeasured) | Quick win: same knob serves all modes. Skip the desaturate pass where neither background nor tiles use it (parity). |
| CHROMATIC_EXCAVATION | Chromatic Excavation | medium: full-frame video background softens | low: reallocate 2 targets between frames; layout and timers untouched | candidate only; not eligible (unimplemented, unmeasured) | Quick win: same knob serves all modes. Skip the desaturate pass where neither background nor tiles use it (parity). |
| DOMINO_TRANSLATION | Domino Translation | low: source clip is 960x540 or smaller | low: reallocate 2 targets between frames; layout and timers untouched | candidate only; not eligible (unimplemented, unmeasured) | Quick win: same knob serves all modes. Skip the desaturate pass where neither background nor tiles use it (parity). |
| SYMMETRY_COLLAPSE | Symmetry Collapse | low: source clip is 960x540 or smaller | low: reallocate 2 targets between frames; layout and timers untouched | candidate only; not eligible (unimplemented, unmeasured) | Quick win: same knob serves all modes. Skip the desaturate pass where neither background nor tiles use it (parity). |
| TRAVELING_APERTURE | Traveling Aperture | low: source clip is 960x540 or smaller | low: reallocate 2 targets between frames; layout and timers untouched | candidate only; not eligible (unimplemented, unmeasured) | Quick win: same knob serves all modes. Skip the desaturate pass where neither background nor tiles use it (parity). |
| BLOCK_SLIDE | Block Slide | low: source clip is 960x540 or smaller | low: reallocate 2 targets between frames; layout and timers untouched | candidate only; not eligible (unimplemented, unmeasured) | Quick win: same knob serves all modes. Skip the desaturate pass where neither background nor tiles use it (parity). |

### Optical Lens (`optical-lens`)

Evidence: sketches/experience_runtime/src/OpticalLensScene.cpp:41-200; shared/src/optical-lens/LensDirector.h:26-40,150-165,215-470; shared/src/optical-lens/OpticalLensRenderer.h:46-150; shared/src/optical-lens/OpticalLensShaders.h:50-225

- No scene FBOs. A cheap base pass, then the lens shader inside each visible lens rectangle; one full-frame lens pass instead in merge mode or when rectangles exceed 80% of the frame.
- Lens shader: loop over submitted lenses per pixel, 3 dispersion samples plus base sample, fixed shading math.
- QualityTarget registered with the adaptive runtime only with EXPERIENCE_RUNTIME_EXPERIMENTAL_QUALITY=1 (experimental): rising_bubbles and pill_rows offer original, balanced, aggressive; other modes offer original only and report a fallback. setCullOffscreen is not called by the scene.
- Ring (portrait_capsule): p50 72.4 ms, wait concentrated after draw (GPU bound); whether that binary had region rendering is unknown.

| Mode ID | Name | Visual risk | Safe application / transition | Eligibility | Recommendation |
|---|---|---|---|---|---|
| portrait_capsule | PORTRAIT CAPSULE | medium | none unless a lower-resolution target is added | not applicable (single tier) | One tier: lens count is the identity. |
| specimen_lens | SPECIMEN LENS | medium | none unless a lower-resolution target is added | not applicable (single tier) | One tier. |
| drift_field | DRIFT FIELD | medium | none unless a lower-resolution target is added | not applicable (single tier) | One tier; the user dial already controls count. |
| rising_bubbles | RISING BUBBLES | medium | none: lenses fade in/out; layout and random sequence unchanged | experimental (desktop verified); not eligible for production or Pi | Registered. Measure before any eligibility. Aggressive can look sparse. |
| metaballs | METABALLS | medium: softer rims and video outside lenses unless composited | medium: new target | candidate only; not eligible (unimplemented, unmeasured) | Only mode where a scaled pass is plausible; verify net saving after the added upscale. |
| pill_rows | PILL ROWS | medium | none: fade | experimental (desktop verified); not eligible for production or Pi | Registered. Measure before any eligibility. Balanced stays on the full-frame path in the desktop check. |
| bounce | BOUNCE | medium | none unless a lower-resolution target is added | not applicable (single tier) | One tier; the user dial controls count. |

### Temporal Seismograph (`temporal-seismograph`)

Evidence: shared/src/temporal-seismograph/SeismographEngine.h:14-20,123-200,231-300,327-386; shared/src/temporal-seismograph/SeismographCore.h:22-60,196-205

- One 512x720 history FBO written one column per tick (256 columns per 6-24 s window); 96x54 CPU analysis; no readback; a handful of textured quads and lines.
- Inactive release frees the history.

| Mode ID | Name | Visual risk | Safe application / transition | Eligibility | Recommendation |
|---|---|---|---|---|---|
| line | LINE | none | none | not applicable (single tier) | Single tier: ring p50 is at the Raw Video floor in LINE. |
| zigzag | ZIGZAG | none | none | not applicable (single tier) | Single tier: ring p50 is at the Raw Video floor in LINE. |
| horizontal | HORIZONTAL | none | none | not applicable (single tier) | Single tier: ring p50 is at the Raw Video floor in LINE. |
| dual-fall | DUAL FALL | none | none | not applicable (single tier) | Single tier: ring p50 is at the Raw Video floor in LINE. |
| radial | RADIAL | none | none | not applicable (single tier) | Measure before considering a tier. |

### Novelty Atlas (`novelty-atlas`)

Evidence: shared/src/novelty-atlas/AtlasEngine.h:12-26,94-200,246-520; shared/src/novelty-atlas/AtlasCore.h:41-54,233-246; shared/src/novelty-atlas/AtlasEffects.h

- 96x56 CPU analysis at 8 Hz on decoder pixels (no GPU readback); small specimen FBOs 256x144; lens target 512x288; line meshes and text.
- Colour Trays runs only the colour pipeline.

| Mode ID | Name | Visual risk | Safe application / transition | Eligibility | Recommendation |
|---|---|---|---|---|---|
| field_notes | FIELD NOTES | none | none | not applicable (single tier) | Single tier. |
| contact_sheet | CONTACT SHEET | none | none | not applicable (single tier) | Single tier. |
| lens | LENS | none | none | not applicable (single tier) | Single tier. |
| split_reveal | SPLIT REVEAL | none | none | not applicable (single tier) | Single tier. |
| differential | DIFFERENTIAL | none | none | not applicable (single tier) | Single tier. |
| color_trays | COLOR TRAYS | none | none | not applicable (single tier) | Single tier. |

### Shared Effects Gallery (`shared-effects-gallery`)

Evidence: sketches/experience_runtime/src/SharedEffectsGalleryScene.cpp:25-260; shared/assets/video-effects/single-pass/*.glsl; shared/src/video-effects/catalog/DefaultVideoEffectCatalog.cpp

- Source into 1280x720 FBO, one canonical single-pass effect into a second 1280x720 FBO, then draw; reveal re-draws a source strip.
- Roster is filtered at setup: caustics excluded (not safe for automatic selection); any effect marked piSafe=false by knowledge data would be excluded (none found). 18 modes.

| Mode ID | Name | Visual risk | Safe application / transition | Eligibility | Recommendation |
|---|---|---|---|---|---|
| desaturate | Desaturate | medium for pixel-structured effects | low: reallocate between frames | not applicable (single tier) | Single tier; apply the shared parity fix only if measured useful. |
| invert | Invert | medium for pixel-structured effects | low: reallocate between frames | not applicable (single tier) | Single tier; apply the shared parity fix only if measured useful. |
| solarize | Solarize | medium for pixel-structured effects | low: reallocate between frames | not applicable (single tier) | Single tier; apply the shared parity fix only if measured useful. |
| scanlines | Scanlines | medium for pixel-structured effects | low: reallocate between frames | not applicable (single tier) | Single tier; apply the shared parity fix only if measured useful. |
| recolor | Recolor | medium for pixel-structured effects | low: reallocate between frames | not applicable (single tier) | Single tier; apply the shared parity fix only if measured useful. |
| threshold | Threshold | medium for pixel-structured effects | low: reallocate between frames | not applicable (single tier) | Single tier; apply the shared parity fix only if measured useful. |
| dither | Dither | medium for pixel-structured effects | low: reallocate between frames | not applicable (single tier) | Single tier; apply the shared parity fix only if measured useful. |
| channelshift | Channel Shift | medium for pixel-structured effects | low: reallocate between frames | not applicable (single tier) | Single tier; apply the shared parity fix only if measured useful. |
| heatmap_recolor | Heatmap Recolor | medium for pixel-structured effects | low: reallocate between frames | not applicable (single tier) | Single tier; apply the shared parity fix only if measured useful. |
| hue_rotate | Hue Rotate | medium for pixel-structured effects | low: reallocate between frames | not applicable (single tier) | Single tier; apply the shared parity fix only if measured useful. |
| ascii_solarpunk | ASCII Solarpunk | medium for pixel-structured effects | low: reallocate between frames | candidate only; not eligible (unimplemented, unmeasured) | Candidate only if measured slow; pixel-unit parameters must scale with the target. |
| bioluminescence | Bioluminescence | medium for pixel-structured effects | low: reallocate between frames | candidate only; not eligible (unimplemented, unmeasured) | Candidate only if measured slow; pixel-unit parameters must scale with the target. |
| chromatic_aberration | Chromatic Aberration | medium for pixel-structured effects | low: reallocate between frames | not applicable (single tier) | Single tier; apply the shared parity fix only if measured useful. |
| edge_glow | Edge Glow | medium for pixel-structured effects | low: reallocate between frames | candidate only; not eligible (unimplemented, unmeasured) | Candidate only if measured slow; pixel-unit parameters must scale with the target. |
| ink_outlines | Ink Outlines | medium for pixel-structured effects | low: reallocate between frames | not applicable (single tier) | Single tier; apply the shared parity fix only if measured useful. |
| pixel_drift | Pixel Drift | medium for pixel-structured effects | low: reallocate between frames | not applicable (single tier) | Single tier; apply the shared parity fix only if measured useful. |
| pixel_sorting | Pixel Sorting | medium for pixel-structured effects | low: reallocate between frames | candidate only; not eligible (unimplemented, unmeasured) | Candidate only if measured slow; pixel-unit parameters must scale with the target. |
| water_refraction | Water Refraction | medium for pixel-structured effects | low: reallocate between frames | not applicable (single tier) | Single tier; apply the shared parity fix only if measured useful. |

### Raw Video (`raw-video`)

Evidence: sketches/experience_runtime/src/RawVideoScene.cpp:68-127

- Video into a 1280x720 FBO, then drawn to the runtime target; a single adjust shader only when a dial is off identity.

| Mode ID | Name | Visual risk | Safe application / transition | Eligibility | Recommendation |
|---|---|---|---|---|---|
| (none) | (no mode model) | none | none | not applicable (single tier) | Single tier. Optional parity fix: draw straight to the runtime target. A lower target adds work. |


## 4. Resolution cross-cut

Layers: decoder (clip size) → scene source copy → analysis → internal targets → runtime scene target (`nativeRenderSize`, 1280x720) → HUD viewport. In HUD layout the viewport crops and scales the scene to roughly 0.7 linear on a 1280x720 window (media viewport 768x504, cover-fit; from the Fragment adapter's geometry note); immersive mode shows it full window. Area ratios: 1.0 = 100%, 0.75 = 56.25%, 0.5 = 25%. They are pixel ratios, not FPS predictions.

| Scene | Where scaling would happen | Work actually avoided | Verdict |
|---|---|---|---|
| Contours | contour target (exists); Desktop→PiSafe changes all internals | structure pass only between PiSafe levels; much more across profiles | worthwhile |
| Quadrant | erosion and extraction targets | 4 + 2 full-canvas passes | worthwhile candidate |
| Blueprint ghost_layers | extraction targets | 2 full-canvas passes (1 appears unused) | worthwhile |
| Blueprint other grammars | none | nothing | no |
| CRT | Lean signal (exists), Reference targets (new) | base, mode and composite fill | measure first |
| Shred, Mosaic | source and effect targets (exist behind env) | effect fill | worthwhile |
| Gallery | effect target | effect fill; adds an upscale and needs full-res raw reveal | only heavy effects |
| Optical | would need a new target | lens fill; adds an upscale pass | Metaballs only, unproven |
| Temporal, Fragment | history frames are already 640x360 | changing it resets history | no |
| Blob | analysis 320x180; presets depend on it | detector CPU | change cadence, not size |
| Seismograph, Atlas | already small | little | no |
| **Raw Video** | identity path: video → 1280x720 FBO → scene target | a **smaller** intermediate still writes it and then upscales; it can only add or break even. Drawing the video directly to the scene target removes a pass with identical framing (verify pixels) | no tiers; optional parity fix |

**Shared boundary:** changing decoder resolution or `VideoPlaybackService` is not proposed (DEC-013). The runtime scene FBO is reallocated only on the activation frame (`ExperienceRuntime.cpp:1242-1257`), and the Scene/HUD contract gives that ownership to the runtime. A generic output scale would therefore need a contract-level proposal, would leave full-resolution internal passes unchanged in the scenes above, and is not recommended. Raw Video should not be declared a cooldown candidate from ring rank alone.

## 5. Existing measurements

**M1: 14-scene ring, ROCK Pi**, one run, two circuits, 1280x720 window, one clip (`media.auto.40d022de`, 960x540), mode and media auto-cycle off, binary SHA-256 `3a83ecd1…` (diagnostic package, older than current source), run of 2026-11-20. Archive `OC-003-ring-original-frame-evidence.tar.gz` (SHA-256 `5569a896bce7459a44db196a119c3f27f844087ffc2afd9349a5ea9243ba4986`; its file checksums verify; its provenance note calls the recovery partial because scene-tag counts disagree). Recomputed here from non-excluded frames, milliseconds. Peaks in its telemetry: CPU 78.75 °C, GPU 75 °C, GPU cooling state 2.

| Scene | Mode measured | Frames | p50 | p95 | p99 | update wall p50 | draw wall p50 | post-draw wall p50 |
|---|---|---|---|---|---|---|---|---|
| novelty-atlas | field_notes | 1489 | 23.18 | 26.59 | 28.07 | 8.39 | 7.18 | 9.03 |
| temporal-seismograph | line | 1425 | 24.31 | 27.7 | 29.24 | 8.1 | 8.99 | 8.18 |
| raw-video | (none) | 1405 | 24.67 | 28.33 | 29.7 | 8.12 | 7.38 | 10.49 |
| shared-effects-gallery | desaturate | 1320 | 26.18 | 30.24 | 31.77 | 8.11 | 7.29 | 11.84 |
| blob-region-prototype | desaturated_background | 1218 | 28.4 | 34.19 | 37.47 | 9.5 | 7.9 | 10.34 |
| mosaic-assembly | OPEN_SLOT_PUZZLE | 1118 | 30.38 | 42.78 | 45.3 | 8.49 | 11.98 | 9.56 |
| shred-reconstruction | shred | 1078 | 32.73 | 40.41 | 42.21 | 8.47 | 7.55 | 17.67 |
| fragment-trail | effect_varied | 899 | 39.01 | 48.54 | 53.25 | 17.75 | 19.43 | 1.29 |
| blueprint_emergence | ghost_layers | 878 | 39.32 | 44.43 | 47.0 | 29.87 | 8.38 | 0.74 |
| temporal-fields | bsp | 688 | 44.16 | 54.41 | 58.48 | 19.07 | 23.18 | 1.24 |
| quadrant-crosshair | motion_drift | 724 | 47.94 | 52.95 | 56.3 | 38.24 | 8.7 | 0.81 |
| crt-phosphor | phosphor_portrait | 557 | 63.62 | 66.82 | 68.12 | 8.29 | 7.36 | 47.73 |
| optical-lens | portrait_capsule | 493 | 72.36 | 77.24 | 78.55 | 7.12 | 6.21 | 58.91 |
| phosphor-contours | topology | 339 | 107.89 | 121.82 | 124.05 | 8.34 | 8.5 | 89.56 |

Reading it: Raw Video's 24.7 ms approximates a shared floor (video update and HUD draw of about 7-8 ms CPU each, plus presentation). Large post-draw time (Contours, Optical, CRT) points to GPU load; large update wall time with low update CPU (Quadrant, Blueprint) points to a GPU wait inside update. Component medians do not add up to total medians.

| Ref | Measurement | Build / conditions | Limit |
|---|---|---|---|
| M2 | Contours PiSafe row-cache: 19.07 FPS at 640x360, 20.76 at 480x270 | ROCK Pi 4B, binary `b98a1f07…`, owner-reported (pipeline README) | predates cleanup; mode not stated; 320x180 unmeasured |
| M3 | CRT Lean signal 0.75 → 0.5: median 40.47 → 38.71 ms | PI-005, four 150 s runs, Neon Drip | campaign files no longer retained (work registry) |
| M4 | CRT `mask_lut` off/on: 42.26 → 40.80 ms | PI-004 Gate B | same; now always on |
| M5 | Blob detector about 14-15 ms per frame | cited in the BLOB-002 prompt (work registry) | board and build not recorded there |

**Gaps:** no per-mode Pi timing beyond M1's one mode per scene; no current-build whole-roster run; no GPU-time or per-pass data; Optical's prototype tiers have no Pi record I found. The desktop adaptive runs used injected telemetry and say nothing about cost.

## 6. Runtime integration fit

Status after the mode-aware work.

| Topic | Behaviour now | Remaining gap |
|---|---|---|
| Application | per-scene default list plus per-capability lists; apply between frames, and again before the draw if the mode changed | none found |
| Mode-specific availability | `qualityCapabilityKey()` (catalog mode ID) selects the list | no scene uses selector-dependent keys yet |
| Mode change while reduced | pending request cancelled; frame evidence and warm-up restart; thermal history, rate limit and failure budget kept | none found |
| Unsupported tier | best eligible at or below, else cheapest eligible, reported as a fallback; never requested from the scene | not shown in the HUD |
| Eligibility | per profile: eligible and experimental flags | no profile is production or Pi qualified |
| Activation / re-entry | scene keeps its level | Contours and Optical only |
| Original | Contours still registers `original` = PiSafe 640x360 | mapping migration not done |
| Acknowledgement | the profile limit in force; Optical lens counts converge over a fade | none |
| Controller thresholds | degrade 45 ms, recover 36 ms, uncalibrated | in M1 four scenes' medians exceed 45 ms |

**Tier C:** none of the candidates needs a change to `IEcopunkScene`, the HUD contract or video playback. The per-mode profile change stays inside runtime-internal headers. A generic output scale, or any change to shared decoder behaviour, would need a proposal.

## 7. Backlog

**Top candidates**

| # | Candidate | Why | Risk | Evidence |
|---|---|---|---|---|
| 1 | Contours: settle the profile mapping and make PiSafe reachable | adapter exists; as launched it is the slowest scene in M1 | visible look change | M1, M2 |
| 2 | Optical: Rising Bubbles and Pill Rows (**registered, experimental**) | next step is measurement | gain unmeasured | M1 (other mode) |
| 3 | Blueprint ghost_layers: remove the unused delayed pass, then scale extraction and throttle readback | first step should be pixel-identical | shared MotionExtraction class | source; M1 stall pattern |
| 4 | Quadrant: half-resolution erosion and extraction | six full-canvas passes | softer ghost layers | source; M1 |
| 5 | Mosaic (then Shred): live internal render scale | knob already exists behind a setup variable | low-medium | source |

| Class | Items |
|---|---|
| Quick wins | 2; Blueprint parity fix; Mosaic render scale; Optical offscreen cull (parity); Blob detector cadence |
| Medium | 1; 3 (scaling); 4; Shred render scale; mode-aware profiles in the runtime |
| Defer | CRT Reference scaling, Optical Metaballs scaled pass, Temporal and Fragment (profile CPU first), heavy Gallery effects |
| No change | Seismograph (measure Radial only), Atlas, Raw Video, most Gallery effects |

**Shared helper:** a "build new target, validate, swap" helper is justified once a second scene scales internal targets (Contours already does it). No other shared mechanism is warranted yet.

## 8. Minimal validation plan (needs separate authorization)

1. Per candidate, same clip, seed, mode, dials and 1280x720 viewport; baseline and candidate in isolated runs, alternating order, at least two each.
2. Record frame-time median and p95, update/draw/post-draw CPU and wall time, and on the Pi CPU and GPU temperature and cooling state. GPU time where available.
3. Resource check: FBO and texture counts and resident memory across 10 transitions; no growth.
4. Visual: same-frame captures for each tier; owner judges acceptability.
5. Transition checks: apply and roll back mid-animation, change mode while reduced, leave and re-enter, forced allocation failure.
6. First measure what is unknown: a current-build ring covering every mode.
7. Keep synthetic, desktop and Pi evidence separate; only Pi runs can make a tier eligible.

## 9. Session close

**Files inspected:** `ofApp.cpp`, `main.cpp`, `ExperienceRuntime.{h,cpp}` (registration, cadence, FBO, quality), the 14 scene adapters, their engines and pipelines under `shared/src` and the sibling sketches (relevant sections, not every line), selected effect shaders and the catalog, supervisor script, Phase 0-1 and Phase 2 reports, work registry entries, Decision Log (DEC-013/014/016 excerpts) and Scene/HUD contract (search excerpts), the M1 archive (extracted to a scratch directory).

**Files created:** this report and `adaptive-runtime-registered-scene-quality-inventory.csv`.

**Coverage gaps:** internal draw costs of the Blueprint non-classic grammars, several Temporal patterns, Quadrant effect pools and Shred Magnetic Sorting were not traced line by line; their rows say low confidence or one tier. The Scene/HUD contract was not read in full. The adaptive controller's behaviour is taken from the current headers and Phase reports.

**Deviations:** the assignment names an Aggressive tier; the shipped menu calls it Performance (setting ID `performance`). Reports are placed in `docs/reviews/adaptive-quality-inventory/`.

**Blockers:** none for the inventory.

**Decisions requested**
1. For Contours, is production Original the Desktop quality (making PiSafe levels the reduced tiers)?
2. Resolved: unavailable tiers now fall back and report it.
3. Authorize a current-build, per-mode Pi measurement before any new tier is made eligible?

**Next action:** domain review, then the parity fixes and the Optical registration as the first bounded slice.

```text
WORK ITEM:                  Registered scene and mode quality inventory (no registry ID)
NEW STATUS:                 report delivered; no source change
WHAT WAS PROVEN:            roster and mode coverage from source; M1 figures recomputed from the archive
WHAT WAS NOT PROVEN:        any tier saving, visual acceptability, current-build performance, Pi eligibility
NEXT GATE:                  Domain-manager review
REGISTRY UPDATE REQUIRED:   YES
```
