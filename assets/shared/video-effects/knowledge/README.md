# Canonical Shared Effect Knowledge root

This directory is the **sole canonical AUTHORED root** for the Shared
Effect Knowledge pack (DEC-016, Shared Effects Architecture-Closure
Session). It is analogous to `assets/shared/media/` for Shared Video: one
physical source of truth, reached by every consuming sketch via a
relative-path traversal from its own `bin/data/`, never via a new symlink.

- **Authoring**: `shader-effect-debugger` loads `effect-knowledge-pack.json`
  at startup and writes it back on every save (`w`, `b`) or delete (`x`).
  This is the only writer.
- **Distribution**: `scripts/sync-video-effect-assets.py` copies (does not
  symlink) this file into each consuming sketch's
  `bin/data/shared-video-effects/knowledge/effect-knowledge-pack.json`.
  Consuming sketches run it from `config.make` on `make Release`/`Debug`.
  Per-sketch copies under `bin/data/` are derived/deployment artifacts
  only; never hand-edit them.
- **Consumption**: read-only, through `openEffectKnowledgePack(...)` or
  `VideoEffectService` (which opens the synced copy itself), so a removed
  entry disappears from consumers after the next sync. Settings are chosen
  only by `selectEffectSettings(...)` (`EffectSettingsSelector.h`, DEC-021).

Do not hand-copy this file into a sketch's `bin/data/`. Re-run the sync
script (or a full sketch build, which invokes it) instead.
