# Blob calibration on the device

A clip uploaded or imported on the Pi is published **without a Blob preset**. The Blob scene tunes it while it plays, one
trial per loop of the clip, and keeps the best preset it has found. Nothing about a deployed clip changes.

## What the operator sees

- The upload finishes in seconds (convert if needed, motion curve, thumbnail, publish). The clip is in rotation at once and
  plays with the detector defaults.
- While Blob plays that clip, the primary-state region's second line reads `CALIBRATING 3/12`. When the search ends it reads
  `CALIBRATED` until the clip changes.
- The look changes at clip boundaries: each loop runs the next trial's preset for the first 15 s, then the best preset so
  far for the rest of the loop. Never mid-sentence: the tracker is reset at each loop start.

## How a trial works

`BlobCalibrator` (sketches/experience_runtime/src) is driven by `BlobProductionScene`:

1. **Eligibility.** Only clips from `assets/local/media` (catalog path `local/<file>`) with no preset in either profile file
   and no `settled` entry in `assets/local/blob/calibration-state.json`, and with a clip-activity curve. Deployed clips are
   never touched, whatever their preset.
2. **Start.** A trial can only start at the first second of a loop (a clip that is already mid-way waits for it to wrap).
3. **Measure.** For the first 15 s (shorter for short clips) `BlobCalibrationMeter` records, from the scene's own detector and
   tracker, the same metrics the offline calibration records. It samples on a fixed 60 Hz clock, so a Pi rendering at 30 fps
   scores like the 60 fps replay the thresholds were built from.
4. **Score.** `BlobCalibrationScore` (a port of `tools/blob-calibration/blobcal.py`; `blob_calibration_tests` pins it to
   Python on recorded runner output) compares the run with the corpus envelope and the clip's own motion curve.
5. **Step.** `BlobCalibrationSearch` picks the next candidate from the verdict (no blobs, too many, unstable): trial 1 is the
   production default; then bisect the threshold, then the minimum blob area, then single steps (dilate, erode, max area).
   It stops at the first trial inside the corpus range, after 12 trials, or when nothing new is left. A challenger must beat
   the best by 0.1 so noise does not flip the choice.
6. **Save.** After every trial the best preset so far is written to `assets/local/blob/blob-detection-profiles.json` and the
   search state to `calibration-state.json` (atomic writes), so a restart or power cut loses at most one trial.

A trial that is interrupted (clip changes, the scene is left, a seek, a stall) is discarded and the same candidate runs
again on a later loop. Trials only run while the Blob scene is active, so how fast a clip settles depends on how often the
scene shows it. Delete a clip's entry in `calibration-state.json` (and its preset) to calibrate it again.

## How good is it

`python3 tools/blob-calibration/validate_online_search.py` replays the search on the 25 corpus clips offline, with the same
headers (via `sketches/blob-calibration-runner --search`). On the corpus at the time of writing: **3.3 trials on average**,
the winner is inside the corpus range over the whole clip for 21 of 25 clips, better than the default preset for 23 and worse
for 1; for many clips its score is as low as the stored hand-tuned preset's. These are Mac numbers for the search quality;
**how long it takes on a Pi** (and what the runner costs frame time there) was not measured.

## Settings

| Variable | Effect |
|---|---|
| `EXPERIENCE_RUNTIME_BLOB_CALIBRATION=off` | no on-device calibration |
| `EXPERIENCE_RUNTIME_BLOB_CALIBRATION_WINDOW=<s>` | seconds of clip per trial (3 to 60, default 15); for testing |
| `ECOPUNK_LOCAL_ASSETS=<dir>` | relocates `assets/local` |

Ingest: publishing into `assets/local` defers calibration by default (`--defer-calibration`); `--calibrate-now` runs the full
offline calibration at upload instead (about 20 to 35 s on a Mac).

## Contract notes

- `BlobDetectionProfileStore` was documented as read-only for the production runtime. The runtime now writes the **device-local**
  profile file (never the deployed one) through the store's atomic `save`. The portal and import service only run while the
  experience is stopped, so there is no concurrent writer.
- `BlobDetector` gained `getRunCount()` (a monotonic counter of completed analysis passes).
- Presets written here have no `sourceHash`/provenance (schema 1 entries inside a schema file are accepted).
