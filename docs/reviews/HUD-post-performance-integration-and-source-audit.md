# HUD Runtime — post-performance integration and source audit (read-only)

Status: audit report, **not an acceptance**. No HUD/runtime code, layout, schema or setting changed. No build, no live runtime, no Pi.
Labels: **[F]** fact from source/tests run now, **[I]** inference, **[U]** unproven / needs live data.
Date: 2026-11-21. Tests were the existing prebuilt binaries in `shared/src/hud-compositor-test/` (not rebuilt; build date shown by `ls`).

## 1. Orbit — CPU RAW-primary compatibility (Task A)

**Structural finding [F]:** the HUD never learns *which* acquisition path produced RAW. `HudFrameData::sceneColorRaw` (`shared/src/hud-runtime/HudFrameData.h:139`) is an immutable `SceneColorSnapshot` pointer; the HUD consumers (`HudWireframeRenderer.cpp:788/831`, `HudRealFrameResolver.cpp:306-309`, `HudSourceResolver.cpp:181`) read only that pointer. `RawSourceSelect.h` lives in the runtime and only decides who fills it. So CPU vs GPU RAW is invisible to HUD code, and **no HUD code change is required by construction**. Whether the CPU-published content behaves identically is the runtime's property and needs live data.

Injected-fixture evidence (existing prebuilt tests, run now):

| Suite | Result |
|---|---|
| `hud_orbit_tests` | 57/57 |
| `hud_orbit_config_tests` | 229/229 |
| `hud_orbit_predominant_tests` | 33/33 |
| `hud_real_frame_tests` | 326/326 |
| `hud_vitals_tests` | 342/348 (6 fails, §1.2) |
| `hud_layout_profile_tests` | 70/70 |

### 1.1 Checklist (your numbering). FIX = fixture, LIVE = needs a live CPU RAW run

| # | Check | Status | Evidence |
|---|---|---|---|
| 1 | RAW/AVG, DOM, VIB use CPU RAW publication | **LIVE** | Fixture only proves RAW is read from `sceneColorRaw` (`hud_vitals_tests.cpp:~642-700`: "RAW colours come from the RAW snapshot, not FX"). The ExperienceRuntime CPU RAW doc reports DOM/VIB valid on all 128 CPU rows on desktop, a runtime-side result |
| 2 | FX/* independent | PASS (FIX) | "FX unchanged by RAW publication", "RAW does not borrow FX", "RAW null -> Unavailable, FX untouched" |
| 3 | Each Orbit observation selects own source and metric | PASS (FIX) | `hud_orbit_config_tests` (229), `OrbitSourceId {Fx, Raw}` in `OrbitObservationConfig.h` |
| 4 | Source and generation identities preserved | PASS (FIX) | "RAW Valid with its own generation" (3 vs FX 7); RAW `sceneId` = mediaId by contract (`HudFrameData.h:131-137`). Live generation behaviour: **LIVE** |
| 5 | Media change invalidates RAW | **LIVE** | Contract says RAW generation advances on media/scene activation; runtime doc reports empty history + `unavailable` on each switch on desktop. Not re-observed through the HUD |
| 6 | Scene change invalidates FX | **LIVE** | Same: fixture-level generation change only |
| 7 | Missing/invalid shows NOT AVAILABLE | PASS (FIX) | "null sceneColorRaw -> RAW Unavailable (NO RAW VIDEO)"; "RAW Stale -> missing, never a live-looking reading"; "no RAW snapshot -> missing even though FX is Valid" |
| 8 | Disabled GPU FX does not cause RAW substitution | PASS (FIX) + runtime doc | "RAW does not borrow FX"; runtime doc: `SCENE_COLOR=0` publishes FX null in 142/142 lines, RAW valid |
| 9 | A/B config persistence unchanged | PASS (FIX) | `hud_orbit_config_tests` (no HUD source changed; `HudLayoutProfile`/Orbit files predate this task: Nov 4–18) |
| 10 | History and freshness consistent | PASS (FIX) | "unchanged RAW revision: geometry not rebuilt"; Stale handling |

**Needs live CPU RAW observations (blocked on the isolated build):** 1, 5, 6 and the live half of 4. Method: run the runtime with `EXPERIENCE_RUNTIME_RAW_SOURCE=cpu`, `RAW_PUBLISH_LOG=1` (1 Hz, default off) and the existing `OrbitInjectHarness`/`PredominantHarness`, then correlate publish-log `gen`/`rev` with the HUD frame data. Keep `RAW_PUBLISH_LOG` out of any timing run.

### 1.2 hud_vitals_tests: 6 failures are a stale assertion, not a regression **[F]**
`hud_vitals_tests.cpp:508` asserts that every scene except `crt-phosphor` and `shared-effects-gallery` declares **no** interactive region. Six later scenes legitimately declare one in `HudPresentationProfile.cpp` (phosphor-contours l.434, raw-video l.455, shred l.488, mosaic l.523, optical-lens l.555, temporal-seismograph l.588). The failing names are exactly those six. The test was never updated when they opted in. Smallest fix: extend the opt-in list in that test. Owner: HUD Runtime. No product change.

**Orbit verdict: no source confusion, stale-generation leakage or fabricated measurement found in source or fixtures; no HUD code change required. Live items 1, 5, 6 remain unproven.**

## 2. Layout — placement-profile source audit (Task B)

Not a roadmap: **HUD Layout Profiles Stage 1 is implemented** (report `docs/reviews/hud-layout-profiles-stage1-report.md`; code verified now).

Implementation map **[F]**:
- Type/validator: `shared/src/hud-compositor/HudLayoutProfile.{h,cpp}` (format `ecopunk-hud-layout-profile` v1; translation-only; fixed 1280×720; atomic whole-profile rejection).
- Single geometry authority: `HudWireframeRenderer::pixelBoundsFor()` (`HudWireframeRenderer.cpp:303`): canonical `catalog bounds * canvas`, replaced by the override position if present; width/height always from the catalog (sizes preserved). `setPlacementOverrides()` is an atomic whole-map replace (unknown ids dropped), bumps `placementRevision()`.
- Selection: `HudCompositorBridge::requestLayoutProfile()/clearLayoutProfile()` (`HudCompositorBridge.cpp:169/206`); ExperienceRuntime calls it **once at startup** from `EXPERIENCE_RUNTIME_HUD_LAYOUT` (`ExperienceRuntime.cpp:938`).
- Profiles: `assets/hud/layout-profiles/{canonical-1280,mirror-1280,organic-1280}.json` (0 / 21 / 21 placements; shell `none`).
- Studio: `HUD_STUDIO_LAYOUT` previews through the same renderer path; Layout Composer exports a profile via the production validator.
- Consumers of `pixelBoundsFor`: drawing, bindings, media viewport mesh, pressed/focus artwork, scene-next/previous reactive hit areas (bridge), Studio — 15 files. Production has no pointer hit-testing beyond exiting immersive mode, so input/draw agreement is by construction (D-pad focus is by region id, brackets drawn from `pixelBoundsFor`).

Alternate layout without touching widgets: **yes** — supply a validated profile JSON; no widget code is involved.

| Capability | Implemented | Partial | Missing | Evidence |
|---|---|---|---|---|
| Rectangular parity | X | | | Empty map = byte-identical; `canonical-1280` is empty; 70/70 `hud_layout_profile_tests` |
| Profile configuration | X | | | `HudLayoutProfile.h` format v1; 3 shipped files |
| Runtime selection | | X | | Env-var at startup only; `requestLayoutProfile`/`clearLayoutProfile` exist on the bridge, but nothing in the runtime or Studio UI switches live **[F]** |
| Effective-bounds authority | X | | | `pixelBoundsFor()` single path; `MediaViewportMesh` caches on bounds |
| Widget relocation | X | | | 21 regions translatable; sizes fixed (translation only) |
| Input/focus alignment | X | | | Focus brackets and press art use `pixelBoundsFor`; stage-1 report: FocusMenuHarness 21/21 in canonical, mirror, organic (a desktop harness result I did not re-run) |
| Organic placement | | X | | `organic-1280` exists and renders; saved Composer organic experiments are 1600×900 and cannot be promoted under the fixed 1280×720 surface (open Architecture decision) |
| Skinless/minimal rendering | X | | | Minimal system mode already renders without skin; shell auto-suppressed under non-canonical layouts unless `shell:"canonical"` |
| Studio validation | | X | | Preview and export exist; harness colour assumptions fail with skins even under canonical (3 known failures) |
| ROCK Pi readiness | | | X | Never run on Pi; a bounded 6-step handoff is written in the Stage-1 report |

Gaps and smallest actions: (1) no live profile switching → add a runtime/Studio caller of the existing bridge methods, only if wanted; (2) 1280×720 vs 1600×900 surface decision → Architecture; (3) per-layout shell artwork → HUD Art; (4) Pi pass → ROCK Pi owner, Stage-1 handoff list. HUD-006 geometry and HUD-004 manifests were not touched. Registry note: the Stage-1 report says 21 regions; the frozen identity record says 19 (documented erratum).

## 3. Scenes — 14-scene observability coverage (Task C)

Registered scenes **[F]** (`ExperienceRuntime.cpp:49-97`, ring order; `fake-scene` is a test fixture, not registered): blob-region-prototype, temporal-fields, blueprint_emergence, fragment-trail, quadrant-crosshair, crt-phosphor, phosphor-contours, shred-reconstruction, mosaic-assembly, optical-lens, temporal-seismograph, novelty-atlas, shared-effects-gallery, raw-video. This matches the 14-scene ring run. The historical "six-scene" audit is obsolete.

Method caveat **[I]**: published ids come from string-literal `scene.<x>.metric|state.*` in scene/mapping sources; "not bound" is a textual comparison against `shared/src/hud-compositor/*.cpp`. A metric could still be consumed through code that builds the id dynamically, so "published-not-bound" is a lead to confirm, not a verdict. Weak telemetry ("visually weak") is a judgement from content, not from rendered screenshots.

Command surface common to all but raw-video: NEXT/PREV media + NEXT MODE (raw-video has no modes; atlas and blob/temporal/fragment/quadrant expose no option axes). "Param axes" = `SceneOptionAxis` entries (visitor-facing dials).

| # | Scene | Modes (producer) | Param axes | Published scene telemetry | HUD-bound check | Gap class | Smallest next step |
|---|---|---|---|---|---|---|---|
| 1 | blob-region-prototype | 4 background modes | 0 | region/fragment count, occupied area; states analyzing/fragmenting/stable | all bound; HUD references `blob.state.degraded` not produced | Complete (verify degraded) | Confirm producer for `degraded` or drop the HUD reference |
| 2 | temporal-fields | 9 patterns | 0 | history fill, pattern, playhead near/mean/far/count; states running/transitioning | `history_fill`, `pattern`, `playhead_count` published, not seen bound; HUD references `state.evolving`, `state.regenerating` with no producer | Published but not bound | Bind or remove; align state ids |
| 3 | blueprint_emergence | grammars (GRAMMAR_COUNT) | 0 (+Reseed) | cycle mode, fragment count, phase progress, zone balance; 5 states | `cycle_mode`, `fragment_count` not bound; HUD ref `state.settling` unproduced | Published but not bound | Same as above |
| 4 | fragment-trail | `kModeCount` | 0 | fragment count, spawn cadence, content mode, movement preset, trail persistence; 5 states | `content_mode`, `movement_preset`, `trail_persistence` not bound; HUD ref `state.decaying` unproduced | Published but not bound | Same |
| 5 | quadrant-crosshair | linework / relay / motion | 0 | channel_*, crosshair preset, expansion state/progress; 5 states | `crosshair_preset` not bound | Complete (minor) | Bind preset |
| 6 | crt-phosphor | via Next mode | 2 (PIXELS, PALETTE) | bar, bar_kind, persist_ms, structure, palette (+pos); state online | all bound | Complete | none |
| 7 | phosphor-contours | presets | 2 (DENSITY, DECAY) | tone_span, tone_kind, structure, c0/c1 label/pos/value; state online | all bound | Complete | none |
| 8 | shred-reconstruction | `kModeCount` | 2 (active mode's dials) | fragments, coherence, phase, mode, c0/c1; state online | `metric.mode` not bound | Complete (minor) | Bind mode |
| 9 | mosaic-assembly | `kModeCount` | 2 | occupancy, vacancy, movers, phase, background, mode, c0/c1; state online | `background`, `mode`, `vacancy` not bound | Published but not bound | Bind or retire |
| 10 | optical-lens | `kCompositions` | 2 | coverage, lenses, mode, c0/c1; state online | `metric.mode` not bound | Complete (minor) | Bind mode |
| 11 | temporal-seismograph | `kModeCount` | 2 (SAMPLE, TIME) | events, history_seconds, c0/c1; states recording/stalled/warming/unavailable | `history_seconds` not bound | Complete (minor) | Bind `history_seconds` |
| 12 | novelty-atlas | `kCompositionCount` | **0** (Reseed command only) | events, color specimens, region strength, variant; 8 states incl. colour warming/sampling/unavailable | `region_strength`, `variant` not bound | Published but not bound | Bind both; no curated dial needed |
| 13 | shared-effects-gallery | per-effect modes | up to 2 (kMaxControls=2; count varies) | **only** `state.online` + control values (`metric.c*`) | HUD id count high because it echoes control rows | **Bound but visually weak / producer weak** | Scene-native effect telemetry is absent; the HUD shows effect activity only through `currentEffectActivitySnapshot()` |
| 14 | raw-video | **none** | **3** (BRIGHTNESS, CONTRAST, SATURATION; `kDialCount=3`) | **only** `state.online` + dial values | dial echoes only | **Producer missing** (telemetry) and **violates "≤2 params"** | Producer: publish one real measure (e.g. source frame-new rate or luma); Control: Architecture decides the 3-dial exception |

Notes:
- All 14 scenes publish a valid "unavailable"/online state path; atlas and seismograph handle sensing-not-ready explicitly (`warming`, `unavailable`, `stalled`). I did not verify Unavailable handling for the remaining scenes at runtime **[U]**.
- Tier C / Scene-HUD contracts were not changed, and no scene was modified.

### Scene-owner dependencies
Scene Engineering: producer additions for raw-video and gallery; reconcile HUD-referenced state ids that no producer emits (blob `degraded`, temporal `evolving/regenerating`, blueprint `settling`, fragment `decaying`). HUD Runtime: bind the "published, not bound" ids listed above; update `hud_vitals_tests.cpp:508`.

## 4. Three highest-value actions (excluding completed work)
1. **Live CPU RAW Orbit pass** (checks 1, 5, 6, 4-live): one bounded desktop run once the isolated build exists; correlates publish log, generations and the HUD frame data. Owner: HUD Runtime with ExperienceRuntime.
2. **Fix the stale vitals assertion and reconcile orphan state ids** (6 test failures + 5 unproduced state ids): small, no contract change. Owner: HUD Runtime / scene owners.
3. **raw-video and shared-effects-gallery telemetry** (producer missing / weak) and decide the raw-video 3-dial exception. Owner: Scene Engineering + Architecture.

Dependencies for Architecture: surface size (1280×720 vs 1600×900) for organic profiles; no HUD-code change is requested.
