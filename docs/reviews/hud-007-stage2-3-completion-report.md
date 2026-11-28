# HUD-007 Stages 2 and 3 — Visual catalog and thumbnails (2026-11-28)

## 1. Summary and disposition

**Functionally complete on the macOS desktop; ready for domain review.** Enter on the Scene, Mode or
Media selector opens a thumbnail catalog over the media viewport. Every listed tile comes from its
runtime owner and is selected directly by stable ID. Thumbnails are generated offline: 143 of 143.
`SceneCommand::PreviousMode` is also implemented. Not done: a physical keyboard pass and any ROCK Pi
run. No ROCK Pi performance claim is made.

**Owner follow-up, same day (supersedes older statements below):**

- A media tile takes the Previous/Next path (SceneManager, scene `selectMedia`, Shared Video) and
  discards no history. Autoplay pause while the catalog is open: confirmed.
- Scene and mode thumbnails recaptured with `Neon_Drip.mp4` (115 generated, 0 failed); the thumbnail
  folder was committed on its own as `b57ec04`. Signal Blueprint's scene and `ghost_layers` images are dim.
- After the media change: Release, runtime suites, Shared Video (activation 54/54) and catalog harness
  614/614 passed.
- The catalog backdrop now uses the theme's panel colour: Release built and the three skins viewed;
  minimal themes not viewed, HUD unit tests not rerun. Evidence screenshots predate this change.

## 2. Provenance

Branch `blueprint-emergence-updates`, HEAD `f67b253`. All HUD-007 work is uncommitted; no Git state
was changed. `docs/reviews/adaptive-runtime-phase2-evidence/` belongs to other work and was left alone.

## 3. Contract extensions

Details: [catalog contract extensions](hud-007-catalog-contract-extensions.md),
[PreviousMode](hud-007-previous-mode-contract-change-proposal.md). All additive:
`SceneCommand::PreviousMode`, `SceneModeDescriptor`, `IEcopunkScene::modeCatalog()` and
`selectMode()`. `Scene-HUD-Contract-v1.md` was not edited.

## 4. Catalog APIs

| Category | List | Direct selection | Current item |
|---|---|---|---|
| Scene | `SceneManager::sceneCatalog()` | `requestSceneById()` (ordinary transition) | active registry entry |
| Mode | `SceneManager::activeModeCatalog()` | `dispatchSceneMode()` | published `SceneModeStatus::modeId` |
| Media | `VideoPlaybackService::catalogItems()` | `select()` (one activation, no history walk) | active item |

All specialized media consumers follow Shared Video, so no per-scene media adapter was needed.

## 5. Direct-selection coverage

Every scene was selected from the catalog, and every other mode of each scene was selected from it.

| Scene | Modes | Scene | Modes |
|---|---|---|---|
| Specimen Track | 4 | Contours | 4 |
| Temporal Fields | 9 | Shred Reconstruction | 13 |
| Signal Blueprint | 6 | Mosaic Assembly | 14 |
| Drift Trace | 4 | Optical Lens | 7 |
| Field Survey | 7 | Seismograph | 5 |
| Phosphor | 4 | Novelty Atlas | 6 |
| FX Gallery | 18 | Raw Video | 0 (empty catalog) |

101 modes in total, all reported available. Temporal Fields refuses selection during a pattern
transition and Signal Blueprint during `DISSOLVE` (existing guards).

## 6. Interaction

- Arrows move the highlight (Left/Right wrap, Up/Down stop at the edges); Enter selects; Escape
  closes; focus stays on the originating selector. Browsing selects nothing.
- Tiles show highlighted, `ACTIVE`, `UNAVAILABLE` and `SWITCHING`. The catalog closes only when the
  owner reports the requested item as current; a refusal shows `SELECTION REJECTED`, and six seconds
  without confirmation shows `NOT CONFIRMED`.
- While open it takes every key. Settings keeps precedence and closes it; hiding the HUD, a scene
  change under the mode catalog, or an emptied list also close it.
- One reusable model and overlay: `HudCatalogModel.h`, `HudCatalogOverlay.h`. HUD geometry, skins and
  the scene FBO are unchanged.

**Choices made beyond the brief, for review:** autoplay (scene, mode, media) pauses while the catalog
is open; it closes after 60 s without input; a media selection discards no history (see the follow-up above); a media file that fails to load
restores the previous item.

## 7. Thumbnail architecture

[`tools/thumbnails`](../../tools/thumbnails/README.md). Media: FFmpeg frame at 30 %, with per-clip
override. Scenes and modes: the real runtime on the Mac, direct selection, `SceneFBO` readback (no HUD),
320×180 PNG. Keys come from stable IDs. `manifest.json` records source, fingerprint, spec version,
output hash and status. Curated and hand-edited images are preserved. The runtime loads at most two
images per frame, keeps at most 64 textures and never generates.

## 8. Inventory

| Category | Items | Current | Failed |
|---|---|---|---|
| Scene | 14 | 14 | 0 |
| Mode | 101 | 101 | 0 |
| Media | 28 | 28 | 0 |

`assets/shared/thumbnails/`, 8.8 MB, untracked (whether to commit it is the owner's call). Full
generation took 879 s. Only a sample of the images was opened by eye. The Blob `no_background` image is
almost blank: that mode draws only tracked regions and few appear on the capture clip. A curated image
would fix it.

## 9. Ingestion and deployment

- `tools/ingest/ingest_media.py` makes the thumbnail after a real publish; failure is a warning. The
  upload and import tools call that script. **Not exercised with a real publish.**
- `scripts/deploy.sh` runs `thumbnails.py verify` (warnings only, nothing generated). Syntax checked and
  the preflight run on its own; `deploy.sh` itself was not run.
- New scenes and modes are picked up by `thumbnails.py inventory`; `verify` only hints that it may be
  needed (by file times).

## 10. Tests and Release (final source)

| Check | Result |
|---|---|
| ExperienceRuntime `make Release` | exit 0 |
| Runtime suites (`test/Makefile.tests test`) | exit 0; focus and catalog 186/186 |
| HUD presentation / orbit / real frame / viewport | 1435, 57, 326, 357 — all passed |
| HUD segbar, shell, layout, orbit config, orbit predominant, icons | 144, 39, 70, 118, 33, 29 — all passed |
| HUD typography / vitals | 14/14, 350/350 |
| Shared Video: catalog, policy, resume, advance, activation, startup | 42, 116, 83, 25, 47, 93 — all passed |
| Thumbnail tool | 9/9 |
| Media import | 24 run, OK, 6 skipped |
| Selector desktop harness | **167/167** |
| Catalog desktop harness | **614/614** (run before a one-line tile opacity fix; screenshots rerun after it) |
| InputRouter | no test target exists |

Fixed along the way:

- **Existing crash in Signal Blueprint.** Two paths destroyed the decorative widget but kept its
  hex-grid and status-light pointers; the next fragment wrote through them. The first catalog run
  crashed on a grammar switch; Next Mode could reach it too. Fixed in `BEComposition.cpp`.
- Stale vitals expectations (six newer scenes) and the typography Makefile rule.
- Focus frame strengthened for the day skins; the active tile is no longer drawn greyed.

## 11. Screenshots

In [hud-007-catalog-evidence](hud-007-catalog-evidence/):
[scenes, day skin](hud-007-catalog-evidence/scene-catalog-day-skin.png),
[media](hud-007-catalog-evidence/media-catalog-moss-skin.png),
[modes, Abyssal](hud-007-catalog-evidence/mode-catalog-abyssal-skin.png),
[18 modes](hud-007-catalog-evidence/mode-catalog-fx-gallery-18-modes.png),
[no skin](hud-007-catalog-evidence/scene-catalog-skinless.png),
[placeholders](hud-007-catalog-evidence/scene-catalog-placeholders.png). The day-skin image predates the
tile opacity fix.

## 12. Memory and load

At the 64-texture cap the cache estimate is 14.7 MB (counted as 4 bytes per pixel). Reopening a catalog
caused no new loads. Mean frame time was 33.33 ms both closed and open: the desktop run was frame-capped,
so this shows only that neither exceeded the cap.

## 13. Remaining limitations

- Keys were injected through `ExperienceRuntime::keyPressed`; the OS keyboard path is untested.
- Rejected and unavailable states are covered by model and owner tests; no screenshot shows them.
- Scene and mode captures are not fully repeatable, and visual code changes do not mark them stale
  (use `--force`).
- Catalog text uses the bitmap font, not the typography preset; long titles are truncated with `..`.
- Signal Blueprint mode titles are its IDs (`ghost_layers`), as the selector already shows.
- Media tiles show readable names; the selector shows file names.
- Standalone sketches sharing the changed sources were not built separately.
- ROCK Pi: not run.

## Files

- Inspected: SceneManager and switch controller, scene contract, all production scenes and their mode
  engines, Shared Video, HUD renderer and widgets, ingest, import and deploy scripts.
- New: `HudCatalogModel.h`, `HudCatalogOverlay.h`, `tools/thumbnails/`,
  `test/hud_catalog_desktop/`, `assets/shared/thumbnails/`, this report, the contract document and
  evidence folder (plus the Phase 1 files listed in earlier reports).
- Changed: scene contract; SceneManager, switch controller, ExperienceRuntime, HUD bridge and the 13
  mode scenes with their engines; Shared Video service; `BEComposition.cpp`; tests; ingest and deploy
  scripts; ingest runbook. `git status` lists them.

## Session close

```text
WORK ITEM: HUD-007 Stages 2 and 3 (not in the Work Registry)
PREVIOUS STATUS: not registered
NEW STATUS: not claimed

WHAT CHANGED: PreviousMode; direct scene/mode/media selection; visual catalog; thumbnail pipeline
WHAT WAS PROVEN: Release, listed suites, 167/167 and 614/614 desktop harness checks, 143 thumbnails
WHAT WAS NOT PROVEN: physical keyboard; real ingest and deploy runs; Pi

NEW EVIDENCE: this report and hud-007-catalog-evidence/
NEW RISKS: 8.8 MB generated assets; thumbnail staleness on visual changes
NEW BLOCKERS: none

NEXT ACTION: physical keyboard pass
NEXT GATE: domain review; Architecture ratification of the contract additions

REGISTRY UPDATE REQUIRED: YES
ROADMAP UPDATE REQUIRED: NO
DECISION LOG UPDATE REQUIRED: YES
ARCHITECTURE HANDOFF REQUIRED: YES
```
