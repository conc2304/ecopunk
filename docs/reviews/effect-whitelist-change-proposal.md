# Change proposal: whitelist and blacklist rules for every shared-effect user

**Status:** APPROVED 2026-11-29, including the recommendations on the three open decisions. Recorded as DEC-021, which amends DEC-016.
**Date:** 2026-11-29 · **Affected domains:** Shared Effects & Shader Debugger, ExperienceRuntime, Temporal, Blob, Blueprint, Fragment, Quadrant, Raspberry Pi Runtime
**Basis:** reading the source. No scene was run to confirm the current behavior described here.

## Rules (owner direction, 2026-11-29)

1. A **whitelist** entry is a set of effect settings verified as desirable. It should be used more often than random settings.
2. An effect with no whitelist entry may use random settings.
3. A **blacklist** entry is a set of settings that random selection must avoid.
4. A whitelist entry applies to **every scene** that uses the effect.
5. Every sketch that uses shaders should follow these rules.

## Current limitation

| Area | Today |
|---|---|
| Scene reach | A preset is picked automatically only if marked compatible with the scene (DEC-016: unmarked means excluded). The debugger can mark only `temporal-fields` |
| Whitelist frequency | `EffectRandomizer` uses it 30 % of the time |
| Whitelist integrity | The randomizer chooses per setting, so it can mix presets with random values. On/off settings ignore the whitelist |
| Blacklist | The randomizer checks only `forbiddenRanges`. The debugger's `b` saves slider values and no ranges, so those entries do not constrain it |
| `temporal-fields` | Has its own selector. It prefers an eligible preset, and blacklist matching is exact. A debugger Dither entry holds three values against the scene's two, so it cannot block a random pick |
| Other scenes | No other scene was found to read whitelist or blacklist entries |
| Distribution | Import only adds to a sketch's local store, so removals may not propagate. Of the sketches checked, only `experience_runtime` syncs the pack on build |
| Authoring | The debugger exports from its local store without first loading the shared pack, and also saves and exports at every startup |

## Proposed behavior

One shared function chooses settings; no scene keeps its own selector.

When a scene needs settings for an effect:

1. Load the effect's whitelist entries. Drop any that match a blacklist entry (blacklist wins).
2. If entries remain, with probability **0.7** pick one whole entry, uniformly. Vary each continuous setting by at most **5 %** of its range; keep whole-number and on/off settings exact. A varied set that matches the blacklist reverts to the exact entry.
3. Otherwise generate a random set. If it matches the blacklist, draw again, up to a fixed limit.
4. If every draw is rejected, use a whitelist entry if one remains, else the catalog default, and log it.

**Blacklist match:** every setting the blacklist entry holds is within **5 %** of its range (whole-number and on/off settings: equal), taking the default for any setting the other set leaves out. At least one randomizable setting must be shared. Existing `forbiddenRanges` stay in force.

*Corrected during implementation (2026-11-29):* the approved text compared only randomizable settings. With the saved Edge Glow lists that ignored edge strength, the setting the blacklist entries differ in, and blocked a good whitelist entry.

**Unchanged:** settings a scene drives itself (for example fade alpha) stay with the scene; Pi-safety and `safeForAutomaticSelection` exclusions still apply; entries still need a stable preset ID; which effects appear, and how often, is not affected.

The 0.7 and 5 % values are starting points, not measured.

## Contract change

Amend DEC-016 so that `compatibleSceneIds` no longer gates whitelist use: an absent, empty or populated value does not restrict a preset. The field stays in the schema and is ignored for this purpose, so no pack migration is needed. The one tagged entry (Dither, `temporal-fields`) then applies everywhere. `EffectKnowledgePrecedence`, its tests, the schema document and the Temporal eligibility self-test change to match.

## Alternatives considered

| Alternative | Why not |
|---|---|
| Keep per-scene compatibility tags | Contradicts rule 4 and needs tagging for every preset and scene |
| Apply everywhere, with per-scene exclusions | Not requested. Can be added later if a preset looks wrong in one scene |
| Per-setting blacklist ranges only | A value that is poor in one combination may be fine in another; the debugger saves combinations |
| Copy the Temporal selector into each sketch | Recreates the duplication the shared service removed |

## Phases and migration cost

| Phase | Work | Done when |
|---|---|---|
| 1. Authoring and distribution | Fix duplicate GUI sections; remove the startup save and export; load the shared pack before editing; view and delete entries; remove the `temporal-fields` toggle; sync every consumer on build, replacing rather than adding | An entry added or removed shows the same in every consumer |
| 2. Shared selector | Implement the behavior above with tests; move `temporal-fields` onto it | Tests cover frequency, whole-entry use, blacklist rejection and fallback |
| 3. Sketches on the shared service | Shred first, then Gallery, Mosaic, Novelty Atlas, Blob, Blueprint, Quadrant production path | Each shows a saved entry on screen |
| 4. Sketches not on the service | `fragment-trail`, `radar-pulse`, `radar-effects-gallery`, `contour-portrait`; each needs its own design note | Migrated, then connected |
| 5. Pi check | Run on the ROCK Pi | Frame time and temperature acceptable |

Effort is not estimated. Phase 4 carries the most risk: the repository records specific reasons these sketches were not migrated.

Out of scope: Quadrant `DebugMode` (planned for retirement). Renderers that use their own shaders rather than catalog effects (CRT, optical lens, phosphor contours and similar) appear to be unaffected; confirm during phase 2.

## Risks

- A look verified on one scene or video may not suit another.
- Presets hold single numbers only. Color and other vector settings (for example Recolor's tint) cannot be whitelisted or blacklisted without a further schema change.
- With one entry for an effect, about 70 % of selections will look nearly the same.
- Evolution and drift animate between settings and may pass through blacklisted combinations. Phase 2 must decide whether to check those paths.
- Preset settings can change render cost on the Pi.

## Open decisions

| # | Question | Recommendation |
|---|---|---|
| 1 | Approve 0.7 whitelist frequency and 5 % variation and match tolerance? | Yes, as adjustable defaults |
| 2 | Should scenes that now use fixed defaults (for example Blob, Blueprint, Quadrant, Mosaic) start randomizing when an effect has no whitelist? | No. Keep their current look until entries exist; rule 2 permits randomness without requiring it |
| 3 | Where a viewer or curator picks settings by hand (Shared Effects Gallery), who wins? | The manual choice |

## Work Registry Update (proposed)

- **Work Item:** FX-005, whitelist and blacklist adoption across shared-effect users (new; confirm the ID is free)
- **Date:** 2026-11-29
- **Owner:** Shared Effects & Shader Debugger
- **Previous Status:** none
- **Proposed Status:** PROPOSED (use the registry's equivalent)
- **Evidence:** this document
- **Gate Changes:** Architecture gate required
- **Source State:** uncommitted
- **Dependencies:** FX-002, FX-003
- **Next Action:** Architecture review of the DEC-016 amendment and the open decisions
