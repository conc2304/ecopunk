# Blob auto-calibration and media ingest

Adds a video with **one command** and gives it a Blob detector preset tuned to that clip, so
nobody hand-tunes in `blob-region-prototype` any more.

```sh
python3 tools/ingest/ingest_media.py path/to/clip.mov          # normalize, measure, calibrate, verify, publish
python3 tools/ingest/ingest_media.py path/to/clip.mov --plan   # dependency plan + cache status, no work
```

**Try clips without touching the runtime** (nothing under `assets/` is written; the flag refuses the real tree):

```sh
python3 tools/ingest/ingest_media.py clip.mov --stage-dir ~/blob-trial --preview
# -> ~/blob-trial/{media,blob,clip-activity}/ and ~/blob-trial/previews/clip-compare.mp4
python3 tools/blob-calibration/render_preview.py some_clip.mp4 --out cmp.mp4   # compare any clip, e.g. an existing one
```

The preview shows, per panel, the real production detector+tracker output over the clip (white = raw
detections, coloured = tracked regions, yellow squares = live-track count). Panels: AUTO (the new
preset, labelled with its confidence), DEFAULTS, and STORED (the hand-tuned preset) when the clip has one.
It shows regions, not the final fragment effects the runtime draws on them.

Then **restart the runtime**: the catalog and profile file are read at startup. There is no
hot reload. A clip is never rejected for how it looks; it fails only for a technical reason
(unreadable file, ffmpeg or runner failure, package integrity).

## One-time setup

```sh
make -C sketches/blob-calibration-runner Release      # the production-equivalent replay runner
make -C tools/blob-preset-coverage                    # used by the integrity check
python3 tools/blob-calibration/build_reference.py     # only when the reference corpus should change
```

## What runs (processor DAG)

| # | Processor | Needs | Output |
|---|---|---|---|
| 1 | source-probe | - | codec, size, fps, duration |
| 2 | video-normalize | 1 | MP4, H.264 Main, yuv420p, no audio, 540p preferred (same rules as `tools/convert_media.sh`) |
| 3 | source-hash | 2 | SHA-256 of the normalized file (the content identity) |
| 4 | activity-sidecar | 3 | entry for `assets/shared/clip-activity/clip-activity.json` (cached) |
| 5 | blob-calibrate | 3 | the five detector fields + diagnostics (cached) |
| 6 | package-integrity-check | 4, 5 | decodes; production `MediaCatalog` + `BlobDetectionProfileStore` accept it |
| 7 | atomic-publish | 6 | profile, then activity entry, then the clip; each temp+rename, restored on failure |

Cache: `tools/ingest/cache/`, keyed by media hash, calibration version, reference-corpus
revision, seed and a hash of the detector/tracker sources. Changing any of them recalibrates.

## How calibration works

* **Production code, not a substitute.** `sketches/blob-calibration-runner` compiles the real
  `BlobDetector`, `BlobTracker`, profile-apply code and `MediaCatalog`, and replays the decoded
  clip at a simulated render rate (default 60 fps, `dt = 1/60`, `processEveryNFrames = 2`).
  Frames are pre-sampled to the detector's 320x180 grid with its own nearest-neighbour index
  mapping, which gives metrics identical to feeding full frames (checked on three clips).
* **Tuned:** `threshold`, `minBlobAreaNormalized`, `maxBlobAreaNormalized`, `erodeIterations`,
  `dilateIterations` - exactly the fields the profile store holds. Tracker settings, analysis
  size, `processEveryNFrames` and `maxBlobs` stay at production defaults.
* **Selection = follow the clip, within wide limits.** The 25 shipped clips are replayed with their own
  stored presets (`reference/corpus-reference.json`). Those presets make blob activity follow the clip's
  own motion over time (median rank correlation of occupancy with the clip-activity series: +0.46), so
  a candidate is rewarded for that (capped at the corpus median) and penalized for being empty while the
  clip is busy. Magnitude and churn metrics (track counts, occupancy, births/min, lifetime, flicker) only
  have a wide band (corpus min..max, widened 10%) that stops extremes; there is no pull toward a typical
  count, so a sparse clip can stay sparse. Time at the `maxBlobs` cap is a mild nudge, "no tracks at all"
  a heavy penalty. Clip motion level does not predict the hand-tuned *magnitude* (|r| <= 0.31), so the
  target is not scaled by activity.
* **Search:** 40 seeded random candidates (the production defaults always included), then two
  rounds of one-step neighbours of the best three. Every candidate is evaluated over the whole
  clip through the real tracker (about 1 s each after a one-off decode), so no frame-sample
  proxy is needed. Deterministic for a given seed.
* **Output:** the best candidate, always published. `confidence` is informational: `high` =
  inside the envelope on every metric; otherwise the metrics that fall outside are listed.

## Known gaps (read before trusting the numbers)

* **Operator validation is not recorded.** The 25 stored presets are what production uses, but
  nothing records that someone judged each one good. Smallest fix: a `reviewed` marker per
  profile written by the prototype's save key. Until then the envelope is "what shipped", not
  verified ground truth.
* **Tracker settings were never persisted per clip.** The reference replay assumes production
  defaults. If production tracker settings differ, re-run `build_reference.py`.
* **Render rate is an assumption** (production does not pin one; 60 is the openFrameworks
  default). The Pi may run slower. Detector cadence depends on it, so calibrate at the rate the
  Pi actually runs (`RENDER_FPS` in `blobcal.py`).
* **Decode equivalence.** The runner decodes with ffmpeg (`rgb24`), the runtime with its own
  decoder. Colour-range handling (e.g. `yuvj420p` sources) may differ slightly. Not measured.
* **Magnitude is weakly determined.** Validated on the 25 reference clips with a leave-one-out
  reference: auto presets follow clip motion as well as the hand-tuned ones (median correlation +0.44 vs
  +0.40; busy bins left empty 0% vs 5%), but the clip-to-clip ORDER of density does not match the hand
  tuning (rank correlation about 0 for track count, occupancy, births, lifetime), although the spread is
  preserved. Many candidates tie at score 0, and which one wins is incidental. If sparse/dense character
  must match the hand-tuned library more closely, add a weak tie-break toward the corpus median, or capture
  operator intent per clip. Judge by eye on first use.

## Validation

```sh
python3 tools/blob-calibration/validate_corpus.py --report /tmp/validation.json
```

Calibrates every reference clip against a leave-one-out envelope and compares the auto result
with that clip's hand-tuned preset and with the production defaults. The second half is a human
step: render the hand-tuned and auto presets side by side for a few clips and look.

Unit tests (pure logic): `python3 -I -m unittest discover -s tools/blob-calibration -p 'test_*.py'`.
