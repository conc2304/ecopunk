# OC-006 — Orbit Console RAW-only UX (implementation record)

Orbit is now a decoded-video colour instrument: A and B always bind `HudFrameData::sceneColorRaw`; the only choice per observation is the metric AVG / DOM / VIB. Defaults **A = VIB, B = DOM**.

## Changes
- `OrbitObservationConfig.h`: defaults A=Raw/Vib, B=Raw/Dom; `source` kept ONLY for backward-compatible storage and normalised to Raw in `orbitFromTokens` (legacy "fx" accepted, ignored) and `setCommitted`; editor items now AVG, DOM, VIB, DONE (`kOrbitEditItemCount` 6→4); metric-only editor layout; `orbitMetricWord()` (AVERAGE/DOMINANT/VIBRANT).
- `OrbitDraw.h` `orbitBoundSource` and `SparklineWidget.cpp` always use the RAW slot of the metric; titles "A VIBRANT"/"B DOMINANT"; legend shows the metric only; the editor no longer shows SOURCE, FX/RAW, or the stale "NO DATA" caption under DOM/VIB; missing AVG reads "NO RAW VIDEO".
- `InstallationControl.h`: defaults orbitA raw/vib, orbitB raw/dom. Schema and file shape unchanged (source token still written, as "raw"). `ExperienceRuntime.cpp`: editor log line is metric-only.
- Not changed: SceneColorSnapshot, geometry, skins, focus-stop count, acquisition defaults, GPU samplers. The model still builds the FX slots from the independent FX snapshot (diagnostics); no observation can bind them.

## Migration / persistence
Legacy `fx/avg`, `fx/dom` files load with their metrics and render RAW (o2_legacy). A file with no orbit block gives VIB/DOM (o1_fresh). Nothing is rewritten on load (settings sha256 identical before/after every run, `run.py`); persistence happens only on the existing Done commit, which writes `raw.<metric>`. A commit of an unchanged value still writes nothing. An untouched legacy "fx" source for the other observation stays as saved on disk.

## Tests (all pass)
hud_orbit_config_tests 118 (rewritten: defaults, 4 editor items only, 9 metric combos, RAW-only data truth, legacy FX normalisation, no substitution, tokens), hud_orbit_predominant_tests 33, hud_orbit_tests 57, hud_presentation_tests 1435, hud_real_frame_tests 326, installation_control_tests 73 (defaults/commit expectations updated), experience_settings_page_tests, oc003f suite (cpu_raw 46, raw_source 56, color_profile 38). Release build OK.

## Real runtime (cpu-raw-only profile, real decoded video; evidence in `oc006-orbit-raw-only-evidence/`)
- o1_fresh.png: fresh defaults "A VIBRANT" / "B DOMINANT", RAW only; `fxGpu=off rawGpu=off cpuRaw=on predominant=on rawSource=cpu`; FX snapshot null on every publish line.
- o2_legacy.png: saved fx/avg, fx/dom -> "A AVERAGE"/"B DOMINANT" with RAW values. o3_avgdom.png: AVG selectable on A.
- o4_before/after.png + log: media change, RAW gen 1→2→3, each `count=0`; histories restart on the new clip.

## Not verified / caveats
- Interactive editor (open, step, Done, Escape) was NOT exercised in the real app (no input synthesis); covered by the OF-free state-machine tests and layout checks only. Editor drawing was not screenshotted.
- Invalid-vibrant `NOT AVAILABLE` / `NO VIB COLOR` rendering in the real app was not forced; covered by the model tests.
- The opt-in dev harnesses `OrbitInjectHarness.cpp` / `PredominantHarness.cpp` still assert the old FX binding and will report failures if run; not updated (not a production path).
- The OF makefile does not track these headers: a forced recompile (touching dependents) was needed; a stale build showed the old defaults before this was found.
- Legend text still sits tight against "AXES 0-1" (pre-existing; not redesigned).
