# Phosphor Contours render core

Header-only pipeline (`PhosphorContoursPipeline.h`, `PhosphorContoursShaders.h`, `PhosphorContoursParams.h`) used by the `experience_runtime` Phosphor Contours scene and by
`sketches/phosphor-contours` (standalone developer sketch).

## Settings of the runtime scene

All are optional environment variables read once at scene setup. Values are exact and case-sensitive. An unrecognised `QUALITY`, `RASTER` or `CONTOUR` value is logged as an error and the default is used.

| `EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_…` | values (default first) | meaning |
|---|---|---|
| `QUALITY` | `desktop`, `pisafe` | target sizes and persistence |
| `RASTER` | `legacy`, `row-cache` | same pixels; `row-cache` does less work and falls back to `legacy` by itself if its programs or float32 target cannot be created |
| `CONTOUR` | `current`, `balanced`, `aggressive` | PiSafe contour target at 1280x720: 640x360, 480x270, 320x180. The reduced levels are a deliberate quality reduction. Desktop quality ignores it |
| `ACCUM` | skip when idle; `always` | rollback: always run the accumulate pass |
| `FINAL` | direct; `copy` | rollback: composite into the pipeline's own target, then copy |
| `PRESET`, `DENSITY`, `DECAY`, `SEED` | scene defaults | startup mode / selectors / seed |
| `SCENE` | unset | start the runtime in this scene |

Idle-accumulation skip and direct-final rendering are **on by default**. PiSafe, `row-cache` and a reduced contour level are **not** defaults: each must be set explicitly.

### The retained ROCK Pi combination

    EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_QUALITY=pisafe
    EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_RASTER=row-cache
    EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_CONTOUR=balanced      # or leave unset for current (640x360)

## What is logged

Once per setup: shader compile results, `contour quality: requested=… effective=… target=…` (again only if the level or size changes) and
`PhosphorContours: effective: …`, which states the configuration **actually in force** after any rejection or fallback.
Errors / warnings: invalid setting values, shader compile or link failures, `row-cache FALLBACK to legacy raster: …`, `contour quality FALLBACK to current: …`.
There is no per-frame or periodic logging and no file output.

## Developer diagnostics

* Harness (regression checks, desktop): `EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_SCENE=1 EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_HARNESS=1`; add `…_HARNESS_MEDIA=<name>` to also seek a clip and
  `…_TAG=<text>` to prefix its screenshots (`bin/data/captures/phosphor-contours/`). It blocks the main thread for readbacks: frame spikes during a harness run are expected. Do not use it to measure performance.
* Preset / shader-math tests: `make -C sketches/experience_runtime/test -f Makefile.tests phosphor_contours_tests`, then run the binary.
* `phc::Pipeline::setPassTiming()` (adds `glFinish`; used by the standalone sketch) and the `…ForTesting` fault seams are off unless a caller turns them on.

## ROCK Pi 4B performance envelope (exploratory)

PiSafe, row-cache, idle-accumulation skip, direct final, shared video playback active, 1280x720. Candidate binary `b98a1f079dd669891bc73193b250fd4a5387fdcb7618e9abd8920aca573b5c24`,
plan `1581df1856627951a6787f6653ecdd9445f1f06a1ec13eebbf6a88f52adf47d7` (that binary predates the release cleanup; the cleanup was verified pixel-identical on desktop, not re-measured on the Pi).
Figures as reported by the ROCK Pi owner; not a frozen-supervisor qualification.

| contour | accepted FPS (2 runs) | p99 frame ms | frames > 100 ms |
|---|---|---|---|
| current 640x360 | 19.06 / 19.08 | 68.6 / 69.4 | 0 % |
| balanced 480x270 | 20.76 / 20.76 | 64.9 / 64.7 | 0 % |

Balanced is +8.85 % (mean 20.76 vs 19.07 FPS). **The 24 FPS goal was not met.** GPU monitor coverage was complete with no detected fault in those runs; earlier unexplained Panfrost faults remain open.
`aggressive` was not measured. Pi evidence is kept on the device and is not part of this repository.

## History

The experiment records (`docs/reviews/phc-*-artifact/`) and the campaign tooling (`scripts/oc003_phc_*`) are historical evidence for earlier builds. The tooling expects log lines and switches
(`path …`, `ReadbackStats`, diagnostic and early-out variants) that this code no longer has, so it does not apply to current builds.
