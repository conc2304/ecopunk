# HUD Layout Composer (experimental, tooling-only)

Validation Studio authoring aid for rearranging the existing HUD regions on an arbitrary
target surface. **Not** a production schema, Blueprint, or skin manifest. Nothing in the
runtime reads these files. Open it in the Studio with `l`.

- `core/` — OF-free model (surface limits, view transform, placement/undo, validation, JSON). Compiled into the Studio via a symlink in `sketches/hud_validation_studio/src/`.
- `test/` — `make -f Makefile.tests test`
- `experiments/` — saved experiments (`ecopunk-hud-layout-experiment` v1) + `.last-experiment` (restored when the composer is opened). Override with `HUD_COMPOSER_DIR`.

Format: `{format, version, profileName, surface{width,height}, placements[{regionId,x,y}]}`.
Only translation overrides are stored; W/H always come from the canonical catalog.

## Drag policy (v1)
Translation only. Every catalog region is movable (none is a full-canvas layer). The skin
shell art is not a region: it is shown as a locked 1280x720 outline. `media_viewport` moves
by translation only (W/H and cover-fit aspect unchanged). Hit-test z-order: viewport lowest,
then catalog order. Warnings (off-surface, safe margin 12 px, collisions) never block edits;
control overlap/clipping is flagged critical.

Proof screenshots are desktop/Studio proof, not Pi performance proof.
