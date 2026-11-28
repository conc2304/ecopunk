# Runbook — Adding a video (ingest + Blob auto-calibration)

**Audience:** whoever adds or replaces footage in the installation.
**Status:** Mac-side tooling implemented and validated on the 25 shipped clips; **not validated on the Pi**. Evidence and open risks: [`reviews/blob-auto-calibration-ingest-report.md`](reviews/blob-auto-calibration-ingest-report.md). Method detail: [`../tools/blob-calibration/README.md`](../tools/blob-calibration/README.md).

One command takes a source video from "any file" to "ready for every scene": it normalizes the video, measures its motion, auto-calibrates its Blob detector preset, verifies the package with production code and publishes it. **A clip is never rejected for how it looks.** It fails only for a technical reason (unreadable file, ffmpeg or runner failure, package check). Unusual footage still gets the best-fitting preset plus a confidence label.

There is **no hot reload**. The catalog and the profile file are read at startup, so restart the runtime to pick up a new clip.

---

## 1. One-time setup (per machine)

```sh
make -C sketches/blob-calibration-runner Release      # replay runner (compiles the production BlobDetector/BlobTracker)
make -C tools/blob-preset-coverage                    # used by the package check and the deploy gate
```

Needs `ffmpeg` and `ffprobe` on `PATH` and `python3`. Everything runs on the dev machine; the Pi only reads the finished files.

Smoke test: `python3 -I -m unittest discover -s tools/blob-calibration -p 'test_*.py'` (20 tests, no media needed).

## 2. Try a clip without touching the runtime (recommended first)

```sh
python3 tools/ingest/ingest_media.py ~/Downloads/clip.mov --stage-dir ~/blob-trial --preview
```

- Runs every step but writes into `~/blob-trial/{media,blob,clip-activity}/` instead of `assets/shared/`. The runtime never sees it. The flag refuses to point at the real `assets/shared`.
- `--preview` renders `~/blob-trial/previews/<clip>-compare.mp4` (or `tools/ingest/previews/<clip>-compare.mp4` when publishing for real) and opens it when done in an interactive terminal (`--no-open` to suppress).
- About 50 s per clip (~25–35 s of that is calibration).
- `--plan` shows the dependency plan and cache status and does no work.

**Reading the preview** — panels left to right: `AUTO <confidence>` (the new preset), `STORED` (the hand-tuned preset, only for the 25 existing clips), `DEFAULTS` (production defaults, the "no per-clip tuning" baseline). White boxes are raw detections, coloured boxes are tracked regions (one colour per track; thin = held while missing), yellow squares at the top-left count live tracks. It shows regions only, not the fragment effects the runtime draws on them, and replays the clip once (production loops).

Judge: do boxes sit on things that matter, or flicker on background noise? Is it too busy or too empty next to the existing clips? Do tracks last, or keep changing colour? A very large box over most of the frame can happen when the chosen `maxBlobAreaNormalized` is high (0.5–0.7).

Any clip can be previewed on its own, including the existing ones:

```sh
python3 tools/blob-calibration/render_preview.py assets/shared/media/Bonfire.mp4 --out ~/bonfire-compare.mp4
```

## 3. Publish for real

```sh
python3 tools/ingest/ingest_media.py ~/Downloads/clip.mov                 # name = file stem + .mp4
python3 tools/ingest/ingest_media.py ~/Downloads/clip.mov --name Forest_Fire.mp4
```

Calibration results are cached (`tools/ingest/cache/`), so publishing a clip you already staged takes seconds. The cache key is the normalized file's hash, the calibration version, the reference-corpus revision, the seed and a hash of the detector/tracker sources; changing any of them recalibrates.

**The file name is the catalog key.** The media ID is `media.auto.` + FNV-1a-32 of the name (`MediaCatalog::synthesizeMediaId`), so choose the final name before publishing. Renaming later changes the ID and orphans the profile (the coverage tool lists it as a stale preset).

Publication writes three things, each via temp file + rename, **in this order**, restoring the earlier ones if a later one fails:

| Order | File | Change |
|---|---|---|
| 1 | `assets/shared/blob/blob-detection-profiles.json` | new entry: the five detector fields + `sourceHash` + `calibration` metadata; `schemaVersion` becomes 2 |
| 2 | `assets/shared/clip-activity/clip-activity.json` | new clip entry (same format as `tools/clip-activity/generate-clip-activity.py`) |
| 3 | `assets/shared/media/<name>.mp4` | the normalized clip, last, so it never appears without its sidecars |

Then **restart the runtime** (and, if the installation is running, restart it on the Pi too — see §5).

An existing name is refused unless you pass `--replace`, which recalibrates and overwrites that clip.

## 4. What the steps do

| # | Step | Output / rule |
|---|---|---|
| 1 | source-probe | codec, size, fps, duration. Fails only if there is no usable video stream |
| 2 | video-normalize | MP4, H.264 Main, level 3.1, yuv420p, no audio, 540p preferred (720p max), 24 or 30 fps, HDR tone-mapped. Same rules as `tools/convert_media.sh`; already-conforming files are copied unchanged |
| 3 | source-hash | SHA-256 of the normalized file (the content identity stored as `sourceHash`) |
| 4 | activity-sidecar | motion series at 0.1 s (cached) |
| 5 | blob-calibrate | the five detector fields, chosen by a seeded search (§6) (cached) |
| 6 | package-integrity-check | decodes the clip; the production `MediaCatalog` and `BlobDetectionProfileStore` accept the staged files (via `blob_preset_coverage`) |
| 7 | atomic-publish | as §3 |
| 8 | preview-render | only with `--preview` |

After a real publish the tool also makes the clip's HUD catalog thumbnail ([`tools/thumbnails`](../tools/thumbnails/README.md)). A failure there is only a warning.

## 5. Deploying to the Pi (human step)

Nothing here deploys. Deployment stays a manual `scripts/deploy.sh`.

- **Order matters for schema 2.** The profile file is schema 2 once any clip is ingested (or after `--backfill-source-hashes`); **as of 2026-11-17 the real file already is**. A runtime built **before** the schema-2 store change rejects the whole file and every clip silently falls back to detector defaults. Deploy a runtime built with the new `BlobDetectionProfileStore` **in the same deploy as, or before,** the profile file. Confirm on the Pi's startup log that the profiles load (`[BlobDetectionProfile] profiles: loaded N from …`).
- `scripts/deploy.sh` runs the preset-coverage gate first (`scripts/check-blob-detection-presets.sh`): PASS when every production video has a profile. Clips ingested with this tool always have one.
- `sourceHash` is recorded but **not yet checked at runtime**. Nothing stops a re-encoded clip under the same name from keeping an old profile except re-running ingest with `--replace`.

## 6. How the preset is chosen (short)

The tool replays the whole clip through the **real** `BlobDetector` + `BlobTracker` (simulated render rate 60 fps, `dt = 1/60`, `processEveryNFrames = 2`) for ~60–75 candidate settings of `threshold`, `minBlobAreaNormalized`, `maxBlobAreaNormalized`, `erodeIterations`, `dilateIterations`. Tracker settings, analysis size and `maxBlobs` stay at production defaults. A candidate is scored on whether blob activity **follows the clip's own motion over time** (capped at what the 25 hand-tuned clips achieve), penalized for being empty while the clip is busy, and kept inside a wide band of extremes. There is no target blob count, so a sparse clip can stay sparse. Search is seeded (`--seed`), so a given clip gives the same result every time.

**Confidence** is informational: `high` = nothing outside what the reference clips show; `medium` = one or two small differences; `low` = a poor fit or no tracks at all. The preset is published regardless; look at the preview.

## 7. Maintenance

**Rebuild the reference corpus** only deliberately — when the detector/tracker code changes, when the assumed render rate changes, or when the reference set should change:

```sh
python3 tools/blob-calibration/build_reference.py        # ~1 min; writes tools/blob-calibration/reference/corpus-reference.json
```

It replays **every** clip in `assets/shared/media` that has a stored profile. After you have ingested new clips, those auto-calibrated clips would become part of the "reference", so rebuild from the original hand-tuned set unless you intend that. A new corpus revision invalidates cached calibrations.

**Re-run validation** (calibrate all 25 against a leave-one-out reference; ~20 min):

```sh
python3 tools/blob-calibration/validate_corpus.py --report /tmp/validation.json
```

**Back-fill content hashes** onto the existing profiles (one-off; makes the real profile file schema 2, so read §5 first):

```sh
python3 tools/ingest/ingest_media.py --backfill-source-hashes
```

**Remove a clip:** delete `assets/shared/media/<name>.mp4`, its entry in `clip-activity.json` (`tools/clip-activity/generate-clip-activity.py --check` reports it) and its profile entry (`blob_preset_coverage` lists it as a stale preset; it never deletes it). There is no removal command yet.

**Reset caches:** delete `tools/ingest/cache/*.json`.

## 8. Troubleshooting

| Symptom | Cause / fix |
|---|---|
| `replay runner not built` | `make -C sketches/blob-calibration-runner Release` |
| `coverage tool not built` | `make -C tools/blob-preset-coverage` |
| `source-probe FAILED … moov atom not found` | the source file is damaged or not a video; nothing was published |
| `error: … already exists in assets/shared/media` | pick another `--name`, or `--replace` to overwrite |
| `package check failed` | the staged profile or catalog entry was rejected by production code; nothing was published; the message includes the coverage tool output |
| `publish failed, earlier steps restored` | a write failed part-way; earlier files were restored. Check disk space and permissions, re-run |
| Preview is blank / has no boxes on a clip | that preset gives no tracks (the `STORED` panel of a very quiet clip can too). Compare the `AUTO` and `DEFAULTS` panels |
| Runner crashed or hung (rare) | an earlier version crashed or hung at process exit; fixed by `_Exit`, 20 of 20 later runs clean but not proven. The tool applies a 10-minute timeout and reports a technical error rather than hanging forever. Re-run; report it if it recurs |
| Clips look different in the runtime than in the preview | the preview shows detector/tracker regions only, replays once, and assumes 60 fps rendering. See §9 |

## 9. Known limits

- **Pi not validated.** Presets are calibrated at an assumed 60 fps render rate (production does not pin one). Detector cadence depends on it; calibrate at the rate the Pi actually runs (`RENDER_FPS` in `tools/blob-calibration/blobcal.py`, then rebuild the reference) before trusting presets there.
- **Density order is not reproduced.** Auto presets follow clip motion as well as the hand-tuned ones, but which clips come out sparse or dense does not match the hand-tuned library (rank correlation ≈ 0 across the 25 clips). Judge by eye.
- **Operator validation is not recorded.** Nothing records that each of the 25 shipped presets was reviewed; the reference is "what shipped".
- **Tracker settings were never persisted per clip**; the reference assumes production defaults.
- **Decode equivalence:** the runner decodes with ffmpeg `rgb24`; the runtime with its own decoder. Colour-range handling (e.g. `yuvj420p` sources) may differ slightly; not measured.
- **Media switch reset:** the runtime now resets Blob tracking on a clip change (`BlobProductionScene.cpp`); built, **not yet exercised in the running app**. Fragments on screen at the switch now vanish instead of dissolving.
