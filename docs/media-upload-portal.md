# Media upload portal (Phase 1 + Phase 2 processing)

**Audience:** whoever operates or extends the installation's Admin / Media Management screen.
**Status:** Phase 1 vertical slice, desktop-verified only. **Not run on a Rock Pi 4B.** Uploads are checked, then (Phase 2) processed by `tools/ingest/ingest_media.py`. By default that goes into a private trial library, so nothing becomes playable unless publishing is switched on.

## What an operator does

1. Open Settings (MENU button, or F1 / `,`), go to the **MEDIA** tab (Right arrow), choose **Upload Media**.
2. The upload screen shows a QR code and the same address as text. A phone or computer on the same network opens it, picks a video, and watches the same status the screen shows.
3. **Exit** (OK or Back). Idle or finished: it closes and the experience resumes. While a video is uploading or processing, a dialog offers **KEEP PROCESSING** (default) or **CANCEL & DISCARD**.

The portal runs only while this screen is open. Nothing listens otherwise.

## Pieces

| Part | Where | Role |
|---|---|---|
| Portal service | `tools/media-portal/portal_server.py` | Separate Python-stdlib process: HTTP listener, streamed upload, one job, processor registry, cancel, close, recovery. Writes the job record. |
| Web page | `tools/media-portal/portal_page.html` | Vanilla HTML/JS, mobile first. Polls `/api/status` every 1.5 s. |
| QR | `tools/media-portal/qr.py` | Own encoder (no library was available). Decoded correctly by Apple's CoreImage decoder, also from a screenshot of the app. |
| Runtime controller | `sketches/experience_runtime/src/MediaPortalSession.h` | Spawns/reaps the process, reads the job record, writes commands. OF-free. |
| Screen | `MediaUploadScreen.h` (input model), `MediaUploadScreenView.cpp` (drawing) | Exit rules and the confirm dialog. |
| Entry | `ExperienceSettingsPage.h` | MEDIA tab, `Upload Media` row. |

**One record.** `<state-dir>/status.json` is the only job record. The web page and the runtime screen both read it, so they cannot disagree.

**Control channel.** The runtime writes `<state-dir>/command` (`close`, `cancel`, `cancel_close`); the portal polls it. No web shell, no arbitrary commands.

## Rules the code enforces (all tested)

- LAN listener on a configurable port (default 8765); never loopback-only. QR/link are published only after the server answered a health check.
- Every endpoint needs the session token (QR URL secret). POSTs need it as a custom header and reject foreign `Origin`; no CORS.
- File names are never paths: stored as `source<ext>` inside a job directory; allowed extensions only; size checked before writing against `min(--max-bytes, (free - 512 MB) / 3)`.
- One job at a time. Upload bytes are real (server-side count); processing shows "step N of M", never a made-up percentage.
- Cancel terminates the worker subprocess and waits for it, then deletes only that job's `staging/job-*` directory. `staged/` and anything outside the state dir are never touched.
- Close refuses while work is in progress unless it is a cancel-and-close. After close the page can read the "Closed" state before the listener stops.
- The portal exits if its parent dies (`--exit-with-parent`), if killed (SIGTERM), or after a close. Lock file removed; stale locks and orphan `staging/job-*` from a crash are cleaned on the next start.
- Python 3 standard library only. Idle service RSS on the dev Mac: about 16 MB (Rock Pi number not measured).

## Run / test

```sh
python3 -I -m unittest discover -s tools/media-portal -p 'test_*.py'       # 25 tests, ~30 s
make -C sketches/experience_runtime/test -f Makefile.tests settings-page media-portal
# in the real runtime: Settings > MEDIA > Upload Media through the real keys, a real HTTP upload, then Exit
cd sketches/experience_runtime/bin/experience_runtime.app/Contents/MacOS
EXPERIENCE_RUNTIME_SETTINGS_PAGE_HARNESS=upload ./experience_runtime
```

Dev switches: `EXPERIENCE_RUNTIME_OPEN_UPLOAD_SCREEN=1` (open the screen at startup), `EXPERIENCE_RUNTIME_PORTAL_STATE_DIR`, `EXPERIENCE_RUNTIME_PORTAL_PORT`, `EXPERIENCE_RUNTIME_PORTAL_HOST_IP`, `EXPERIENCE_RUNTIME_PORTAL_SCRIPT`. Default state dir: `~/.ecopunk-media-portal`.

## Phase 2: processing modes (`--pipeline`, env `EXPERIENCE_RUNTIME_PORTAL_PIPELINE`)

| Mode | What runs | Ends in | Touches assets/shared |
|---|---|---|---|
| `off` | probe only | Staged | no |
| `trial` (runtime default) | probe + the full ingest tool (normalize, activity sidecar, Blob calibration, package check, publish) into `<state>/library` | Processed | no |
| `publish` | same, into `assets/local` (device-local; see `docs/device-local-assets.md`) | Installed ("restart to play") | no |

The ingest tool runs as one cancellable subprocess (own process group; cancel kills and waits). It reports steps with `--machine` (`@@STAGE`/`@@RESULT` lines), shown as Preparing / Calibrating / Installing with "step N of M". The raw upload is deleted after success. A clip name that already exists is refused (409) before any work. Tests use `INGEST_CACHE_DIR` / `INGEST_ASSETS_DIR` so they never write into the repo.

## Maintenance phase and supervised restart

Scenes are set up once and `SceneManager::shutdown()` is terminal, so releasing scenes and decoders **inside** the running process would mean changing a frozen contract. Instead the maintenance phase is process-level: the OS takes everything back when the experience exits.

```text
ecopunk_supervisor.sh  (tools/supervisor/)
  runs the binary with EXPERIENCE_RUNTIME_SUPERVISED=1
    exit 0   operator quit            -> supervisor stops (0)
    exit 75  "enter maintenance"      -> runs the SAME binary with EXPERIENCE_RUNTIME_MAINTENANCE=1
                                         (MaintenanceApp: no ExperienceRuntime, scenes, decoders or shaders;
                                          only the portal + upload screen, --pipeline publish)
                                         then ALWAYS starts the experience again, whatever the exit code
    crash    restart with backoff (1..30 s); more than 5 crashes in 600 s -> stop (1)
    SIGTERM  forwarded to the child; supervisor exits 0
```

- Settings > MEDIA > Upload Media under the supervisor **stops the experience** (exit 75) instead of opening the in-process portal. Unsupervised runs (development) keep the in-process portal with `trial` processing.
- The maintenance shell publishes into `assets/shared` (override with `EXPERIENCE_RUNTIME_PORTAL_PIPELINE`). It exits when the operator leaves (confirm dialog while busy) or when the portal closes itself cleanly (for example a close from the phone page); a crashed portal stays on screen as an Error. The restarted experience reads the catalog and Blob profiles fresh.
- Run: `tools/supervisor/ecopunk_supervisor.sh /path/to/experience_runtime`. Test: `tools/supervisor/test_supervisor.sh`.
- Boot-time service (template only; installing it is a human step):
  ```ini
  [Service]
  ExecStart=/path/to/repo/tools/supervisor/ecopunk_supervisor.sh /path/to/experience_runtime
  Restart=on-failure
  ```
- Dev Mac numbers: experience RSS about 125 MB, maintenance shell about 51 MB (no Rock Pi measurement).

## Known gaps

- **Not proven on the Rock Pi 4B**: phone on the real network, mDNS, memory, thermals, VPU, systemd. The Mac LAN address was detected and the link and QR were checked on the Mac only; **no phone was used**.
- **`publish` was exercised only into a temp assets tree**, never the real `assets/shared`, and the restarted experience was not checked to actually play the new clip.
- **Maintenance/supervisor not run on the Rock Pi** (no systemd unit installed, no memory/thermal numbers). Calibration needs the replay runner and coverage tool built on the device. Choosing Upload Media stops the show immediately (no extra confirm yet); the experience is dark for the whole maintenance session.
- The supervisor test uses a fake binary; the real binary was driven through the whole chain once on the Mac with temp assets.
- Only the **keyboard/D-pad** reaches the screen; there is no pointer or touch handling.
- Disk-space cap uses free space on the state dir's volume, not on `assets/shared/media`.
- `EXPERIENCE_RUNTIME_SETTINGS_PAGE_HARNESS=1` (the older default scenario) reports 5 failures that look stale (it predates the Mode rows and the tabs); not caused by the MEDIA tab as far as can be told, not proven against a baseline.

## Phase 2 suggestion

Register `video-normalize`, `activity-sidecar` and `blob-calibrate` (reusing `tools/ingest/ingest_media.py`) behind the same registry and job record, add a maintenance phase that releases scenes first, then atomic publish and a supervised restart; measure on the Rock Pi.
