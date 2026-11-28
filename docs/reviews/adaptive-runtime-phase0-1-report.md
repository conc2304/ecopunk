# Adaptive Runtime Phase 0 → Phase 1 — coding report

**To:** Adaptive Runtime & Thermal Resilience Manager · **From:** coding agent (ExperienceRuntime Engineering) · **Date:** 2026-11-27 · **Base:** `996c385`, branch `blueprint-emergence-updates`

## 1. Summary and status

| Item | Status |
|---|---|
| Seven Phase 0 questions | Answered; unknowns labelled |
| Profile registry, adaptive controller, telemetry adapter | **Implemented**, uncommitted |
| Synthetic tests | **Desktop verified** (macOS, bare compiler): 204/204, also clean under ASan + UBSan |
| Runtime wiring | **Not done.** No application source includes the new headers |
| App build or launch, ROCK Pi, GPU or thermal behaviour, threshold calibration | **Not verified** |

Decisions needed from you:

1. **Phosphor Contours cleanup:** was it accepted? I found no record, so I did not modify the scene.
2. **Existing "Performance profile" setting:** should it set the controller's ceiling (section 5)?

## 2. Source findings

Paths are relative to `sketches/experience_runtime/src/` unless they start with `shared/` or `sketches/`.

### Q1. Frame update, RuntimeServices, telemetry

- Frame update: `ExperienceRuntime::update` (`ExperienceRuntime.cpp:1124`): installation tick, `SceneManager::beginFrame`, media cadence, scene update and status (live frames only), `runtimeServices_.update(dt)` (`:1179`), effect status.
- `RuntimeServices::update` (`RuntimeServices.h:38`) runs the telemetry collector, then video.
- `RuntimeTelemetryCollector::update` (`RuntimeTelemetryCollector.cpp:24`) fills `RuntimeTelemetry.fps` and `frameTimeMs`, **with no timestamp**. `cpuTemperatureC`, `residentMemoryBytes` and `throttled` are never populated.
- **Timestamped and freshness-aware:** only the `SystemVitals` rings (`SystemVitals.cpp:241`). Each `Sample` carries monotonic `t`; a metric is Stale after 3 periods (GPU: 2 s period, 6 s). Published as `HudFrameData::systemVitals`.

### Q2. SceneManager requests, transitions, failures

- Manual: keys and HUD focus reach `handleRuntimeCommand` (`ExperienceRuntime.cpp:1816`), then `SceneManager::handleSceneSwitchCommand` (`SceneManager.cpp:302`). Scene commands use `dispatchSceneCommand` (`:285`), accepted only in Idle or FadingIn.
- Autonomous: `tickInstallation` (`ExperienceRuntime.cpp:572`) calls `tickSceneCycle` and issues `NextScene` through the same path. The accept/reject result is discarded.
- Transition: `sceneswitch::Controller` (`SceneSwitchController.h`): Idle → FadingOut (12 frames) → Loading → FadingIn (12) → Idle. The outgoing scene is deactivated on acceptance. Requests in any other phase are rejected, never queued.
- Failure: only an exception from switch-time `setup()`/`activate()`/`deactivate()` is detected. **`Failed` is terminal:** no owner, all further switches rejected. Startup activation (`SceneManager::activateScene`) has no catch. Nothing acts on `SceneHealth::Degraded`.
- **Narrowest protective seam (not implemented):** requests are Next/Previous only. A protective request needs an internal switch-by-ID (`Controller::requestSwitch` plus a `SceneManager` method). Two hazards: scene auto-cycle would leave the protective scene after one period, and `tickInstallation` overwrites the single suspend flag every frame from the Settings page state (`:573`); a failed protective load would wedge the runtime.

### Q3. Live Phosphor scene

Two classes carry the name. I read "Phosphor Balanced/Aggressive" as **`PhosphorContoursScene`** (`phosphor-contours`), whose contour levels use those names.

| | `PhosphorContoursScene` | `CrtPhosphorScene` (`crt-phosphor`, shown as "PHOSPHOR") |
|---|---|---|
| Config | Environment variables read once in `setup` (`PhosphorContoursScene.cpp:47-86`): quality `desktop`/`pisafe`, contour `current`/`balanced`/`aggressive`, raster path | Compile-time `crt::kProductionQuality` (`shared/src/crt-phosphor/CrtRegistries.h:199`, default Reduced = signal 0.5) |
| Resources | Shaders loaded and targets allocated in `setup`; `deactivate` and `shutdown` release targets; `activate` reallocates if needed | Both pipelines loaded and allocated in `setup` (`CrtPhosphorScene.cpp:25-41`); `deactivate`/`shutdown` do not release them explicitly |
| Cleanup acceptance | **Not confirmed.** README says the release cleanup was pixel-identical on desktop and not re-measured on the Pi; no registry item or acceptance record found; the roster request says Architecture had not accepted the scene | **Not accepted:** PI-005 is IN_PROGRESS, next gate is domain review; a serious Panfrost page fault from 2026-11-21 was reported open |

**Neither was modified.** Contours caveat for any adapter: `ContourLevel` applies only to PiSafe quality; Desktop ignores it (`shared/src/phosphor-contours/PhosphorContoursPipeline.h:43-55`), and `setContourLevel` must precede `allocate`.

### Q4. Quality and render size; private adapter

- Native size: each scene's `nativeRenderSize()`. The runtime reallocates the scene FBO **only on the activation frame** (`ExperienceRuntime::draw`, `reallocateSceneFboForActiveSceneIfNeeded`). A live tier change must keep native size fixed and vary only internal targets.
- Quality settings are per scene (Q3); no common API.
- **A private adapter is possible without extending `IEcopunkScene`:** `ExperienceRuntime` owns concrete scene members and already calls non-contract methods on them (`quadrantScene_.setEnergy`, `:614`). The concrete scene would need a new method that applies a tier and returns the effective one.
- **Existing setting:** `Settings::performanceProfile` (`original`/`balanced`/`aggressive`, `InstallationControl.h`) is saved and shown on the Settings page, which says "Not connected yet". Nothing consumes it.

### Q5. Video across scene switches

- `VideoPlaybackService` (owned by `RuntimeServices`) holds the catalog, selection policy, dwell timer, resume positions and the one canonical decoder.
- Switch path: `deactivate` outgoing → `setup` incoming once → `activate` incoming. **No scene `activate`/`deactivate` calls next, previous, load or seek.** `VideoPlaybackService::update` keeps running through transition frames. The decoder reloads only on a media selection (`attemptSelection`, `OfVideoDecoder::load`).
- **Temporal and Fragment reset their own follower decoder, history and playhead:** `releaseForDeactivation()` on deactivate; reload on activate, starting at the canonical playhead (`syncVideoAdapter`).
- Blueprint turns timer advance off while live and advances media at composition-cycle boundaries; the activation cycle is skipped (`sketches/blueprint_emergence/src/BlueprintSceneCore.cpp:186-189`). Re-enabling the timer restarts the dwell (`applyMediaCadence`).
- The dwell timer runs during transitions, so an automatic media change can coincide with a switch. User input restarts the dwell.
- **Unknown:** visible continuity or decoder stalls during switches on the ROCK Pi.

### Q6. Thermal, throttling, FPS collectors

- One temperature source: the zone whose `type` is `gpu-thermal` (`SystemVitals::sampleGpu`, `SystemVitals.cpp:296`), re-verified each sample. No CPU/SoC temperature, cooling-device state, frequency or throttle flag in the runtime. Non-Linux reads nothing.
- FPS about 2 Hz; frame time is the **maximum per 500 ms bucket**, unsuitable for sustained-load detection.
- `EXPERIENCE_RUNTIME_VITALS_SYNTHETIC` substitutes a fake `gpu-thermal` series that a consumer cannot distinguish.
- I found no thermal limit in the in-repo supervisor. The off-repo campaign supervisor used CPU ≥ 80 °C and GPU ≥ 78 °C.
- Reported Pi peaks: CPU 78.75 °C, GPU 75 °C in the 14-scene ring, with cooling-active samples. **CPU ran hotter than GPU, so a GPU-only input can miss CPU thermal pressure.**
- **Unknown:** I saw no on-device record mapping zone names to zone indices on the ROCK Pi.

### Q7. Raw Video

- ID `raw-video` (`RawVideoScene::kSceneId`), registered last in the Production roster. Reached by the Next/Previous ring or the startup variable `EXPERIENCE_RUNTIME_RAW_VIDEO_SCENE`. It draws the canonical texture through its own 1280×720 FBO; at identity dials there is no shader pass.
- **Measurement evidence exists** (off-repo `OC-003-ring-original-frame-evidence.tar.gz`; its files match its `SHA256SUMS.txt`). Computed now from `ring/01_P0_r1.frames.csv`, non-excluded frames:

| Scene | Frames | p50 ms | p95 ms | p99 ms |
|---|---:|---:|---:|---:|
| novelty-atlas | 1489 | 23.18 | 26.59 | 28.07 |
| temporal-seismograph | 1425 | 24.31 | 27.70 | 29.24 |
| **raw-video** | 1405 | **24.67** | 28.33 | 29.70 |
| shared-effects-gallery | 1320 | 26.18 | 30.24 | 31.77 |
| blob-region-prototype | 1218 | 28.40 | 34.19 | 37.47 |
| temporal-fields | 688 | 44.16 | 54.41 | 58.48 |
| quadrant-crosshair | 724 | 47.94 | 52.95 | 56.30 |
| crt-phosphor | 557 | 63.62 | 66.82 | 68.12 |
| optical-lens | 493 | 72.36 | 77.24 | 78.55 |
| phosphor-contours | 339 | 107.89 | 121.82 | 124.05 |

(Selected rows; 14 scenes ran.)

- **Verdict: lower frame cost observed; still an unverified protective candidate.** One run of two circuits, one clip, a diagnostic binary older than current source, third rather than lowest, and no isolated thermal or power measurement. Not registered as safe.

## 3. Files

**Added** (`sketches/experience_runtime/`): `src/SceneQualityRegistry.h`, `src/AdaptiveQualityController.h`, `src/AdaptiveTelemetryAdapter.h`, `test/adaptive_quality_tests.cpp`; this report.
**Changed:** `test/Makefile.tests` (new `adaptive-quality` target, added to `test`).
**Changed by someone else during the session, not touched by me:** `docs/media-upload-portal.md`, `src/SplashApp.h`, `src/main.cpp`, `tools/supervisor/ecopunk_supervisor.sh` (the tree was clean at the start). Review separately before committing.

**Inspected:** project instruction files, work registry (relevant entries), cross-domain protocol (session-close block); `ExperienceRuntime.{h,cpp}` (relevant parts), `RuntimeServices.h`, `RuntimeTelemetryCollector.*`, `SystemVitals.*`, `SceneManager.*`, `SceneSwitchController.h`, `SceneContract.h`, `InstallationControl.h`, `ExperienceSettingsPage.h` (profile rows); CRT, Contours, Raw Video, Temporal and Fragment scenes and pipelines (relevant parts), lifecycle methods of other scenes; `VideoPlaybackService.*`, `OfVideoDecoder.cpp`, `TimeOffsetPlaybackAdapter.*`; the Phosphor Contours README and roster request; off-repo `Ecopunk-Runtime-Project-Instructions-v2.md`, the pkg10b qualification handoff, the co-issue/CRT/Contours record and the ring archive.

**Not found:** `shared-effect-knowledge-v1-freeze-specification(1).md` and the kickoff assessment. `Scene-HUD-Contract-v1.md` and `Decision-Log-v3.md` were searched for relevant terms, not read in full.

## 4. Tests and builds

From `sketches/experience_runtime`:

| Command | Result |
|---|---|
| Baseline: each binary of the `test` target, before changes | 26/26 passed |
| `make -C test -f Makefile.tests adaptive-quality` | 204/204 checks |
| Same sources with `-fsanitize=address,undefined -Wpedantic` | 204/204, no findings |
| `make -C test -f Makefile.tests test` (after) | exit 0 |

- Covered: isolated and periodic spikes, warm-up, sustained load, thermal pressure and hysteresis, recovery and ceiling, no sensor, stale sensor, invalid and repeated samples, frame-telemetry stall, failure ACK and bounded retry, timeout and late ACK, mismatched ACK, reactivation epoch, rate limit, determinism, default-only scene, adapter through the real `SystemVitals` with a fake source.
- One test expectation of mine was wrong on the first run (stall timing) and was corrected; controller behaviour was not changed for it.
- Existing issue: `Makefile.tests` defines `RAW_VIDEO_BIN` twice (warnings on every run), so `raw_video_adjust_tests` is not run by `test`.
- Not run: targets outside `test` (for example `crt-lean`, `oc003f`, the HUD compositor tests; PI-005 records 6 failing `hud_vitals_tests` checks), the application build, any scene.

## 5. Design and decisions

**Registry:** static definitions only. Per scene: stable local IDs, strictly ordered relative cost, `requiresResourceRebuild`. Unregistered scenes get one `default` profile. No real scene tier is registered.

**Controller:** pure, caller-supplied monotonic time, one active scene. `beginActivation(profiles, ceiling, effective, now)` → `sample` → `evaluate` → `acknowledge`. Intents: `StepDown`, `StepUp`, and advisory `Exhausted` (pressure with nothing it can request; no switch is made). Desired differs from effective only while a request is pending.

| Provisional, **uncalibrated** setting | Default |
|---|---|
| Degrade | ≥ 80 % of frames ≥ 45 ms over 10 s |
| Recover | ≤ 5 % of frames > 36 ms over 30 s |
| Window validity | 80 % of 0.5 s buckets filled, ≥ 20 frames; frames stale at 2 s |
| Thermal | enter ≥ 72 °C for 10 s; clear ≤ 66 °C; recover after 60 s cool; stale at 6 s |
| Warm-up / dwell down / dwell up | 5 / 15 / 60 s |
| Rate limit | 4 changes per 600 s; step-ups stop at 3 |
| Failures | ACK timeout 2 s, retry after 20 s, suspended after 2 consecutive until reactivation |

Key decisions:

- **No recovery without a fresh cool temperature** (configurable). On desktop, or after sensor loss, a stepped-down scene stays down until reactivation.
- A sensor gap restarts sustain timers; a repeated sample never ages into pressure.
- ACKs carry epoch and request ID. A late success corrects the effective profile but the failure still counts. A scene reporting a different profile is believed.
- The rate limit survives reactivation. It can delay a step-down once all 4 slots are used; the controller then reports `Exhausted`. **It is not a safety mechanism.**
- The adapter feeds per-frame time and the `gpu-thermal` sample with its own timestamp; no CPU fallback.
- **Runtime wiring was left out:** no scene has a second tier, so intents would have no consumer.

**Before wiring:**

- Calibrate. Against the ring data, CRT, Optical Lens and Contours sit above 45 ms at median and Quadrant near it, so they would probably trigger continuously.
- Disable thermal action when synthetic vitals are on.
- Decide whether `performanceProfile` selects the per-scene ceiling. This avoids two competing quality authorities.

## 6. Unverified

- **Raw Video:** protective safety, thermal benefit, repeatability.
- **Sensors:** ROCK Pi zone mapping; adequacy of GPU-only temperature. The repo's `CLAUDE.md` and registry name Raspberry Pi 3B/3B+, while this work and its evidence concern the ROCK Pi 4B; unreconciled.
- **Phosphor cleanup:** no acceptance record found.
- **Video continuity:** established from source only.

## 7. Tier C verdict

**NO TIER C CONTRACT CHANGE REQUIRED** for what was implemented (new internal headers and a test target; no contract, schema or existing source behaviour changed) and for a private tier method on a concrete scene.

This verdict **does not cover a live cooldown switch.** Switch-by-ID changes SceneManager command ownership, which project instructions class as Tier C. Minimal proposal to draft if that slice is chosen: internal `SceneManager` request by scene ID with an accept/reject result, leaving `IEcopunkScene` and `RuntimeCommand` unchanged; consumers `SceneManager`, `SceneSwitchController`, `ExperienceRuntime`, installation auto-cycle; verification by switch-controller tests for busy, failed-load and auto-cycle suspension cases.

## 8. Recommended next slice

**Phosphor Contours Balanced**, once you confirm the cleanup is accepted: a private `applyTier` on the scene (PiSafe `current` ↔ `balanced`) returning `effectiveContourLevel()`, plus wiring controller → scene → ACK behind an off-by-default switch, verified on desktop.

Limits: reported Pi gain is +8.85 % (19.07 → 20.76 FPS, exploratory, older binary), about 48 ms per frame, still above the provisional 45 ms trigger. Desktop quality must report no change, and reallocation clears history.

## Project completion fields

- **Deviations:** no runtime wiring; application not built; report placed in `docs/reviews/`.
- **New risks:** terminal `Failed` state as a cooldown target; GPU-only thermal input; synthetic vitals; unconnected performance setting.
- **Contract changes requested:** none now.

```text
WORK ITEM:                  Adaptive Runtime Phase 0/1 (no registry ID yet)
PREVIOUS STATUS:            READY (per assignment)
NEW STATUS:                 IMPLEMENTED

WHAT CHANGED:               Profile registry, controller, telemetry adapter, tests
WHAT WAS PROVEN:            Deterministic behaviour on synthetic telemetry (desktop)
WHAT WAS NOT PROVEN:        Runtime integration, Pi behaviour, thresholds, thermal safety

NEW EVIDENCE:               adaptive_quality_tests 204/204; per-scene ring table
NEW RISKS:                  See above
NEW BLOCKERS:               Phosphor Contours cleanup acceptance (next slice only)

NEXT ACTION:                Manager decisions in section 1
NEXT GATE:                  Domain-manager review

REGISTRY UPDATE REQUIRED: YES
ROADMAP UPDATE REQUIRED: NO
DECISION LOG UPDATE REQUIRED: NO
ARCHITECTURE HANDOFF REQUIRED: NO
```

Nothing was staged, committed or pushed. No ROCK Pi, GPU or thermal workload was run.
