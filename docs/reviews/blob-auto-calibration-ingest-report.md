# Blob Auto-Calibration and Media Ingest — Implementation Report

**Date:** 2026-11-17
**Status:** IMPLEMENTED on Mac (tooling). **Not Pi-validated. Not deployed. Not committed by this session.**
**Operating procedure:** [`../blob-media-ingest-runbook.md`](../blob-media-ingest-runbook.md) · **Method:** [`../../tools/blob-calibration/README.md`](../../tools/blob-calibration/README.md)

## 1. Summary

Adding a clip used to mean hand-tuning its Blob detector preset in `blob-region-prototype`. There is now one command that normalizes a clip, measures its motion, auto-calibrates the five detector fields by replaying the clip through the **production** `BlobDetector` and `BlobTracker`, verifies the package with production catalog/profile code, and publishes it atomically. A trial mode (`--stage-dir`) runs everything without touching `assets/`, and `--preview` renders a side-by-side tracking video for visual verification. The runtime reads the result at startup (restart required; no hot reload).

Product rule honoured: **no clip is accepted or rejected for its Blob activity.** A poor fit yields an informational confidence label and reasons, never a refusal. Failures are technical only.

Operator feedback in the session: the auto-calibrated presets for the operator's trial clips "look good" in the preview. That statement is **not** a recorded verification artifact; it is noted here as context only.

## 2. Files inspected

`tools/convert_media.sh`, `tools/clip-activity/generate-clip-activity.py`, `tools/blob-preset-coverage/*`, `scripts/deploy.sh`, `scripts/check-blob-detection-presets.sh`, `shared/src/Blob{Detector,Tracker}.{h,cpp}`, `shared/src/BlobDetectionProfile{Store,Apply}.*`, `shared/src/VideoRegion*.{h,cpp}`, `shared/src/video-playback/MediaCatalog.{h,cpp}`, `sketches/experience_runtime/src/BlobProductionScene.cpp`, `sketches/blob-region-prototype/src/{ofApp,BlobSceneCore}.*`, `assets/shared/{media,blob,clip-activity}`, `docs/reviews/blob-per-video-detection-presets-report.md`, `docs/scene-observability-profile-probe-report.md`, project `CLAUDE.md` files and the work registry (protocol only).

## 3. Files changed

**Modified**
- `shared/src/BlobDetectionProfileStore.{h,cpp}` — schema 1–2 accepted, 2 written; optional provenance (`sourceHash`, `calibration`) with `sourceHash()`, `calibration()`, `setProvenance()`, `erase()`.
- `sketches/experience_runtime/src/BlobProductionScene.cpp` — `core_.reset()` on media change, right after the profile is applied.
- `sketches/experience_runtime/test/blob_detection_profile_tests.cpp`, `tools/blob-preset-coverage/test/blob_preset_coverage_tests.cpp` — schema-rejection cases moved to version 3; new provenance/upgrade/erase tests.
- `assets/shared/blob/blob-detection-profiles.json` — removed the stale `media.auto.61933905` entry (authorised). Nothing else in that file changed.

**New**
- `sketches/blob-calibration-runner/` — openFrameworks app (hidden window) that `#include`s the production `BlobDetector`, `BlobTracker`, `BlobDetectionProfileStore`, `VideoRegionMath` and `MediaCatalog` sources; replay metrics, batch candidate mode, `--render` overlay preview with a built-in bitmap font.
- `tools/blob-calibration/` — `blobcal.py`, `build_reference.py`, `calibrate_clip.py`, `validate_corpus.py`, `render_preview.py`, `test_blobcal.py`, `README.md`, `reference/corpus-reference.json`.
- `tools/ingest/ingest_media.py` — the DAG command; `tools/ingest/cache/` is generated.
- `docs/blob-media-ingest-runbook.md`, this report.

**Docs updated:** `README.md` (Media section pointer), `CLAUDE.md` (agent guidance), `docs/blob-region-architecture.md` (pointer), `tools/blob-preset-coverage/README.md` ("Adding a new video"), the TODO in `tools/clip-activity/generate-clip-activity.py`.

**Published through the pipeline (2026-11-17, operator-requested):** three clips — `birds-perch-on-a-branch.mp4` (`media.auto.731d3e18`), `rotating-liquid.mp4` (`media.auto.40cafec1`), `green-caterpillar-crawling.mp4` (`media.auto.ec1b23fd`) — each normalized to 960x540 H.264 Main, with a profile entry (confidence high for all three) and a `clip-activity.json` entry. Their calibrations came from the cache of earlier staged trials of the same footage (identical normalized content hash), i.e. the presets the operator had already reviewed. After this, `assets/shared` holds 28 clips and 28 profiles; `blob_preset_coverage` reports 28/28 PASS and `generate-clip-activity.py --check` reports current. The 25 pre-existing profile entries are unchanged.

**Consequence:** `blob-detection-profiles.json` is now **schema 2** (see §7 risk 1). It has **not** been back-filled with `sourceHash` for the 25 older entries.

**Not changed:** the 25 pre-existing media files, shared video/catalog code, `deploy.sh`, any sketch other than `experience_runtime`.

## 4. Tests / builds run

| Check | Result |
|---|---|
| `blob_detection_profile_tests` | 200/200 |
| `blob_preset_coverage` tests + deploy-gate tests | pass (11/11 gate) |
| `tools/blob-calibration` unit tests | 20/20 |
| `experience_runtime` Release build with the reset change | links |
| `blob-calibration-runner` Release build | compiles |
| Runner equivalence: sampled-grid vs full-frame vs streaming, 3 clips | metrics identical |
| Runner determinism (same input, twice) | identical apart from timing |
| Runner stress after `_Exit`, 2 clips x 10 | 20/20 clean (4 of the first 12 runs had failed before) |
| Staged ingest end to end + `--preview` (copy of an existing clip, then operator's clips) | completes; real `assets/shared` hash unchanged before/after |
| Ingest failure path (non-video) | fails at probe; "Nothing was published" |
| Re-run of an ingest | calibration and activity served from cache |
| `blob_preset_coverage` on real assets | 25/25, no stale presets, PASS |

**Not run:** the `experience_runtime` app itself; any Pi build or run; `scripts/deploy.sh`.

## 5. Results

25-clip validation, leave-one-out reference, scoring v2 (lower score is better):

| | Hand-tuned | Auto | Defaults |
|---|---|---|---|
| Median score | 0.300 | 0.000 | 4.53 |
| Blob activity follows clip motion (median rank corr.) | +0.40 | +0.44 | — |
| Busy stretches with no tracks (mean) | 5% | 0% | — |

Auto confidence: 22 high, 3 medium (Bonfire, Melting_Flower, Rainfall). The score is what the calibrator optimizes, so "auto beats hand" is not evidence of better quality.

Findings that shaped the design:
- The production defaults put **0 of 25** clips inside the reference envelope; most get no usable tracks. Per-clip tuning is necessary.
- Clip motion level does **not** predict the hand-tuned magnitude (|r| ≤ 0.31), so the target is not scaled by activity.
- The hand-tuned presets **do** make blob occupancy follow clip motion (median +0.46), which is what v2 scores.
- A first scoring (v1: distance to the corpus p10–p90 envelope) pulled deliberately sparse/dense clips toward the middle; replaced by v2 before use.
- **Clip-to-clip density order is not reproduced** (rank correlation with the hand-tuned presets: tracks −0.03, occupancy +0.16, births −0.06, lifetime +0.12), though the spread is preserved. Many candidates tie at score 0, so which one wins is incidental.

## 6. Deviations from the request

- No frame-sample coarse prefilter: a full-clip evaluation costs ~1 s, so every candidate is evaluated over the whole clip with the real tracker.
- The runner is an openFrameworks app with a hidden window (not a plain CLI) because the production detector allocates GL textures; it includes the production sources instead of re-implementing them.
- Added `--stage-dir`, `--preview`, `render_preview.py` and auto-open on request during the session.
- A `/tmp/x.csv` trace file was written early in the session; its removal was denied, so it remains. Three stale/test ingest-cache entries (`tools/ingest/cache/`: one v1 calibration, one calibration and one activity entry from a pipeline test) also remain because file deletion was denied; they are harmless (they cannot match a current fingerprint, or are keyed to a test copy).
- Nothing staged, committed, pushed or deployed. No `rm` or git commands were run against project files.

## 7. Newly discovered risks

1. **Deploy order (now live: the real profile file is schema 2).** Once the profile file is schema 2, a runtime built before the store change rejects the **whole file** and every clip silently uses detector defaults.
2. **Render-rate assumption.** Calibration assumes 60 fps rendering (production does not set a rate). Detector cadence depends on it; the Pi's actual rate is unknown to the tooling.
3. **Density character.** Auto does not reproduce which clips the operator made sparse or dense (§5).
4. **No operator-validation record** for the 25 shipped presets; the reference is "what shipped". Tracker settings were never persisted per clip.
5. **Decode equivalence** (ffmpeg `rgb24` vs the runtime decoder, colour range for `yuvj420p`) is unmeasured.
6. **Runner stability** (crash or hang at process exit) was fixed by `_Exit`; 20 clean runs do not prove an intermittent bug is gone. The tool uses a 10-minute timeout and reports a technical error.
7. **Media-switch reset is untested in the running app**, and fragments on screen at a switch now vanish instead of dissolving.
8. **`sourceHash` is not checked at runtime**; a re-encoded clip under an old name keeps its old profile until re-ingested with `--replace`.
9. **No removal command**: deleting a clip leaves a stale profile and activity entry.
10. **Identity is still path-based** (`fnv1a32` of the relative path): renaming a clip orphans its profile.

## 8. Contract changes requested (for Architecture review)

The Blob profile file is Blob-local (not a Shared Video or Shared Effects schema), but it has runtime consumers and an authoring tool, so it is listed here.

1. **`blob-detection-profiles.json` schema 1 → 2.** New optional per-entry fields `sourceHash` (SHA-256 of the normalized media) and `calibration` (algorithm version, reference-corpus revision, seed, detector-source hash, confidence, score, metrics, method). Readers accept 1–2; unknown fields are preserved. Operator authorised the bump.
2. **Behaviour change** in `BlobProductionScene::update`: the Blob core is reset on a media change (detector reference frame, tracker tracks and ids, region-controller fragments).
3. **Proposed, not implemented:** a runtime staleness check on `sourceHash`, and a profile/clip removal command.

No change to the canonical media root, `VideoPlaybackService`, the media catalog, `MediaCatalog` ID synthesis, or any HUD/scene contract.

## 9. Recommended next step

1. The three clips are published; restart the app and watch them in the runtime (the only check that includes the fragment effects), and switch between clips to exercise the reset.
2. Decide the Pi's render rate; set `RENDER_FPS`, rebuild the reference, re-validate.
3. Build the Pi runtime with the new store **before or with** the schema-2 profile file; then run `--backfill-source-hashes` and deploy.
4. Decide on the density tie-break (a weak pull toward the corpus median, or a per-clip sparse/medium/dense marker) after looking at more previews.
5. Add a `reviewed` marker to profiles written by the prototype's save key.

---

```text
WORK ITEM: Blob auto-calibration and media ingest (new item; proposed ID BLOB-ING-001 — Architecture to assign)
PREVIOUS STATUS: none (not in the registry)
NEW STATUS: IMPLEMENTED (Mac tooling only; not VERIFIED, not COMMITTED). Three operator clips published to assets/shared on 2026-11-17.

WHAT CHANGED: see §3 — profile store schema 2, calibration runner sketch, calibration and ingest tooling,
  scene reset on media change, one stale profile removed, runbook and report.
WHAT WAS PROVEN: tooling builds and its unit tests pass; the replay runner matches full-frame replay on 3
  clips and is deterministic; staged ingest runs end to end without touching assets/; the package check
  accepts staged output via production code; validation on the 25 reference clips (§5).
WHAT WAS NOT PROVEN: runtime behaviour on a media switch; behaviour on the Pi; presets at the Pi's frame
  rate; decode equivalence with the runtime decoder; that the 25 shipped presets were operator-reviewed;
  that auto density matches the hand-tuned library's character.

NEW EVIDENCE: this report; tools/blob-calibration/reference/corpus-reference.json (revision recorded in
  the file); the validation run and previews are session artefacts, not committed.
NEW RISKS: §7 (deploy order; render-rate assumption; density character; unvalidated reference; reset untested).
NEW BLOCKERS: none for Mac-side use. A Pi deploy is blocked on building the runtime with the new store.

NEXT ACTION: restart the runtime and exercise the three published clips and clip switching in the running app (§9.1); decide Pi render rate; build the Pi runtime with the new store before deploying.
NEXT GATE: Architecture review of the profile schema 2 and the media-change reset (§8), then Pi validation.

REGISTRY UPDATE REQUIRED: YES
ROADMAP UPDATE REQUIRED: NO
DECISION LOG UPDATE REQUIRED: YES  (profile schema 2; auto-calibration as the standard way to create per-clip presets)
ARCHITECTURE HANDOFF REQUIRED: YES  (schema change and runtime behaviour change, §8)
```

```markdown
## Work Registry Update

Work Item: BLOB-ING-001 — Blob auto-calibration and media ingest (proposed ID)
Date: 2026-11-17
Owner: Media Ingest / Shared Video tooling, with Blob scene input

Previous Status: (new)
Proposed Status: IMPLEMENTED

Evidence:
- docs/reviews/blob-auto-calibration-ingest-report.md
- docs/blob-media-ingest-runbook.md
- unit tests 200/200 (profile store), 20/20 (calibration), coverage + deploy-gate tests pass
- 25-clip leave-one-out validation (report §5)

Gate Changes:
- none claimed; no acceptance evidence beyond the above

Source State:
Working tree changes made by this session; nothing staged or committed. The project's git state was not
inspected from this session.

Dependencies Changed:
- BlobDetectionProfileStore now reads schema 1–2 (profile file readers in experience_runtime, blob-region-prototype,
  tools/blob-preset-coverage)
- Pi deploy must carry the rebuilt runtime before or with the schema-2 profile file

Next Action:
Exercise operator-chosen clips in the running app; decide the Pi render rate; build the Pi runtime with the new store.

Architecture Review Required:
YES
```
