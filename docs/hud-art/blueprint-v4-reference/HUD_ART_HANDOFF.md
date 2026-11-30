# HUD art reference set v4: HUD Art handoff

**Source of truth:** `regions.json` in this folder. It was generated from `HudRegionCatalog`. Don't copy coordinates by hand; read them from that file.

**Naming:** v4 is the fourth revision of the *reference set*. The **blueprint identity is still `ecopunk-hud-blueprint` / `blueprintVersion: 2`**. This set supersedes `blueprint-v3-reference`.

## What changed against v3

Requested by the repository owner on 2026-11-28: tighten the runtime metrics panel and move the two time panels up under it.

| Region | v3 px (x, y, w, h) | v4 px (x, y, w, h) |
|---|---|---|
| `flexible.primary` (`runtime_metrics`) | 844.8, 460.8, 409.6, 115.2 | 844.8, 460.8, 409.6, **83.2** |
| `flexible.secondary_a` (`active_time`) | 844.8, 583.2, 192, 43.2 | 844.8, **551.2**, 192, 43.2 |
| `flexible.secondary_b` (`date_time`) | 1062.4, 583.2, 192, 43.2 | 1062.4, **551.2**, 192, 43.2 |

- The 7.2 px gap between the metrics panel and the time panels is unchanged.
- All other geometry is unchanged. The right column now ends at y 594.4.
- The dials keep their radius. The space around label, arc and value shrank, and the label sits 9 px below the top of the region.

The region content map, region numbering, navigation row, button faces and pressed sprite are as described in [the v3 handoff](../blueprint-v3-reference/HUD_ART_HANDOFF.md).

## Shell requirements (`shell.png`)

- 1280×720, RGBA8, straight alpha, sRGB, no colour profile conversion.
- Every region interior stays transparent. Use `hud_reference_constraints_1280x720.png` from **this** folder as the overlay.
- No baked text or icons. Labels are runtime-owned.
- The nav panel's inner right edge stays at x 723.

## Open items

- **Blueprint version.** Canonical geometry changed but `blueprintVersion` is still 2, so existing skins still load. Decide whether the new skin packages need a version bump.
- **Existing skin art** has not been regenerated. It frames these three regions at the v3 positions.

## Reference set in this folder

| File | What it is |
|---|---|
| `regions.json` | the geometry contract (21 regions) |
| `hud_reference_schematic_1280x720.png` | labelled regions |
| `hud_reference_production_1280x720.png` | clean production |
| `hud_reference_wireframe_1280x720.png` | wireframe |
| `hud_reference_constraints_1280x720.png` | content-safe overlay |
| `runtime_wireframe_reference_1280x720.png` | real runtime frame |
| `production_membership.md` | which regions production draws |
| `crosswalk-v3-v4.json` | v3 → v4 geometry comparison |
| `verification.txt` | exporter checks (22/22 pass) |

## Regenerating

The exporter (`HudArtReferenceExporter`) was removed from the tree in commit `996c385`. This set was produced with a temporary copy restored from `996c385^`, pointed at this folder and comparing against v3. To regenerate, restore it the same way, add the `hudCompositorBridgeForTesting()` accessor to `ExperienceRuntime` and call its `step()` from `ofApp::draw()`. Run with no skin active and the skin schedule disabled, then read `RESULT:` in `verification.txt`.
