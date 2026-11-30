# Contract change proposal: Orbit palette history (RAW)

Date: 2026-11-30
Status: APPROVED by the project owner in the implementing session, 2026-11-30 ("approved, build the palette stacks"); implementation not yet accepted

## Why

The Orbit palette stacks show up to four dominant colour buckets (sized by coverage, plus Other) and up
to four distinct vibrant accents per time column. `scenecolor::Sample` carries one dominant and one
vibrant colour, with no coverage.

## Proposed change (additive only)

1. New OF-free header `shared/src/hud-runtime/PaletteHistorySnapshot.h`:
   - per sample: timestamp, valid flag, four dominant slots and four vibrant slots
     (`used`, linear-light RGB, coverage). The array index is the stable vertical position.
     "Other" is `1 - sum(dominant coverage)`.
   - snapshot: revision, generation, capacity 120 (same cadence and window as `SceneColorSnapshot`).
2. One new optional field in `HudFrameData`:
   `std::shared_ptr<const scenepalette::PaletteHistorySnapshot> sceneColorRawPalette;`
   Null means unavailable.

## Unchanged

`SceneColorSnapshot` (layout and meaning), every existing `HudFrameData` field, region IDs and bounds,
installation settings. RAW video only; no new GPU readback; no decoder or Shared Video API change.

## Ownership

`ExperienceRuntime` measures (from the CPU RAW histogram it already builds) and publishes. The HUD only
reads and draws.

## Compatibility and rollback

Consumers that ignore the field are unaffected. Rollback: remove the field and the header; the Orbit
shows the stacks as unavailable or reverts to the single-colour ribbons.
