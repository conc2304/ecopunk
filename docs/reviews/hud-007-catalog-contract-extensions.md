# HUD-007 — Additive contract extensions for the visual catalog

**Status:** IMPLEMENTED. Architecture disposition "APPROVED — additive contract extensions and
implementation authorized", relayed by the project owner on 2026-11-28 (PreviousMode was directed
separately the same day). Domain-manager review is still outstanding.

All changes are additive. No existing field, enum value, command or behaviour changed.
`docs/shared-project-docs/Scene-HUD-Contract-v1.md` was not edited.

## Scene contract (`shared/src/scene/SceneContract.h`)

| Addition | Meaning |
|---|---|
| `SceneCommand::PreviousMode` (appended) | Step back one mode, wrapping; same preconditions as `NextMode` |
| `SceneModeDescriptor{modeId, displayName, available}` | One listed mode; `modeId` equals `SceneModeStatus::modeId` while current |
| `IEcopunkScene::modeCatalog() const` | Modes in `NextMode` order; default empty |
| `IEcopunkScene::selectMode(modeId)` | Activate exactly that mode; current mode = success, no change; default `false` |

`IEcopunkScene::selectMedia(mediaId)` (default `false`) is the direct counterpart of Next/PreviousMedia;
each scene passes it to Shared Video.

## SceneManager (runtime-internal)

| Addition | Meaning |
|---|---|
| `sceneCatalog()` | Registry order: `sceneId`, `displayName`, `index`, `selectable`, `active` |
| `requestSceneById(id)` | The ordinary transition, straight to that entry; accepted only while Idle |
| `activeModeCatalog()`, `dispatchSceneMode(id)`, `dispatchSceneMedia(id)` | Same Idle / FadingIn gating as `dispatchSceneCommand` |
| `RequestResult::RejectedUnknownScene`, `RejectedAlreadyActive` | New rejection results |

## Shared Video (`VideoPlaybackService`)

| Addition | Meaning |
|---|---|
| `catalogItems()` | Playlist order: `mediaId`, `title`, `relativePath`, `selectable`, `active` |
| `select(mediaId)` | One activation, no history traversal; inserted into the history Previous/Next walk (nothing discarded), reported as `ManualNext`; resume rules unchanged. Active item = no-op. Unknown or disabled = rejected. Load failure = previous item reloaded, history unchanged, `false` returned |

`VideoPlaybackStatus` and `MediaSelectionOrigin` are unchanged.

## Scene-owned operations added behind the adapters

`LensDirector::previous`, `SeismographEngine::previousMode`, `AtlasEngine::previousComposition`,
`FTModeController::previousMode/selectMode`, `TFComposition::forcePreviousPattern/getPatternTypeAt`,
`BlueprintSceneCore::requestPreviousMode/requestGrammar`, `crt::Selection::modeAt`.

## Busy rules (unchanged scene ownership)

- Temporal refuses a mode step or selection while a pattern transition plays.
- Blueprint refuses them during `DISSOLVE`.
- Every scene command is refused while SceneManager is fading out, loading or failed.

## Not introduced

No thumbnail field in any public contract: the runtime derives an image path from the stable IDs.
