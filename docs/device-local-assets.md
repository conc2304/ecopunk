# Device-local assets (`assets/local/`)

Clips uploaded or imported on the Pi live in their own tree, so a deployment and the device's own uploads never
conflict.

| Tree | Owner | Written by | Deploy |
|---|---|---|---|
| `assets/shared/` | the repo | developers (`tools/ingest/ingest_media.py` on the Mac), committed | rsynced to the Pi |
| `assets/local/` | the device | the on-device portal and USB/SD import (publish pipeline) | `scripts/deploy.sh` excludes it: never sent, never overwritten, never deleted (not even by `--clean`) |

`assets/local/` mirrors the layout of `assets/shared/`: `media/`, `blob/blob-detection-profiles.json`,
`clip-activity/clip-activity.json`, `thumbnails/media/<mediaId>.png`. It is git-ignored. `ECOPUNK_LOCAL_ASSETS`
relocates it (tests, dev).

## How the runtime uses both

- **Catalog.** `VideoPlaybackService` scans `assets/shared/media` and then `assets/local/media`
  (`Config::localMediaRoot`). A local clip's catalog path is `local/<file>`, so its `mediaId` (a hash of that path)
  never equals a deployed clip's, even for the same file name. Deployed ids are unchanged.
- **Blob presets.** `BlobProductionScene` reads both preset files; an id found in the local file wins. The runtime
  never writes either.
- **Clip activity.** Both files are loaded; deployed curves are kept when a file name appears in both.
- **Thumbnails.** The HUD looks in `assets/shared/thumbnails` first, then `assets/local/thumbnails`.

## How uploads reach it

The portal (`tools/media-portal`) and the import service (`tools/media-import`) default their publish target to
`assets/local` (they set `INGEST_ASSETS_DIR` for the ingest subprocess; a value set by the caller still wins).
`tools/ingest/ingest_media.py` computes the `local/`-prefixed id automatically when it publishes into that tree, and
refuses a name already used by a deployed clip. Its thumbnail step runs `thumbnails.py generate --media-only`, which
is allowed on the board (one ffmpeg frame, written into `assets/local/thumbnails`); scene and mode images still come
from the development machine.

Run by a developer without `INGEST_ASSETS_DIR`, `ingest_media.py` still publishes into `assets/shared` as before.

## Blob presets for Pi uploads

A Pi upload is published without a Blob preset (`--defer-calibration`, the default for `assets/local`): the upload takes
seconds, and the Blob scene calibrates the clip on the device while it plays; see
[`blob-on-device-calibration.md`](blob-on-device-calibration.md).

## Keeping a Pi upload

`scripts/pull-device-assets.sh [--dry-run]` copies the Pi's `assets/local/` into the checkout's `assets/local/`
(nothing is deleted on either side). To make a clip part of the deployed set, re-ingest it into the repo:

    python3 tools/ingest/ingest_media.py assets/local/media/<clip>.mp4

Its Blob preset is calibrated again and its mediaId changes (no `local/` prefix), then delete the clip on the Pi.

## Limits

- Not run on a Pi. Verified on the Mac: `shared/src/video-playback/test` (`make -f Makefile.tests test-local-root`),
  the Python suites for thumbnails, portal and import, and a syntax check of `ExperienceRuntime.cpp`; the full
  runtime was not rebuilt or launched.
- Uploads no longer need the calibration runner on the Pi (calibration is deferred to the runtime); `--calibrate-now` still does.
- Per-clip Blob profile edits made on the Mac for a clip that exists only on the Pi do not apply (different ids).
