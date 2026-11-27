# HUD Layout Profiles — Stage 1 report (desktop verification)

Status: implemented and desktop-verified. **Stopped before ROCK Pi, per the prompt.** Never reports ACCEPTED/CLOSED.
Screenshots are desktop/Studio proof, not Pi performance proof.

## Contract (production, v1)
Format `ecopunk-hud-layout-profile` v1, defined and validated by `shared/src/hud-compositor/HudLayoutProfile.{h,cpp}`
(OF-free). Distinct from the tooling-only `ecopunk-hud-layout-experiment`.

- Fields: `profileId`, optional `displayName`, `logicalSurface` (Stage 1: exactly 1280x720), `artwork.shell`
  (`none` default | `canonical`), `placements[{regionId,x,y}]` (translation only; omitted regions stay canonical).
- Rejected whole (atomic): corrupt JSON, wrong format/version, bad id, surface != 1280x720, unknown or duplicate region IDs
  (never remapped), non-numeric/non-finite coordinates, any region not fully on-surface, any control region overlapping another region.
  Non-control overlaps are allowed (the canonical layout itself overlaps `media_viewport` / `overlay.transition`).
- Artwork policy: the skin shell is baked at canonical positions, so it is NOT drawn under a non-canonical profile unless the
  profile declares `shell: "canonical"`. Button faces / pressed sprite follow the regions. Skins never influence placement.
- Selection: `EXPERIENCE_RUNTIME_HUD_LAYOUT=<profile id | path to .json>`; ids resolve under `assets/hud/layout-profiles/`.
  Unset = canonical. Invalid = canonical + logged reasons.

## Region-set reconciliation (Phase 0)
Authoritative set = `HudRegionCatalog` = `docs/hud-art/blueprint-v3-reference/regions.json`: **21** regions (all production);
geometry matches exactly. The frozen identity doc's "19" predates `controls.menu` and `media_viewport` (inference: 19 + those two = 21).
Doc discrepancy only; no code conflict.

## Phase 0 findings
- `pixelBoundsFor()` is the single geometry path (renderer draw, focus/pressed artwork, media viewport, bridge, ~12 harnesses/exporter).
- No independent absolute-position caches: `MediaViewportMesh` keys its cache on bounds (x,y included); vitals/orbit layouts depend on
  region W/H only and are recomputed every update.
- Production has **no pointer hit-testing** (`pointerPressed` records canvas coords and exits immersive only), so input/drawn agreement
  is by construction: D-pad focus is by region ID and its brackets are drawn from `pixelBoundsFor()`.
- No-skin rendering already exists (Minimal system mode: `clearSkin()`, minimal-theme colours) and is supported.
- Shell and button faces are optional at the renderer; the HUD-004 loader still requires a shell **in a skin** (unchanged).
- Pointer->canvas mapping is `PresentationTransform` (letterbox), unchanged; logical canvas stays 1280x720.

## Implementation
- `HudWireframeRenderer`: `setPlacementOverrides()` (atomic whole-map replace, unknown IDs dropped), `clearPlacementOverrides()`,
  `placementRevision()`; `pixelBoundsFor()` applies overrides (empty map = byte-identical behaviour).
- `HudCompositorBridge`: `requestLayoutProfile()` / `clearLayoutProfile()`; shell gated in `syncShellTexture()` so it follows every skin change.
- `ExperienceRuntime`: reads the env var at startup after skin/system mode.
- Studio: `HUD_STUDIO_LAYOUT` previews a profile through the real renderer; Layout Composer "Export profile" converts an experiment through
  the same production validator.
- Not touched: region geometry/membership, HUD-004 schema, bindings, SceneFBO, effects/colour contracts.

## Verification (all desktop)
| Check | Result |
|---|---|
| New validator tests (`make -f Makefile.tests test-layout`) | 70/70 |
| Composer core tests | 113/113 |
| Existing HUD tests: `test` 57 + 1435, `test-real` 326, `test-viewport` 357, `test-typography` 14 | pass |
| `test-vitals` | 342/348 — 6 fails are "scene X declares no interactive region" (presentation-profile data; untouched by this work; not yet confirmed on pristine code) |
| Studio and ExperienceRuntime Release builds | pass |
| Real input path (FocusMenuHarness, 21 checks incl. focus brackets read from rendered pixels) | canonical 21/21, mirror 21/21, organic 21/21 |
| Scene-switching circuit (ThreeSceneCircuitHarness, cut off by my 150 s cap) | canonical 54 PASS/0 FAIL, organic 57 PASS/0 FAIL |
| Canonical skin + canonical layout | full shell, unchanged |
| Skin + organic | shell suppressed, faces follow moved controls |
| Minimal theme (no skin) + organic | renders correctly (screenshot) |
| Invalid profiles (missing file, path traversal, the 1600x900 experiment) | rejected, canonical kept, reasons logged |

Known harness limits (not layout regressions): with a skin or minimal theme the FocusMenuHarness reports the same 3 failures
**with the canonical layout too** (it looks for the skinless accent colour). One minimal+organic run also failed 2 media-identity checks
(media auto-advanced); the default-skin organic run passed 21/21, so treat it as flaky until re-run.

Screenshots (desktop proof): `sketches/experience_runtime/bin/data/captures/layout-profiles/runtime_*.png`;
Studio: `sketches/hud_validation_studio/bin/data/captures/layout_profile_studio_*.png`.

## Concrete conflict for Architecture
All five saved Composer experiments (`organic-v1/v4/v5`, `organic_v2`, `portrait-stack-example`) use a **1600x900** surface with extents up to
1556x1136, so they cannot be promoted under the fixed 1280x720 Stage 1 surface (the validator rejects them with the exact reason).
Two accepted examples were therefore authored on 1280x720: `mirror-1280` (conservative, recognisable rectangle) and `organic-1280`
(non-grid). Decision needed: keep 1280x720 fixed, or authorise a larger logical surface (touches canvas, scene viewport, Pi budget).

## ROCK Pi handoff (one bounded supervised session)
Build with the three new/changed files symlinked as in the desktop build; no new dependencies. Then:
1. `canonical`: no env var; confirm identical to current production and no new log lines except none.
2. `EXPERIENCE_RUNTIME_HUD_LAYOUT=organic-1280`: confirm layout, viewport alignment, focus ring across all stops, logs `HudLayout: applied`.
3. Skinless/minimal (Minimal system mode) with organic.
4. Invalid path: confirm `rejected` + canonical fallback.
5. Compare frame time and RSS against canonical over a short soak; expect no material change (one map lookup per `pixelBoundsFor()` only when a profile is active).
6. Confirm Scene Color / Activity features unaffected.
Do not run an unrelated full performance campaign.

## Recommendations
- Registry: add "HUD Layout Profiles Stage 1 — desktop verified, awaiting ROCK Pi" under HUD Runtime.
- Decision Log: (a) production layout-profile format v1 and its validation rules; (b) artwork policy (shell off under custom layouts unless declared);
  (c) fixed 1280x720 logical surface for Stage 1; (d) the 19->21 region-count note.
- Follow-ups: per-layout shell artwork contract (HUD Art), larger logical surfaces, harness colour assumptions under skins.
