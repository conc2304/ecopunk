# Catalog thumbnails (HUD-007)

**Audience:** whoever adds footage, scenes or modes, or prepares a deployment.

The HUD catalog (Enter on the Scene, Mode or Media selector) shows `assets/shared/thumbnails/<key>.png`
and a "NO IMAGE" placeholder when there is none. Images are made on the development machine and shipped
with the repository tree. The Pi only loads them.

```bash
python3 tools/thumbnails/thumbnails.py generate           # missing and stale only
python3 tools/thumbnails/thumbnails.py verify             # preflight report (also run by scripts/deploy.sh)
python3 tools/thumbnails/thumbnails.py inventory          # after adding scenes or modes
python3 tools/thumbnails/thumbnails.py generate --force --only scene:optical-lens
python3 tools/thumbnails/test_thumbnails.py               # tool tests (ffmpeg)
```

| Image | Source | Made by |
|---|---|---|
| `media/<mediaId>.png` | A frame at 30 % of the clip | FFmpeg (also automatic after `tools/ingest` publishes a clip) |
| `scenes/<sceneId>.png` | The scene's own output, default mode, no HUD | The `sketches/scene-capture` host on macOS (built on demand) |
| `modes/<sceneId>/<modeId>.png` | The same, after direct selection of that mode | As above |

Spec: 320×180 PNG. Titles are drawn by the HUD, never baked in. Scene and mode captures all play
`Neon_Drip.mp4` (`CAPTURE_MEDIA` in `thumbnails.py`; changing it marks them stale), wait 6 s, and seed `ofRandom`; scenes with their own random sources still differ between runs.

**Hand-made images.** Put them in `thumbnails/curated/<same path>.png`; they win and are never overwritten.
An output image edited in place is also kept (reported as `manual`).

**Choosing a media frame.** `thumbnails/overrides.json`:
`{"media": {"Snail.mp4": {"timeSeconds": 12.5}}}`

**What counts as stale.** Media: the file's content, the capture time or the spec changed. Scenes and
modes: the identity, title or capture recipe changed. A change to a scene's *visuals* is not detected:
regenerate it with `--force --only scene:<id>` (and `mode:<id>`).

**New scenes or modes** are read from the application's own registry: `generate` does this by itself when
the source code has changed (`inventory` forces it).

**Scene capture host.** Scenes and modes are captured by `sketches/scene-capture`, a small app that links only
the production scene classes (the same `IEcopunkScene` objects the runtime registers) and none of the runtime, HUD,
`SceneManager` or settings pages. The whole application is never built for thumbnails. Videos use ffmpeg and need no
host at all. The host is built only when it is out of date: `generate` skips `make` entirely when the binary is newer
than every file the compiler recorded for it, and re-reads the scene list only when the contents of those files
changed (edits to the HUD or to scenes the host does not link do nothing). The first build compiles everything
(about 6 minutes); later ones recompile only what changed.

Adding a scene: construct it in `sketches/scene-capture/src/SceneRoster.cpp` (same order as `ExperienceRuntime`;
`verify` reports any difference), then run `python3 sketches/scene-capture/sync-sources.py`, which links the sources
it needs. Never run the host while it is being rebuilt.

**Deployment.** `scripts/deploy.sh` runs `generate --missing-only` before copying files, so a new scene,
mode or video ships with its image. Existing images are not touched. Anything that needs the host opens a window on
the Mac (and, when it is out of date, builds it first). Failures warn and never block the deploy. `--dry-run` only
reports; `--skip-thumbnails` skips generation. Generated files are left uncommitted.

Clips uploaded on the Pi get their image on the Pi (`generate --media-only`, ffmpeg only) into
`assets/local/thumbnails`, a tree the deploy never touches; see `docs/device-local-assets.md`.
