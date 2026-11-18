# Media import (USB / SD card)

**Audience:** whoever operates or extends Admin > Media Management.
**Status:** desktop-verified end to end on a Mac with a *simulated* drive folder. **Not run on a Rock Pi 4B, and no physical USB drive or SD card was used.** See "Not proven".

## What the operator does

1. While the artwork runs, plug in a USB drive or SD card. Nothing happens on screen except that Settings > MEDIA > **Import Media** now reads `MEDIA DETECTED: <name> - IMPORT AVAILABLE`. No modal, no pause, nothing mounted or read by the runtime.
2. Settings > MEDIA > Import Media. Pick the drive, tick videos (or SELECT ALL), review the storage lines, **COPY & IMPORT**.
3. Files are copied into internal staging with real byte progress, hashed and re-verified. The screen then says **SAFE TO REMOVE THE DRIVE** (and offers EJECT where the platform supports it). The experience keeps running the whole time.
4. **PROCESS n STAGED CLIPS NOW** asks first (default NOT NOW), because it stops the experience. Under the supervisor the experience exits, the maintenance shell converts / times / tunes / validates / installs each clip one at a time, and the supervisor restarts the experience, which reads the new catalog.
5. EXIT before processing keeps staged clips for later; they are durable.

## Parts (one core, adapters on the edge)

| Part | Where | Role |
|---|---|---|
| Core | `tools/media-import/import_core.py` | durable `JobStore`, processor DAG (cycle / missing / duplicate checks), `Coordinator` (copy, queue, cancel, retry, recover, single status snapshot) |
| Source adapters | `tools/media-import/sources.py` | `VolumeSource` (macOS `/Volumes`, Linux udisks2 roots), `DirectorySource` (dev/CI "drives" = folders). A future hotspot / LAN adapter only has to deliver a staged file: `devices / scan / copy / present / eject` |
| Processors | `tools/media-import/processors.py` | `source-verify` then `ingest`, which runs the repo's one ingest tool `tools/ingest/ingest_media.py` (normalize, timing sidecar, adaptive Blob calibration with the production detector, package validation, atomic publish). Nothing is re-implemented |
| Service | `tools/media-import/import_service.py` | one process, `--mode browse` (next to the experience: list + copy only, never processes) or `--mode process` (maintenance: processes staged jobs). One status file, one command queue |
| Runtime | `MediaImportScreen.h` (parser + D-pad model), `MediaImportScreenView.cpp`, `RemovableWatch.h` (passive detection), `MaintenanceApp` (maintenance shell), Settings row | presentation only: no state of its own beyond the cursor |
| Supervision | `tools/supervisor/ecopunk_supervisor.sh` | exit 75 = maintenance, then always restart |

The upload portal (`tools/media-portal`, Wi-Fi/LAN) is a separate, older path; it is the natural next adapter for this core but was not refactored onto it.

## Rules the code enforces (all tested)

- The drive is only ever read: opened `O_RDONLY|O_NOFOLLOW`, no symlinks, no `..`, no dot-folders, no crossing mounts, depth 3, 400 entries; originals byte-identical afterwards.
- Linux mounts are considered only under removable roots (`/run/media/$USER`, `/media/$USER`, `/media`), only real block devices with allowed file systems; auto-mount goes through `udisksctl mount --options ro,nosuid,nodev,noexec`, no sudo.
- Copy is streamed in 1 MiB chunks (no whole-file RAM), hashed while reading, `fsync`ed, then the staged file is re-hashed. SAFE TO REMOVE appears only after every copy in the batch finished and all source handles are closed.
- Unplug mid-copy fails that clip cleanly ("The drive was removed during the copy."), removes only its partial file, keeps clips already staged, and the UI recovers.
- Cancel kills worker subprocess groups and waits for them, then deletes only job-owned files (`.owned` marker required). A clip inside its publish step finishes instead of being cut off; **cancel never deletes published files**.
- Exact duplicates (same source SHA-256 as an installed clip) are skipped with a message; name clashes get `_2`, `_3`. Publication is the ingest tool's order (profile, activity, media file last), so a clip never appears in the catalog without its sidecars; the runtime is stopped while this runs.
- Recovery on start: interrupted copies become Failed (partial removed); interrupted processing becomes AwaitingResume with its staged copy; unreadable job folders are reported, never deleted.
- Disk preflight: free space is checked before copying and again before each clip is processed (about 3x the clip + 512 MB).
- A clip is never rejected for how it looks. Only technical failures fail a job.

## Run / test

```sh
python3 -I -m unittest discover -s tools/media-import -p 'test_*.py'          # 24 tests, ~50 s (real ffmpeg + calibration)
make -C sketches/experience_runtime/test -f Makefile.tests media-import settings-page
tools/supervisor/test_supervisor.sh
# in the real runtime, real keys, simulated drive:
cd sketches/experience_runtime/bin/experience_runtime.app/Contents/MacOS
EXPERIENCE_RUNTIME_SETTINGS_PAGE_HARNESS=import ./experience_runtime
# production shape:
tools/supervisor/ecopunk_supervisor.sh /path/to/experience_runtime
```

Dev switches: `EXPERIENCE_RUNTIME_IMPORT_ROOT` (folders as drives), `EXPERIENCE_RUNTIME_IMPORT_STATE_DIR` (default `~/.ecopunk-media-import`), `EXPERIENCE_RUNTIME_IMPORT_PIPELINE=trial` (private library instead of `assets/shared`), `EXPERIENCE_RUNTIME_IMPORT_SCRIPT`, `EXPERIENCE_RUNTIME_MAINTENANCE_CAPTURE=<prefix>` (maintenance shell saves two screenshots). Unsupervised runs cannot process: Process explains that it needs the supervisor, because heavy work must not run beside the scenes.

## Facts established in Phase 0

- Canonical root `assets/shared/media/` and path-derived media ids are unchanged (DEC-011); `VideoPlaybackService` still owns selection (DEC-013); Temporal history only follows its selection (DEC-014). Nothing in the scene/HUD contracts was touched. The HUD keeps its 19 regions: the passive notice lives in the existing Settings row only.
- The catalog and Blob profile file are read once at startup and there is no refresh API, so the install path is a **supervised restart**, not in-place refresh (adding a public refresh would need Tier C review).
- Scenes are set up once and `SceneManager::shutdown()` is terminal, so "release the scenes" is done by process exit into the maintenance shell (about 51 MB RSS vs about 125 MB for the experience on the dev Mac), not in-process.
- Sidecars: `assets/shared/clip-activity/clip-activity.json` (producer `tools/clip-activity/generate-clip-activity.py`, ingest writes it) and `assets/shared/blob/blob-detection-profiles.json` schema 2 (per-clip auto calibration, production detector via `sketches/blob-calibration-runner`). Evidence: `docs/blob-media-ingest-runbook.md`, `docs/reviews/blob-auto-calibration-ingest-report.md`.
- Normalization rules are the existing documented spec in the ingest tool (same as `tools/convert_media.sh`); nothing new was hardcoded.

## Not proven / known gaps

- **Rock Pi 4B: nothing measured.** No USB 2/3 throughput, thermals, RAM peak, hardware video encode (generic FFmpeg is assumed software), calibration wall-clock, passive detection on Linux, udisks2 mounting, or systemd supervision. Repository access only; deploying is not allowed from here.
- **No physical drive was used.** Real hot-plug, FAT/exFAT/NTFS behaviour, SD readers and surprise removal are covered by simulation (folders disappearing, fixtures for mountinfo / lsblk) only.
- Passive detection is a 2 s poll of a few directories on its own thread, not udev events.
- The in-app maintenance path was run on the Mac through the supervisor with real ingest into a temp assets tree; the real `assets/shared` was not used, and the restarted experience was not checked to *play* the new clips.
- Upload Media (the older web path) still stops the show without a confirm.
- No ETA is shown (not empirically reliable). Delete / rename / reprocess are not built and not shown.
- Hotspot / LAN adapters are not implemented (by decision).
