# Change note: FX Gallery MOTION selector

**Status:** implemented on owner direction (2026-11-30). Architecture ratification pending.
**Affected domains:** HUD, ExperienceRuntime, Shared Effects.

## Behavior

- A one-row `MOTION` selector (OFF / DRIFT / EVOLVE / BOTH) replaces the primary-state badge in
  `universal.activity` for `shared-effects-gallery`. Default OFF; Reset returns to OFF.
- The choice is kept when the effect changes. A manual change to an effect control sets it to OFF and
  keeps the settings then shown.
- Evolution targets follow DEC-021 selection. A drift or transition step that would enter a blacklisted
  combination is held at the previous settings.
- Control rows stay within their curated bounds and show the moving values. Colour settings do not move.

## HUD contract changes (additive)

- A scene profile may declare **two** interactive regions (previously only the first was used). Each is its
  own focus stop (`interactive.region.2`, then `interactive.region`). A region's first option axis is the
  sum of the declared row counts before it.
- `universal.activity` now accepts `Label`.
- No SceneContract, region geometry or region ID change. Scenes with one interactive region are unchanged.

## Not verified

Visual legibility, skins and layout profiles, encoder input, Raspberry Pi.
