# Adaptive Runtime, Batch 1: Mosaic Assembly and Shred Reconstruction render-scale levels

**To:** Adaptive Runtime & Thermal Resilience Manager · **From:** coding agent (Scene Rendering Engineering) · **Date:** 2026-11-29

## TL;DR

- **Result:** both scenes now have live, reversible Original / Balanced / Performance render targets. All 27 modes were effective at all three levels (81 of 81) in the real desktop runtime. Original is pixel-identical to the previous code on the sampled frames.
- **Production is unchanged:** each scene's levels are off unless its own gate is set. Nothing has been measured on a ROCK Pi, so no level is eligible for production.
- **Needs a decision before any level is accepted:** several Shred effects look different at reduced size (dither, scanlines, edge glow, ink outlines), and Mosaic's sampled tile colours shift at Performance.
- **Desktop timing suggests little Mosaic benefit in tile-heavy modes** (Open-Slot: 0.685 / 0.672 / 0.672 ms). This says nothing certain about the Pi.
- **Next step:** authorise the Pi screening run (section 8). **Owner:** you for authorisation, an operator with exclusive board access to run it.
- **Handoff:** uncommitted work on top of `fc05858`; nothing staged, committed, pushed or deployed.

## 1. Source identity and ownership

| Item | Value |
|---|---|
| Repository | `apps/myApps/EcopunkVideoCollage`, branch `blueprint-emergence-updates` |
| HEAD | `fc05858` |
| State of Mosaic, Shred and runtime sources before editing | identical to HEAD |
| Concurrent, not part of this work | modified HUD assets, `hud-compositor*`, `TypographyPlayground.*`, `hud_validation_studio`, `hud-layout-composer`; untracked `docs/hud-art/`, `HudArtReferenceExporter.cpp`, older evidence logs. None was touched, and none changed during this work. |
| Build location | The working tree app build is broken by the untracked `HudArtReferenceExporter.cpp` (its header is absent). All builds and tests ran in a clean copy, `../ecopunk_closeout_verify`: `fc05858` plus exactly the files below. |
| Hashes | [source-and-build-sha256.txt](adaptive-quality-mosaic-shred-evidence/source-and-build-sha256.txt) |

**Changed files** (under `sketches/experience_runtime/`):

| File | Change |
|---|---|
| `src/RenderScaleProfiles.h` (new) | profile IDs, sizes, registry list; no openFrameworks dependency |
| `src/RenderScaleTargets.h` (new) | all-or-nothing replacement of a set of targets |
| `src/MosaicAssemblyScene.{h,cpp}` | implements `QualityTarget` |
| `src/ShredReconstructionScene.{h,cpp}` | implements `QualityTarget`, pixel-parameter scaling, effect-pool diagnostic |
| `src/ExperienceRuntime.{h,cpp}` | two gated registrations, two test accessors |
| `test/adaptive_quality_tests.cpp`, `test/Makefile.tests` | profile and runtime unit tests |
| `test/adaptive_desktop/render_scale_harness.cpp`, `run_scale.sh` (new) | desktop harness |
| `test/adaptive_desktop/run.sh` | unsets the new variables for the existing modes |

Also changed: the quality inventory report and CSV (27 rows), this report and its evidence folder.

**Divergences from the inventory and source comments:** the live catalogs have 14 Mosaic and 13 Shred modes, as the assignment states. Two stale comments were left alone: `MosaicAssemblyScene.h` says 13 modes and `ExperienceRuntime.h` says Shred has 14. Mosaic's legacy `pi` flag is also passed to its engine; the new levels do not touch it.

## 2. Profiles, controls and precedence

| Setting | Profile ID | Targets | Relative cost (ordering only) | Texture storage, Mosaic (2) | Texture storage, Shred (4) |
|---|---|---|---:|---:|---:|
| original | `original` | 1280x720 | 100 | 7.0 MiB | 14.1 MiB |
| balanced | `balanced` | 960x540 | 56 | 4.0 MiB | 7.9 MiB |
| performance | `performance` | 640x360 | 25 | 1.8 MiB | 3.5 MiB |

Memory figures are computed from RGBA8 sizes, not measured, and exclude driver overhead. During a change the old and new sets coexist: peak 11.0 MiB (Mosaic) and 22.0 MiB (Shred) between Original and Balanced, less for other steps.

One list per scene covers all modes. The capability key is the mode ID, so a mode change cancels a pending request and restarts the load measurement while the level carries over.

| Control | Effect |
|---|---|
| neither gate set (production) | scene not registered; `balanced`/`performance` report a fallback to `default`; Dynamic changes nothing |
| `EXPERIENCE_RUNTIME_MOSAIC_TIERS=1` | registers Mosaic's three levels, marked experimental; fixed settings and Dynamic use them |
| `EXPERIENCE_RUNTIME_SHRED_TIERS=1` | same for Shred |
| `EXPERIENCE_RUNTIME_ADAPTIVE_QUALITY=0` | no automatic changes; fixed settings still apply to gated scenes |
| `EXPERIENCE_RUNTIME_MOSAIC_QUALITY=pi` / `..._SHRED_QUALITY=pi` | **takes precedence.** Legacy behaviour as before; the scene refuses live levels and the runtime reports the reason |
| `EXPERIENCE_RUNTIME_SHRED_EFFECT_POOL=a,b` (new, diagnostic) | limits the effect pool for measurement and logs what is drawn; unset means unchanged |

Rollback is unsetting the gate. The global Dynamic default, settings schema, menu IDs and scene contracts are unchanged.

## 3. What changes in the render path

- **Mosaic:** the source and desaturation targets change size. The 16x9 colour map, its 4 Hz readback, tessellation, tiles, layout, backgrounds, timers and output size do not. The unused-desaturation optimisation was not attempted.
- **Shred:** source, desaturation and both effect targets change together. Fragments, strip counts, random sequence, effect choice, slots, coverage limits, timing and output size do not.
- **Transaction:** a complete replacement set is allocated and checked first; targets are swapped only if all succeed. It runs at the runtime's existing between-frames point. Reapplying the current level allocates nothing. `ofFbo` copy assignment is used because OF 0.12.1's move assignment drops the draw buffer list.
- **Pixel-unit shader parameters:** at reduced size, catalog defaults are scaled for `chromatic_aberration`, `pixel_drift`, `water_refraction`, `pixel_sorting` and `ascii_solarpunk`. At 1280x720, and under legacy `pi`, no parameter is set.

## 4. Visual findings (desktop, same state and video frame)

Mean differences are per channel on a 0-255 scale against Original. Clip: Forest_Canopy.

| Set | Balanced median (max) | Performance median (max) |
|---|---:|---:|
| Mosaic, 14 modes | 1.40 (1.92) | 3.79 (5.34) |
| Shred, 13 modes | 2.11 (3.36) | 5.10 (6.31) |
| Shred, 0/1/2-effect cases | 2.38 (2.57) | 4.89 (5.32) |

Every mode difference was smallest at zero offset (checked against 3-pixel shifts), so no UV or crop offset was found.

**Needs visual review.** Full-frame effect comparisons; plain effects such as invert sit near 0.1 (Balanced) and 7 (Performance) from resolution alone.

| Item | Balanced / Performance | Why | Options |
|---|---:|---|---|
| dither | 64.7 / 66.8 | Bayer matrix and block size are tied to the target's pixels; blocks grow 1.33x / 2x on screen | accept, or change the shared shader |
| scanlines | 27.4 / 27.6 | one-target-pixel lines; at Balanced the 540-to-720 upscale gives an uneven pattern | accept, drop Balanced for it, or change the shared shader |
| edge_glow | 14.8 / 24.4 | neighbour samples are one target pixel apart; stronger edges | same |
| ink_outlines | 15.9 / 18.3 | same | same |
| threshold | 16.6 / 21.3 | hard binary output magnifies resampling differences | review |
| Mosaic sampled tile colours | colour map mean 0.09 (max 1) / 4.99 (max 28) | the 16x9 map is now downsampled from a smaller source | accept, or keep a separate full-size sampling source (costs part of the saving) |

Scaling `dither`'s block size was tried and rejected: it moved the result further away (55.4 against 20.2 unscaled at Balanced on that run's clip), because the matrix is indexed by pixel position. See [dither-scaling-rejected.txt](adaptive-quality-mosaic-shred-evidence/dither-scaling-rejected.txt).

Images: [Mosaic modes](adaptive-quality-mosaic-shred-evidence/sheet-mosaic.png) · [Shred modes](adaptive-quality-mosaic-shred-evidence/sheet-shred.png) · [Shred effect cases](adaptive-quality-mosaic-shred-evidence/sheet-shred-effects.png) · [full-frame effects](adaptive-quality-mosaic-shred-evidence/sheet-shred-effects-fullframe.png) · full size: `mosaic-CHROMATIC_EXCAVATION-*.png`, `shred-recursive-2fx-*.png`.

## 5. Tests and results

Run in the clean copy from `sketches/experience_runtime/`:

| Command | Result | Evidence |
|---|---|---|
| `make -C test -f Makefile.tests test` | all pass; adaptive 440/440 | `unit-test-results.txt` |
| `make -j6 Release APPNAME=experience_runtime_adaptive` | builds | binary hash |
| `test/adaptive_desktop/run_scale.sh <out>` | `scale` 308/308, `scale-off` 5/5, `scale-legacy` 9/9 | `scale*.log` |
| `test/adaptive_desktop/run.sh <out>` | off 7/7, cycles 175/175, defaults 7/7, real 2/2, optical 144/144, optical-off 14/14 | `regression-results.txt` |
| app launched with Shred gate, fixed performance, effect pool | level applied after splash, 0/1/2 effects logged, no errors | `app-effect-pool-smoke.txt` |

The unit tests and the six older harness modes ran before the effect-pool diagnostic was added; it is inactive unless its variable is set. The build, the three new modes and the app run include it. `run_scale.sh` needs git for the pre-change sources; outside the repository set `REF_REPO`.

| Acceptance item | Evidence |
|---|---|
| 81 mode/level combinations | effective level, no fallback, every target at the expected size |
| Original against pre-change code | the `fc05858` scenes compiled beside the new ones: max difference 0 over 14x3 and 13x3 frames (36 of Shred's with effects) |
| State independent of level | 0 mismatches in tiles/fragments, slots and timers over 4,340 (Mosaic) and 7,800 (Shred) steps while switching |
| Original after a level cycle | identical for every mode |
| 10 live cycles per scene | FBO, program and texture counts unchanged from cycle 2 to 10; resident memory did not grow |
| 200 direct Mosaic changes; 120 during 600 simulated s of Shred effect turnover | GL object counts unchanged |
| 0 / 1 / 2 effects; all 17 candidates | rendered at every level |
| Dynamic (synthetic, shortened timings) | down and up, heat, mode change, pending request cancelled by mode change and by deactivation, re-entry, nothing persisted |
| Forced allocation failure on each target | previous level, targets and output kept; Dynamic stops after 2 attempts; a fixed setting tries once |
| GL state | bindings and viewport unchanged around applies; no GL error |
| Unknown profile; gates off; legacy `pi` | refused; fallback with nothing applied; legacy size kept with a reason |
| Video | same service; playback position advancing |
| Optical Lens (including ARM Metaballs exclusion code, untouched) and Contours | regression modes above |

**Failures along the way:** the first full run passed 287/309. One failure was the dither scaling above (code changed). The rest were harness faults: an effect-activation condition that wide-strip modes cannot meet, and a settings snapshot taken before the save.

**Limitations:** macOS GL only; no Linux or ARM build of this change. Allocation failure is injected, not a real out-of-memory condition. Visual sheets use one clip per run. Forced effect pools and simulated time stand in for natural scheduling. Legacy `pi` was checked for size, precedence and no live writes, not compared pixel by pixel.

## 6. Desktop timing (not Pi evidence)

Median of draw plus `glFinish`, milliseconds, frozen state.

| Case | Original | Balanced | Performance |
|---|---:|---:|---:|
| Mosaic Open-Slot | 0.685 | 0.672 | 0.672 |
| Mosaic Chromatic Excavation | 0.716 | 0.584 | 0.556 |
| Mosaic Hierarchical | 0.649 | 0.519 | 0.424 |
| Shred shred, 0 effects | 0.526 | 0.374 | 0.271 |
| Shred shred, 2 effects | 1.322 | 0.878 | 0.566 |
| Shred recursive, 0 effects | 0.520 | 0.376 | 0.287 |
| Shred recursive, 2 effects | 1.305 | 0.876 | 0.558 |
| Shred moire, 0 effects | 0.535 | 0.389 | 0.281 |
| Shred moire, 2 effects | 1.355 | 0.912 | 0.591 |

These must not be converted into Pi gains from pixel ratios or from these numbers.

## 7. Coverage per mode

All rows: effective at all three levels in the real runtime; Original equal to the previous code; not Pi measured; not eligible in production.

| Scene | Mode | Levels effective | Balanced diff | Performance diff |
|---|---|---|---:|---:|
| Mosaic | `OPEN_SLOT_PUZZLE` | 3/3 | 1.63 | 3.79 |
| Mosaic | `MIRROR_QUARTET` | 3/3 | 1.59 | 3.69 |
| Mosaic | `KALEIDOSCOPE_FIELD` | 3/3 | 0.67 | 1.55 |
| Mosaic | `CHROMATIC_OCCUPATION` | 3/3 | 0.21 | 5.34 |
| Mosaic | `DISSOLVING_GRID` | 3/3 | 0.97 | 2.20 |
| Mosaic | `ECHO_MATRIX` | 3/3 | 1.92 | 5.00 |
| Mosaic | `CHECKERBOARD_EXCHANGE` | 3/3 | 1.84 | 4.15 |
| Mosaic | `CELLULAR_GROWTH` | 3/3 | 0.43 | 5.16 |
| Mosaic | `HIERARCHICAL_MOSAIC` | 3/3 | 1.84 | 4.16 |
| Mosaic | `CHROMATIC_EXCAVATION` | 3/3 | 0.27 | 2.06 |
| Mosaic | `DOMINO_TRANSLATION` | 3/3 | 1.40 | 3.15 |
| Mosaic | `SYMMETRY_COLLAPSE` | 3/3 | 1.47 | 3.37 |
| Mosaic | `TRAVELING_APERTURE` | 3/3 | 0.47 | 1.07 |
| Mosaic | `BLOCK_SLIDE` | 3/3 | 0.72 | 5.27 |
| Shred | `shred` | 3/3 | 3.36 | 6.22 |
| Shred | `echo` | 3/3 | 2.10 | 5.33 |
| Shred | `scan` | 3/3 | 2.14 | 6.31 |
| Shred | `fault` | 3/3 | 2.04 | 5.99 |
| Shred | `accordion` | 3/3 | 2.37 | 5.10 |
| Shred | `magnet` | 3/3 | 1.89 | 4.85 |
| Shred | `conveyor` | 3/3 | 1.83 | 3.94 |
| Shred | `recursive` | 3/3 | 1.84 | 4.82 |
| Shred | `weave` | 3/3 | 1.11 | 2.80 |
| Shred | `symmetry` | 3/3 | 2.21 | 5.07 |
| Shred | `moire` | 3/3 | 3.20 | 5.72 |
| Shred | `block` | 3/3 | 1.11 | 5.54 |
| Shred | `interrupt` | 3/3 | 2.20 | 4.91 |

## 8. ROCK Pi qualification plan (prepared, not run)

Script: [pi_measure_scale.sh](adaptive-quality-mosaic-shred-evidence/pi_measure_scale.sh). Syntax-checked, and its report tested on synthetic logs; **never run on hardware.**

**Preparation.** Copy the clean source (not the working tree, and not `scripts/deploy.sh`) into an isolated folder on the Pi, add `bin/data` from the installation, build there, and stop the installation. Reboot if this boot has logged a GPU fault.

```bash
# on the Mac, from apps/myApps
rsync -a --exclude bin --exclude obj ecopunk_closeout_verify/ <pi>:<of>/apps/myApps/EcopunkVideoCollage_qtest/
scp EcopunkVideoCollage/docs/reviews/adaptive-quality-mosaic-shred-evidence/pi_measure_scale.sh <pi>:~/
# on the Pi, after copying bin/data
cd <of>/apps/myApps/EcopunkVideoCollage_qtest/sketches/experience_runtime && make Release
bash ~/pi_measure_scale.sh <of>/apps/myApps/EcopunkVideoCollage_qtest check
bash ~/pi_measure_scale.sh <of>/apps/myApps/EcopunkVideoCollage_qtest smoke
bash ~/pi_measure_scale.sh <of>/apps/myApps/EcopunkVideoCollage_qtest screen
```

| Stage | Content | Approximate time |
|---|---|---|
| smoke | one short Performance run; proves gate, level and logging | 2-5 min |
| screen | Original only, 8 cases | 45 min |
| paired | chosen cases: Original, Balanced, Performance, then reversed | 32 min per case; propose 4 cases first |

| Case | Represents | Not covered by it |
|---|---|---|
| `m-openslot` | tile movement, high tessellation load | other movement modes |
| `m-video` (Chromatic Excavation) | full-frame video background | desaturated-background modes |
| `m-tiles` (Checkerboard) | full grid of tiles | hierarchical and block layouts |
| `s-shred-fx0`, `-fx2` | default strips, no effect / up to two | other strip modes |
| `s-recursive-fx0`, `-fx1`, `-fx2` | nested fragments at 0, up to 1, up to 2 effects | moire and the remaining modes |

All 27 modes share each scene's source and effect passes, but fragment load differs; representative runs do not certify all modes. The fx pools use `pixel_sorting` and `edge_glow`; other effects stay unmeasured. The report gives the share of the window with 0, 1 and 2 effects, which a pool limits but does not force.

**Fixed conditions:** same clip and seed, fixed quality, no auto cycling, 75 s lead (splash and warm-up), 60 s window, 180 s idle plus a start temperature of at most 60 C, two passes in opposite order, binary and source hashes.

**Recorded:** frame p50/p95/p99, both temperature zones, cooling state, governor, resident and available memory, kernel journal. Update, draw and presentation costs are not separated (no instrumentation for it).

**Stops without retry:** CPU 80 C, GPU 78 C, unreadable sensor, GPU fault during the run, 15 s after shutdown or earlier in the boot, app error, early exit, unconfirmed level.

**Proposed review gates (not authorisation):** Original p95 at most 66.7 ms, preferred median at most 50 ms. A lower level needs at least 5 % better median than the next higher one in both orders, p95 no more than 2 % worse, visual acceptance and no fault. Merge or drop marginal or non-monotonic levels. Dynamic switching, soak and thermal policy are separate work.

## 9. Status

| Item | Status |
|---|---|
| Mosaic levels | implemented, desktop verified; hardware unqualified |
| Shred levels | implemented, desktop verified; visual review and hardware unqualified |
| Risks | visual items in section 4; dynamic thresholds are uncalibrated and recovery may be unreachable on the Pi; the earlier Panfrost shutdown fault is unexplained; mode auto-cycling restarts the load measurement on each change |
| Blockers | Pi authorisation and exclusive board access; unrelated HUD work breaks a working-tree build and therefore deployment |
| Next gate | visual decision, then Pi screening |
| Registry update | required (no registry item exists for this work) |
| Roadmap update | not required |
| Architecture | no frozen contract changed. For information: Shred now holds a small per-effect table of pixel parameters outside the shared video-effect service. A unit tag on the shared parameter schema, and a pixel-scale input for the grid-locked shaders, would be the cleaner home and is a shared change needing its own proposal. `check-video-effect-drift.py` passes. |
