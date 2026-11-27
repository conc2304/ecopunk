# Novelty Atlas (`novelty-atlas`)

A cinematic instrument that notices **regional visual change** in the playing video, selects one changed *area*,
examines it (magnified live crop + elbow leader), and leaves short-lived specimens. It measures image change only:
no semantic recognition, no optical flow, no object tracking. A ripple, reflection or moving branch can legitimately
be selected; broad change (cut / flash / pan) is only ever labelled "broad visual change".

Files: `AtlasCore.h` (OF-free detector, state machine, geometry; unit-tested), `AtlasEngine.h` (OF: specimen FBOs,
drawing), production adapter `sketches/experience_runtime/src/NoveltyAtlasScene.{h,cpp}`, standalone
`sketches/novelty-atlas/`, tests `sketches/experience_runtime/test/novelty_atlas_tests.cpp`.

## Compositions (NEXT MODE steps them; the detector is identical in all)
| Mode | Presentation | Shared effect | Specimens shown |
|---|---|---|---|
| FIELD NOTES | floating window (~30% width) + elbow leader, 2 thumbs | none | 2 |
| CONTACT SHEET | proof strip on a safe edge: live tile + frozen tiles with real ages | `desaturate` on frozen tiles | up to 5 |
| LENS | region magnified x1.6 in place under a bezel, frame dims, frustum lines | `chromatic_aberration` on the lens image | 0 |
| SPLIT REVEAL | frame shrinks to a plate; live sample enlarged in an editorial column + trace + 2 chips | none | 2 |
| DIFFERENTIAL | window shows 2x |now - entry| (fixed-function blending, no shader) | `heatmap_recolor` | 0 (ENTRY / NOW chips) |
| COLOR TRAYS (`color_trays`, mode 6/6) | up to 3 floating cards: live crop + equal flat swatch + Cnn id, marker + elbow leader per fixed 3x2-cell region. Inspects COLOR, not change: no grid, no events, no history, no novelty analysis runs | none | n/a |

COLOR TRAYS details are in `AtlasColor.h` (representative colour = mean in linear light re-encoded to sRGB, OKLab distance, 32 safe-area candidates, 3-5 s dwell, persistence/hysteresis, generation token). Mode switches keep media and playback; both pipelines restart cleanly and only the active mode analyses. RECONFIGURE inside COLOR TRAYS reseeds the colour selection and never switches mode. RECONFIGURE elsewhere cycles the sensitivity variant (STANDARD / SENSITIVE / CALM) and re-baselines. Effects go through the canonical
`VideoEffectService` (`AtlasEffects.h`); if one fails to load that composition draws untreated.

## Detection (all constants in `AtlasCore.h`)
| Item | Value |
|---|---|
| Analysis image | 96x56 RGB of the **visible cover crop** (exactly 8x8 px per grid cell), 8 Hz, new decoded frames only |
| Grid | 12 x 7 |
| Per-cell signal | `dev` = deviation from slow baseline (luma or mean RGB), `diff` = mean abs per-pixel luma difference vs previous sample; `inst = max(map(dev), map(diff))`, fixed floors/full-scales (no per-window rescale) |
| Baseline | EMA, tau 2 / 3 / 4 s (SENSITIVE / STANDARD / CALM); scored **before** it is updated |
| Smoothing / hysteresis | attack 0.15 s, release 0.5 s; enter 0.40 / exit 0.20 (STANDARD) |
| Persistence | a cell's raw score must stay >= exit for 0.4 s (STANDARD; 1-sample gap tolerated); candidate = >=2 mature cells (or 1 strong), <=30 cells, 4-connected components, <=6 kept |
| Ranking | 0.55 mean + 0.30 peak + 0.15 concentration - recency penalty (events < 6 s old overlapping the spot) |
| Broad change | >=50 % of cells strong in one sample -> Settling (baseline re-seeded each sample until calm for 1.5 s); no events meanwhile |
| Discontinuities | first frame, media change, seek/loop wrap, reactivation, >1 s stall -> next image only seeds the baseline (events/specimens cleared except for a pure stall) |
| Selected region | fixed in source coordinates for the whole inspection; reduced to the strongest 3x2-cell window if the candidate is bigger, then fitted to 16:9 (>=2 cells wide) |

Clock: "active time" = sum of capped (0.25 s) per-update dt while media is flowing; used for persistence, cooldown,
inspection length, baseline adaptation and every displayed specimen age ("n s ago").

## State machine
Unavailable -> Warming (1 s) -> Surveying -> Inspecting (4 s, early release after 1.2 s of low activity in the fixed rect) ->
Releasing (0.6 s fade, cooldown 2 s) -> Surveying; Settling after broad change. RECONFIGURE cycles STANDARD / SENSITIVE / CALM
(enter 0.40/0.30/0.50, persistence 0.4/0.3/0.5 s, inspect 4/3/5 s, cooldown 2/1.5/3 s) and re-baselines.

## Coordinates
`ViewMap` is the single source<->display transform (cover crop, centred, aspect preserved). Display coordinates are
normalised to the scene; source coordinates are normalised to the full frame (so CPU pixels and texture may differ in size).
Grid cells, brackets, leader endpoints, analysis sampling, specimen capture and inspection UVs all use it.

## Resources
* 6 specimen FBOs 256x144 GL_RGBA8 (5 displayed + 1 staging; cleared before first use; the slot being written is never displayed), 2 Differential scratch FBOs 256x144, 1 Lens FBO 512x288: ~1.6 MiB total.
* Detector: 2 x 96x56x3 B images + per-cell state ~ 40 KiB. 8 events, 6 candidates, 64-sample trace.
* No per-frame allocation, no full-frame history, no disk I/O. Meshes are reused vectors.
* Detection uses the decoder's CPU pixels (`VideoPlaybackService::currentPixels()`): no GPU readback, no extra decode.

## Run / test
```
cd sketches/novelty-atlas && make Release -j4 && make RunRelease       # standalone (keys: N/P clip, C composition, V variant, R reset, S shot)
cd sketches/experience_runtime && make Release -j4
EXPERIENCE_RUNTIME_ATLAS_SCENE=1 sketches/experience_runtime/bin/experience_runtime.app/Contents/MacOS/experience_runtime   # start on this scene
make -C sketches/experience_runtime/test -f Makefile.tests novelty-atlas   # bare-compiler tests
```
Standalone env: `NA_FILE` (absolute clip), `NA_VIDEO` (substring), `NA_SHOT`, `NA_SHOT_FRAMES`, `NA_SHOT_WHEN=first|inspecting`, `NA_PERF=<frames>`, `NA_VARIANT`, `NA_COMP=0..5`, dev-only `NA_SCRIPT=comp:sec,...`, `NA_REC=<dir>`, `NA_NOTRAYS=1`. Runtime: `EXPERIENCE_RUNTIME_ATLAS_COMPOSITION=0..5`.
