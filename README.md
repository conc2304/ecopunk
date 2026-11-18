# EcopunkVideoCollage

Multi-sketch openFrameworks monorepo. macOS dev, **Raspberry Pi 3B**
deployment target.

```text
shared/src/             # code shared by every sketch (GridSystem, AnnotationRenderer,
                         # Settings.h color tokens), pulled in via PROJECT_EXTERNAL_SOURCE_PATHS
sketches/
  blueprint_emergence/   # first sketch — generative archival/specimen animation system
                         # see docs/blueprint_emergence_engineering_plan.md
```

Each sketch under `sketches/<name>/` is generated with OF's `projectGenerator`
CLI (`projectGenerator -o <of_root> -s ../../shared/src sketches/<name>`) so
relative paths to the OF root and to `shared/src` are computed correctly.

## Video effects / shaders

There is one canonical video-effect service — `shared/src/video-effects/`,
with its assets in `shared/assets/video-effects/`. **Before writing any
shader-effect code, read [`shared/src/video-effects/README.md`](shared/src/video-effects/README.md)**
(or, for coding agents, [`CLAUDE.md`](CLAUDE.md)) — most sketches used to
each hand-roll their own copy of the same effects, and that duplication is
exactly what this service replaced.

## Build

```bash
cd sketches/blueprint_emergence
make Release -j4
make RunRelease
```

Or open `sketches/blueprint_emergence/blueprint_emergence.xcodeproj` in Xcode.

## Media

Drop source footage here, per sketch:

```text
sketches/blueprint_emergence/bin/data/media/
```

Format (see `docs/blueprint_emergence_engineering_plan.md` §05):

| Property | Requirement |
|---|---|
| Container | MP4 (`.mp4`) |
| Codec | H.264, Baseline or Main profile |
| Resolution | 720p max; 540p preferred for multi-video |
| Frame rate | 24 or 30fps source |
| Duration | Minimum 30s |
| Audio | Stripped or muted |
| Color space | sRGB, no HDR/Log |

Files dropped in `media/` are gitignored (the folder itself is tracked via
`.gitkeep`, the contents are not) — no size limit worries from committing
footage by accident. Not consumed by the app yet: `VideoSampler` (engineering
Phase 3) is what actually reads this folder; until then it's just a chosen,
documented drop point.

### Adding a video to the installation (shared media)

The installation's videos live in `assets/shared/media/` (one canonical root; scenes never keep their own
copies). **Do not hand-copy files there or hand-tune Blob presets.** One command normalizes the clip,
measures its motion, auto-calibrates its Blob detector preset and publishes everything atomically:

```sh
python3 tools/ingest/ingest_media.py clip.mov --stage-dir ~/blob-trial --preview   # try it; runtime untouched
python3 tools/ingest/ingest_media.py clip.mov                                       # publish, then restart the runtime
```

Full procedure, deploy-order warning and troubleshooting: [`docs/blob-media-ingest-runbook.md`](docs/blob-media-ingest-runbook.md).

## Deploy target

Raspberry Pi 3B (quad-core Cortex-A53, 1GB RAM, VideoCore IV GPU) — notably
weaker than the Rock Pi 4B/RK3399 target used by the sibling `FireplaceWaterfall`
app. Confirmed scope: 1-2 simultaneous video layers, so plain
`ofVideoPlayer` (GStreamer-backed on Linux) should be sufficient without
needing OMX/MMAL hardware-decode plumbing. Revisit this if the layer count
grows — the Pi 3B's GPU does not have headroom for naive multi-stream
software decode.
