# HUD primary-state visualization investigation

**Date:** 2026-11-30 · **Owner:** HUD Runtime (proposed) · **Status:** investigation only — no source changes made for it, nothing approved
**Question:** which scenes would benefit from a graphical primary state like Symbiotic Optics’ live schematic?
**Depends on:** `shared/src/hud-compositor/widgets/SceneTelemetryWidget.cpp`, `HudPresentationProfile.cpp`, `HudSchematic.h`, Scene/HUD Contract v1.

## Method and limits

- A throwaway probe (outside the repository) ran the desktop build, selected all 15 registered scenes and each mode (103 rows), and captured the HUD and published metrics at about 4.5 s and 8.5 s after selection.
- “Now” values come from published telemetry at those two instants; coverage, field, pool and motion percentages were read from the first screenshot. “Same” means equal at both samples, not that a value never changes.
- Desktop only, default settings, one clip rotation. Transition phases that take longer than ~9 s (for example Blueprint dissolve) were not observed.
- Options are design proposals. None was prototyped or tested for legibility, except the existing Symbiotic Optics diagram.
- The working tree holds the uncommitted Symbiotic Optics scene and its `schematic.v1` widget; several recommendations assume that widget is kept.

## The space available

The primary slot (`universal.activity`) is about 410 × 43 px at 1280×720. The current diagram box is about 71 × 40 px plus two text lines; it has three colour roles, an 8 KB payload limit and refreshes at 15 Hz in Symbiotic Optics. Shapes read well up to roughly 20–30 elements. Time-based graphics (timelines, traces) need a **wide** diagram layout, which does not exist yet and would be a small widget addition. The slot geometry does not need to change.

## Summary

| Scene | Modes | Verdict | Main idea |
|---|---:|---|---|
| Optical Lens | 7 | Redesign (highest value for effort) | Live lens map |
| Mosaic Assembly | 14 | Redesign (highest) | Live tile map |
| Shred Reconstruction | 13 | Redesign (high) | Fragment map plus a few mode glyphs |
| Temporal Seismograph | 5 | Redesign (high) | Real activity trace and events (wide) |
| Quadrant Crosshair | 7 | Redesign (high) | Quadrant map / crosshair path |
| Novelty Atlas | 6 | Redesign (high) | Activity grid and event slots |
| Blob Region | 4 | Redesign (high) | Tracked-region map |
| Blueprint Emergence | 6 | Redesign (high) | Plan view; cycle timeline (wide) |
| Fragment Trail | 4 | Redesign (high) | Trail map / age ribbon |
| CRT Phosphor | 4 | Redesign (medium) | Decay curve and sweep |
| Phosphor Contours | 4 | Selective (medium) | Tonal ruler |
| Temporal Fields | 9 | Selective (medium) | Pattern-shaped time map or six playhead ticks |
| Raw Video | 1 | Redesign (medium, cheap) | Transfer curve |
| Shared Effects Gallery | 17 | Keep (low) | Leave as is |
| Symbiotic Optics | 2 | Keep (already done) | Leave as is |

## Suggested order

1. **Optical Lens** — data already exists in the exact shapes the current widget draws; no widget change.
2. **Mosaic Assembly**, then **Shred Reconstruction** — one scene-side map each covers 27 modes.
3. **Quadrant**, **Blob**, **Novelty Atlas** — small spatial maps; no widget change.
4. Add the **wide** layout, then **Temporal Seismograph** and the Blueprint cycle timeline.
5. Fragment Trail, CRT, Contours, Raw Video, Temporal Fields as polish.

Before step 2, settle two shared items: a scene-neutral home for the payload builder (it currently lives in the Symbiotic Optics headers), and a per-frame cost check on target hardware, since the diagram is re-parsed and redrawn by the HUD.

## Cross-cutting observations

- **Static readings.** Several bars were pinned or unchanged: Seismograph history at 100%, Mosaic “0 MOVING” and 100% coverage in several modes, CRT decay in three modes, Contours tone near 87–89%, Quadrant motion near zero. These are the strongest cases for redesign.
- **Keep the numbers.** Every recommendation keeps the two text lines (phase and one or two figures). A 71 px picture does not replace them.
- **No invented content.** Diagrams should come from scene state, never from guessed image analysis.
- **Defects seen:** control captions truncate (Raw Video “BRIGH…”, “SATUR…”; Symbiotic “APERT…”, “OVERL…”); Seismograph shows “1 EVENTS”.

## Per-scene, per-mode comparison

“Keep” means the original is recommended over both options.

### Optical Lens — Redesign (highest value for effort)

**Today:** Lens count and coverage bar.
**Feasibility:** `LensDirector::lenses()` already supplies position, radius, capsule length, rotation, presence. Closest match to the Mechanical Iris / Mirror treatment.

| Mode | Primary state now | Option A | Option B | Recommendation and why |
|---|---|---|---|---|
| Portrait Capsule | 2 lenses · coverage 27%<br>*+4 s: 2 lenses · coverage 26%* | Lens map: every lens as circle/capsule at real position, size and presence | Add smear direction arrows | **A** — Two large shapes read perfectly. |
| Specimen Lens | 3 lenses · coverage 17%<br>*+4 s: 3 lenses · coverage 18%* | Lens map: every lens as circle/capsule at real position, size and presence, ring size = magnification | Magnification dial | **A** — Shows MAGNIFY and SIZE together. |
| Drift Field | 4 lenses · coverage 13%<br>*+4 s: 3 lenses · coverage 13%* | Lens map: every lens as circle/capsule at real position, size and presence with short motion trails | Plain lens map | **A** — Trails show DRIFT. |
| Rising Bubbles | 12 lenses · coverage 20%<br>*+4 s: 8 lenses · coverage 18%* | Lens map: every lens as circle/capsule at real position, size and presence | Vertical size distribution | **A** — Rising motion is obvious in a live map. |
| Metaballs | 7 lenses · coverage 24%<br>*+4 s: 7 lenses · coverage 32%* | Lens map: every lens as circle/capsule at real position, size and presence, outlines of merged groups approximated by overlapping circles | Merge-fraction bar | **A** — Good enough, but label it as lens centres: the true merged contour is computed on the GPU. |
| Pill Rows | 24 lenses · coverage 65%<br>*+4 s: same* | Lens map: every lens as circle/capsule at real position, size and presence | Row/angle glyph | **B** — 24 capsules in 71×40 become texture; angle and rows are the message. |
| Bounce | 8 lenses · coverage 11%<br>*+4 s: 5 lenses · coverage 11%* | Lens map: every lens as circle/capsule at real position, size and presence with velocity ticks | Plain lens map | **A** — Bouncing reads immediately. |

### Mosaic Assembly — Redesign (highest)

**Today:** Phase word, “n MOVING”, covered bar. “0 MOVING” in most modes at first sample; coverage pinned at 100% in several.
**Feasibility:** `allTiles()` and telemetry hold every tile’s cell, content and motion. One shared cell map covers all modes. The grid is 16×9 (144 cells), about 5 KB if every cell is drawn (estimate), inside the 8 KB limit but heavy; merging runs would help. At 71×40 each cell is only about 4 px.

| Mode | Primary state now | Option A | Option B | Recommendation and why |
|---|---|---|---|---|
| Open-Slot Puzzle | SOLVING · 2 moving · covered 87%<br>*+4 s: SOLVING · 3 moving · covered 87%* | Live 16×9 cell map (tile occupancy, movers highlighted), open slots outlined | Solved fraction (pieces at home) bar | **A** — The puzzle board is the clearest possible state. |
| Mirror Quartet | QUARTET · 8 moving · covered 88%<br>*+4 s: same* | Four-quadrant map flagging wrong or stray tiles | Quartet completeness bar | **A** — `QuartetStats` already counts complete and stray. |
| Kaleidoscope Field | MOTIFS · 0 moving · covered 58%<br>*+4 s: same* | Motif tile map with mirror axes | Cell map | **A** — Axes explain the pattern. |
| Chromatic Occupation | COLONIZING · 0 moving · covered 15%<br>*+4 s: COLONIZING · 0 moving · covered 26%* | Colony map by colour group | Coverage trace over time | **A** — Territory is spatial. |
| Dissolving Grid | WHOLE · 0 moving · covered 100%<br>*+4 s: ERODING · 0 moving · covered 77%* | Live 16×9 cell map (tile occupancy, movers highlighted) | Occupancy trace with MIN OCC line | **B** — Erosion toward a floor is a trend; the screen already shows the holes. |
| Echo Matrix | PROPAGATING · 0 moving · covered 100%<br>*+4 s: same* | Wavefront rings on the grid | Cell map | **A** — Movers and coverage were constant (0, 100%); rings are the only live state. |
| Checkerboard Exchange | LOCAL EXCHANGE · 0 moving · covered 51%<br>*+4 s: WAVE EXCHANGE · 0 moving · covered 53%* | Checker map with the exchanging pair highlighted | Exchange-rate ticks | **A** — Shows each exchange. |
| Cellular Growth | GROWING · 0 moving · covered 19%<br>*+4 s: GROWING · 0 moving · covered 33%* | Growth map with the frontier highlighted | Coverage trace | **A** — Frontier is what is happening. |
| Hierarchical Mosaic | SUBDIVIDING · 0 moving · covered 100%<br>*+4 s: same* | Quadtree outline | Depth histogram | **A** — Coverage pinned at 100%; the tree is the state. |
| Chromatic Excavation | EXCAVATING · 0 moving · covered 94%<br>*+4 s: same* | Live 16×9 cell map (tile occupancy, movers highlighted), excavated islands highlighted | Coverage trace | **A** — Islands are spatial. |
| Domino Translation | PUSH · 0 moving · covered 95%<br>*+4 s: same* | Chain path with the push head | Cell map | **A** — Shows CHAIN length directly. |
| Symmetry Collapse | SYMMETRIC · 0 moving · covered 100%<br>*+4 s: same* | Mirrored map with broken cells highlighted | Hold countdown ring | **A** — Shows how far collapse has spread. |
| Traveling Aperture | TRAVELING · 0 moving · covered 41%<br>*+4 s: TRAVELING · 0 moving · covered 24%* | Aperture outline and trail on the grid | Coverage bar (keep) | **A** — Position is the state. |
| Block Slide | SLIDING · 0 moving · covered 44%<br>*+4 s: same* | Live 16×9 cell map (tile occupancy, movers highlighted) with blocks at real spans | Moving-block count | **A** — Block geometry is legible at small size. |

### Shred Reconstruction — Redesign (high)

**Today:** Phase word, fragment count, coherence bar.
**Feasibility:** `Engine::fragments()` gives each strip’s clipped destination rectangle and coherence. One generic fragment map serves most modes; the existing 8 KB payload holds roughly 200 four-cornered shapes (estimate from the encoding), more than these modes use.

| Mode | Primary state now | Option A | Option B | Recommendation and why |
|---|---|---|---|---|
| Shred / Misassembly | MISASSEMBLY · 18 frags · coherence 18%<br>*+4 s: MISASSEMBLY · 18 frags · coherence 46%* | Fragment map, brightness = per-fragment coherence | Home-vs-now displacement ticks | **A** — Shows where reconstruction is failing. |
| Echo Wave | ECHO · 16 frags · coherence 41%<br>*+4 s: ECHO · 16 frags · coherence 10%* | Strip stack with echo offsets | Wave profile of offset across strips | **B** — The wave is the behaviour. |
| Venetian Reconstruction | SCANNING · 14 frags · coherence 20%<br>*+4 s: SCANNING · 14 frags · coherence 22%* | Venetian slats with the scan front | Fragment map | **A** — Slats and scan position are distinctive. |
| Fault Line | SEAM TRAVEL · 22 frags · coherence 50%<br>*+4 s: SEAM TRAVEL · 22 frags · coherence 0%* | Two plates with the fault line and throw offset | Fragment map | **A** — Directly visualizes THROW and TRAVEL. |
| Accordion | BREATHING · 14 frags · coherence 48%<br>*+4 s: BREATHING · 14 frags · coherence 57%* | Strip widths expanding/compressing | Breath sine with cursor | **A** — Real widths show the breath without inventing a curve. |
| Magnetic Sorting | REST · 18 frags · coherence 39%<br>*+4 s: PULL · 18 frags · coherence 41%* | Fragment map with pull vectors toward home | Cluster dots | **A** — Sorting is visible as shrinking vectors. |
| Cascade / Conveyor | FLOW · 30 frags · coherence 0%<br>*+4 s: FLOW · 27 frags · coherence 0%* | Lane diagram with moving blocks | Fragment map | **A** — Coherence read 0% here at both samples; the bar tells nothing in this mode. |
| Recursive Shred | NESTING · 28 frags · coherence 20%<br>*+4 s: NESTING · 28 frags · coherence 28%* | Nested rectangle tree | Fragment map | **A** — Shows nesting depth. |
| Cross-Weave | INTERLEAVE · 49 frags · coherence 77%<br>*+4 s: INTERLEAVE · 49 frags · coherence 60%* | Warp/weft grid with balance | Fragment map | **A** — 51 fragments are too many as rectangles; a weave glyph reads better. |
| False Symmetry | MIRRORED · 20 frags · coherence 56%<br>*+4 s: MIRRORED · 20 frags · coherence 79%* | Mirrored halves with leaking pieces highlighted | Fragment map | **A** — Makes MIRROR and LEAK visible. |
| Moire Stack | BEAT · 48 frags · coherence 94%<br>*+4 s: BEAT · 48 frags · coherence 80%* | Two offset stripe sets showing phase | Keep coherence bar | **B** — Dense stripes alias badly at 40 px. |
| Block + Shred | ISLANDS · 21 frags · coherence 56%<br>*+4 s: ISLANDS · 20 frags · coherence 55%* | Fragment map with islands highlighted | Area share bar | **A** — Islands are the state. |
| Interrupted Reconstruction | CHAOS · 20 frags · coherence 27%<br>*+4 s: SORTING · 20 frags · coherence 68%* | Fragment map snapping toward home | Coherence trace with the interrupt ceiling marked | **B** — The story is “almost there, then broken”, which is a time trace. |

### Temporal Seismograph — Redesign (high)

**Today:** State word, event count, history fill bar (pinned at 100% after warm-up). Text reads “1 EVENTS”.
**Feasibility:** `Core::trace()` and `Core::event()` hold activity samples and timed events. Best used as a wide strip.

| Mode | Primary state now | Option A | Option B | Recommendation and why |
|---|---|---|---|---|
| Line | WARMING · 0 events · history 46%<br>*+4 s: WARMING · 0 events · history 78%* | Activity trace with event ticks over the history window | Sampling-path glyph (where the slit reads) | **A** — Replaces a permanently full bar with the actual record. |
| Zigzag | RECORDING · 1 events · history 100%<br>*+4 s: same* | Activity trace with event ticks | Sampling-path glyph | **B** — The path shape identifies the mode; fold both in if width allows. |
| Horizontal | RECORDING · 1 events · history 100%<br>*+4 s: same* | Activity trace | Sampling-path glyph | **A** — Same as Line. |
| Dual Fall | RECORDING · 2 events · history 100%<br>*+4 s: RECORDING · 3 events · history 100%* | Two traces, one per fall | Sampling-path glyph | **A** — Only if per-path traces are separable; otherwise one trace. |
| Radial | RECORDING · 5 events · history 100%<br>*+4 s: same* | Polar event plot | Activity trace | **B** — A linear trace stays readable; polar at 40 px does not. |

### Quadrant Crosshair — Redesign (high)

**Today:** Four numbered effect names and a motion (or expansion) bar. Motion read 0–4% in every mode, so the bar was nearly empty.
**Feasibility:** `quadrants()`, `expansionDirector()`, `crosshair()` are exposed. Effect names stay as the text lines.

| Mode | Primary state now | Option A | Option B | Recommendation and why |
|---|---|---|---|---|
| Drift | cells: dither / channelshift / dither / motion_effect · motion 0%<br>*+4 s: same* | Four-quadrant mini map: real crosshair split, each cell filled when active, expanding cell grows | Crosshair path trace (last few seconds) over the quadrant split | **A** — Spatial answer to “which cell is doing what”; replaces an almost empty bar. |
| Scan | cells: edge_glow / -- / -- / -- · motion 2%<br>*+4 s: cells: edge_glow / dither / motion_effect / --* | Four-quadrant mini map: real crosshair split, each cell filled when active, expanding cell grows | Crosshair path trace (last few seconds) over the quadrant split | **B** — The scan path is the behaviour that names the mode. |
| Hunt | cells: desaturate / -- / invert / -- · motion 2%<br>*+4 s: cells: desaturate / hue_rotate / solarize / --* | Four-quadrant mini map: real crosshair split, each cell filled when active, expanding cell grows | Crosshair path trace (last few seconds) over the quadrant split | **B** — Hunting is about the path. |
| Nervous | cells: threshold / -- / -- / -- · motion 1%<br>*+4 s: cells: threshold / motion_effect / invert / edge_glow* | Four-quadrant mini map: real crosshair split, each cell filled when active, expanding cell grows | Crosshair path trace (last few seconds) over the quadrant split | **B** — A jittery trace shows “nervous” better than any number. |
| Orbit | cells: -- / -- / pixel_drift / -- · motion 4%<br>*+4 s: cells: recolor / scanlines / pixel_drift / hue_rotate* | Four-quadrant mini map: real crosshair split, each cell filled when active, expanding cell grows | Crosshair path trace (last few seconds) over the quadrant split | **B** — The orbit is visible in a trace. |
| Linework | cells: ink_outlines / -- / dither / dither · motion 4%<br>*+4 s: cells: ink_outlines / ascii_solarpunk / dither / dither* | Four-quadrant mini map: real crosshair split, each cell filled when active, expanding cell grows | Crosshair path trace (last few seconds) over the quadrant split | **A** — Cell activity matters more than crosshair motion. |
| Relay | cells: ink_outlines / -- / -- / -- · motion 1%<br>*+4 s: same* | Four-quadrant mini map: real crosshair split, each cell filled when active, expanding cell grows | Crosshair path trace (last few seconds) over the quadrant split | **A** — Hand-off between cells is shown by which cell lights. |

### Novelty Atlas — Redesign (high)

**Today:** State word, event or specimen count, “retained” bar (a count out of 8 restated as a %).
**Feasibility:** The 12×7 activity grid, candidates and retained events with regions exist in `Core` / `ColorCore`.

| Mode | Primary state now | Option A | Option B | Recommendation and why |
|---|---|---|---|---|
| Field Notes | SURVEYING · 1 events · retained 12%<br>*+4 s: INSPECTING · 2 events · retained 25%* | 12×7 activity map with selected region and retained event marks | Eight event slots showing age/expiry | **A** — Shows where the scene is looking. |
| Contact Sheet | INSPECTING · 3 events · retained 38%<br>*+4 s: WARMING · 0 events · retained 0%* | Activity map | Eight slots matching the sheet, with inspect progress | **B** — Slots mirror the layout. |
| Lens | SURVEYING · 1 events · retained 12%<br>*+4 s: INSPECTING · 2 events · retained 25%* | Activity map with lens position | Inspect progress ring | **A** — Location is the story. |
| Split Reveal | SURVEYING · 2 events · retained 25%<br>*+4 s: INSPECTING · 3 events · retained 38%* | Activity map with the selected region | Event slots | **A** — Consistent with Field Notes. |
| Differential | SURVEYING · 3 events · retained 38%<br>*+4 s: INSPECTING · 4 events · retained 50%* | Activity map as intensity | Activity trace | **A** — The mode is about regional change. |
| Color Trays | COLOR SAMPLING · 3 specimens · retained bar<br>*+4 s: same* | Swatch tray: the real retained colours | Grid of sampled regions | **B** — Preferred swatches, but the HUD diagram has only 3 colour roles; true swatches need a colour extension. Choose B until then. |

### Blob Region — Redesign (high)

**Today:** State word, region and fragment counts, coverage bar.
**Feasibility:** `BlobSceneCore::activeRegions()` already holds normalized rectangles, ids and ages. No new analysis.

| Mode | Primary state now | Option A | Option B | Recommendation and why |
|---|---|---|---|---|
| Natural Background | FRAGMENTING · 22 regions, 10 frags · coverage bar 84%<br>*+4 s: FRAGMENTING · 27 regions, 10 frags* | Region map: tracked boxes at real positions, fragmented ones filled | Coverage history strip (last 30 s) with fragment ticks | **A** — Position and size are the story; a single coverage % jumped between very different values with no explanation. |
| Desaturated Background | FRAGMENTING · 26 regions, 10 frags · coverage bar 23%<br>*+4 s: FRAGMENTING · 21 regions, 10 frags* | Region map, same as Natural | Region age ladder: one bar per track, length = age | **A** — Same state model; keeps one consistent picture across the background variants. |
| No Background | FRAGMENTING · 31 regions, 10 frags · coverage bar 46%<br>*+4 s: FRAGMENTING · 27 regions, 10 frags* | Region map; with no background the map mirrors the picture almost one to one | Largest-first area bars, one per region | **A** — Direct correspondence to the screen makes it self-explanatory. |
| Analysis Overlay | FRAGMENTING · 24 regions, 6 frags · coverage bar 74%<br>*+4 s: STABLE · 24 regions, 3 frags* | Region map coloured by track age (new / mature) | Counts only, larger (the screen already draws the analysis) | **B** — This mode already draws boxes over the video; a second map is redundant. |

### Blueprint Emergence — Redesign (high)

**Today:** Phase word, FIELD %, zone A/B split, phase progress bar. FIELD read 100% in four of six modes at 4.5 s.
**Feasibility:** `CompositionBase::getFragments()`, divider position and phase are available.

| Mode | Primary state now | Option A | Option B | Recommendation and why |
|---|---|---|---|---|
| Ghost Layers | PLACING · field 50% · A 50 B 50 · phase 5%<br>*+4 s: PLACING · A 50 B 50 · phase 8%* | Plan view: divider and fragment footprints, ghosts faint | Five-segment cycle timeline (blank/place/build/dissolve/hold) with a cursor | **B** — The cycle is what a viewer cannot infer from one frame. |
| Editorial Collage | PLACING · field 25% · A 50 B 50 · phase 5%<br>*+4 s: PLACING · A 25 B 75 · phase 10%* | Plan view of fragment footprints | Cycle timeline | **A** — Layout composition is the point of this mode. |
| Strata | PLACING · field 100% · A 44 B 56 · phase 6%<br>*+4 s: PLACING · A 50 B 50 · phase 11%* | Cross-section: strata bands stacked by placement order | Cycle timeline | **A** — Layer order is directly drawable and distinctive. |
| Contact Sheet | PLACING · field 100% · A 50 B 50 · phase 3%<br>*+4 s: PLACING · A 50 B 50 · phase 5%* | Contact grid, filled cells = placed fragments | Cycle timeline | **A** — Exact, instantly readable fill state; replaces a saturated FIELD %. |
| Exploded View | PLACING · field 100% · A 0 B 100 · phase 6%<br>*+4 s: PLACING · A 0 B 100 · phase 11%* | Exploded pieces with offset leader lines | Cycle timeline | **A** — Shows displacement; zone A/B read 0/100 here and says little. |
| Section Cut | PLACING · field 100% · A 50 B 50 · phase 3%<br>*+4 s: PLACING · A 50 B 50 · phase 5%* | Plan with the cut line and the two zones | Cycle timeline | **A** — The cut position is the defining state. |

### Fragment Trail — Redesign (high)

**Today:** Fragment count, spawn rate, pool fill bar.
**Feasibility:** `pool().getFragments()` (positions, age) and both crosshair positions exist.

| Mode | Primary state now | Option A | Option B | Recommendation and why |
|---|---|---|---|---|
| Time Slice | 17 fragments · spawn 4.0/s · pool 77%<br>*+4 s: 9 fragments · spawn 3.1/s* | Trail map: fragments as boxes fading by age, crosshair path | Age ribbon: one tick per live fragment, newest at right | **B** — Time order is this mode’s subject. |
| Effect Varied | 11 fragments · spawn 4.8/s · pool 50%<br>*+4 s: 18 fragments · spawn 4.0/s* | Trail map coloured by effect group | Effect tally bars | **A** — Shows placement and variety together; only 3 colour roles, so group coarsely. |
| Effect Param Variant | 20 fragments · spawn 5.2/s · pool 91%<br>*+4 s: 22 fragments · spawn 7.1/s* | Trail map, shade = parameter variant | Age ribbon | **A** — Consistent with the other spatial modes. |
| Backdrop Effect | 3 fragments · spawn 1.7/s · pool 14%<br>*+4 s: 22 fragments · spawn 6.5/s* | Trail map over an outlined backdrop | Keep pool bar | **A** — Pool sat near empty (3 fragments), so a bar is mostly blank. |

### CRT Phosphor — Redesign (medium)

**Today:** Persistence ms and one bar. The bar is a fixed configuration value in three of four modes (DECAY 3% / 28%).
**Feasibility:** Time constant and sweep position are already published; a curve needs no new state.

| Mode | Primary state now | Option A | Option B | Recommendation and why |
|---|---|---|---|---|
| Phosphor Portrait | persist 60 ms · decay 3%<br>*+4 s: same* | Decay curve drawn from the time constant, with a 1 s axis | Mini raster showing the active pixel structure | **A** — Replaces a static bar with the shape that number describes. |
| Raster Excavation | persist 1600 ms · sweep 78%<br>*+4 s: persist 1600 ms · sweep 42%* | Mini screen with the sweep line and fading wake | Decay curve | **A** — The sweep is real live motion. |
| Phosphor Memory | persist 550 ms · decay 28%<br>*+4 s: same* | Decay curve | Ghost-frame stack, opacity from the curve | **A** — Honest and cheap; ghost frames would imply image content that is not measured. |
| Signal Columns | persist 60 ms · decay 3%<br>*+4 s: same* | Column glyph reflecting the structure setting | Decay curve | **Keep** — No live column data confirmed; the current text is adequate until it is. |

### Phosphor Contours — Selective (medium)

**Today:** Level/line count and a tone-span bar (87–89% in all modes).
**Feasibility:** Tone low/high already exist in the pipeline (from a 16×9 reduction). A histogram would reuse that readback.

| Mode | Primary state now | Option A | Option B | Recommendation and why |
|---|---|---|---|---|
| Topology | 16 levels · tone 87%<br>*+4 s: same* | Tonal ruler: black-to-white axis, clip’s low/high bracket, level ticks inside it | Small histogram with level ticks | **A** — Shows why level count and tone range matter, with data already held. |
| Isolines | 11 levels · tone 87%<br>*+4 s: 11 levels · tone 88%* | Tonal ruler with 11 ticks | Histogram | **A** — Sparse ticks read very well. |
| Scanlines | 52 lines · tone 87%<br>*+4 s: 52 lines · tone 90%* | Line-field glyph at the real line count | Tonal ruler | **B** — 52 lines will not resolve in 40 px; the ruler can. |
| Strata | 28 levels · tone 89%<br>*+4 s: 28 levels · tone 87%* | Banded ruler, one band per level | Histogram | **A** — Bands mirror the strata look. |

### Temporal Fields — Selective (medium)

**Today:** Already graphical: a LIVE→PAST track with a band (nearest to farthest playhead) and a mean tick. Identical form in all nine patterns.
**Feasibility:** Six playhead offsets are computed in the scene (only near/far/mean are published). Pattern geometry would need a read accessor per pattern.

| Mode | Primary state now | Option A | Option B | Recommendation and why |
|---|---|---|---|---|
| Bsp | spread 62% (band 25%–88%, tick 56%)<br>*+4 s: same* | Mini BSP partition, each cell shaded by its time offset | Six individual playhead ticks on the existing track | **B** — Small change, shows the real distribution; BSP cells would be tiny at 71×40. |
| Blob Grid | spread 56% (band 11%–67%, tick 41%)<br>*+4 s: spread 56% (band 11%–67%, tick 43%)* | Mini grid shaded by per-cell offset | Six playhead ticks | **B** — Irregular blobs lose their shape at this size. |
| Bands | spread 60% (band 10%–70%, tick 38%)<br>*+4 s: spread 70% (band 10%–80%, tick 40%)* | Mini stacked bands, shade = how far back each band samples | Six playhead ticks | **A** — Bands are large, simple shapes that read well small and show which band is oldest. |
| Column Grid | spread 70% (band 10%–80%, tick 52%)<br>*+4 s: spread 50% (band 30%–80%, tick 55%)* | Mini columns, shade = time offset | Six playhead ticks | **A** — Columns map directly to the screen. |
| Telescoping Frames | spread 64% (band 18%–82%, tick 47%)<br>*+4 s: spread 55% (band 18%–73%, tick 45%)* | Nested rectangles, shade = depth in time | Six playhead ticks | **A** — Nesting is the whole idea of the pattern and is legible small. |
| Particle Field | spread 55% (band 18%–73%, tick 45%)<br>*+4 s: same* | Dot field, dot shade = offset | Six playhead ticks | **Keep** — Dozens of particles would be noise at this size; the track is clearer. |
| Ecological Succession | spread 64% (band 27%–91%, tick 59%)<br>*+4 s: spread 55% (band 36%–91%, tick 65%)* | Colony map by succession age | Six playhead ticks | **B** — State data for a faithful colony map was not confirmed; ticks are safe. |
| Network Growth | spread 64% (band 18%–82%, tick 55%)<br>*+4 s: spread 64% (band 18%–82%, tick 53%)* | Mini node graph with active edges | Six playhead ticks | **A** — Growth topology is the state a track cannot show. |
| Temporal Tides | spread 64% (band 36%–100%, tick 73%)<br>*+4 s: same* | Tide curve: offset across screen width, moving | Six playhead ticks | **A** — A moving curve shows the tide directly; the band only shows its extremes. |

### Raw Video — Redesign (medium, cheap)

**Today:** A flat “ONLINE” badge, which the telemetry widget’s own guidance advises against. BRIGHTNESS and SATURATION captions truncate.
**Feasibility:** Three dial values are already published.

| Mode | Primary state now | Option A | Option B | Recommendation and why |
|---|---|---|---|---|
| (no modes) | flat “ONLINE” badge; 3 control rows (captions truncated) | Transfer curve from BRIGHTNESS and CONTRAST, saturation as a second swatch bar | Three centred offset meters | **A** — One picture of what is being done to the image; flat diagonal means untouched. |

### Shared Effects Gallery — Keep (low)

**Today:** No state display: the primary slot is the interactive MOTION selector; effect parameters sit below.
**Feasibility:** The region holds the MOTION control, so any graphic needs a layout decision first. These effects have no evolving scene state.

| Mode | Primary state now | Option A | Option B | Recommendation and why |
|---|---|---|---|---|
| Desaturate | MOTION OFF selector (a control, no state); rows: AMOUNT 1.0 | Colour-to-grey ramp at AMOUNT | Amount meter | **Keep** — Effect parameters only; the graphic would restate the rows below and displace a control. |
| Invert | MOTION OFF selector (a control, no state); rows: none | Inverted transfer line | On/off glyph | **Keep** — Effect parameters only; the graphic would restate the rows below and displace a control. |
| Solarize | MOTION OFF selector (a control, no state); rows: AMOUNT 1.0 | Folded transfer curve | Amount meter | **Keep** — Effect parameters only; the graphic would restate the rows below and displace a control. |
| Scanlines | MOTION OFF selector (a control, no state); rows: AMOUNT 1.0 | Line-pattern swatch | Amount meter | **Keep** — Effect parameters only; the graphic would restate the rows below and displace a control. |
| Recolor | MOTION OFF selector (a control, no state); rows: TINT AMBER, AMOUNT 1.0 | Tint swatch ramp | Amount meter | **Keep** — Effect parameters only; the graphic would restate the rows below and displace a control. |
| Threshold | MOTION OFF selector (a control, no state); rows: LEVEL 0.50 | Step curve at LEVEL | Level marker on a grey ramp | **Keep** — Effect parameters only; the graphic would restate the rows below and displace a control. |
| Dither | MOTION OFF selector (a control, no state); rows: PIXELS 5 PX, ARC 0.5 | Dot-pattern swatch at PIXELS | Cell-size glyph | **Keep** — Effect parameters only; the graphic would restate the rows below and displace a control. |
| Channel Shift | MOTION OFF selector (a control, no state); rows: SHIFT 0.030 | Three offset RGB bars | Offset arrows | **Keep** — Effect parameters only; the graphic would restate the rows below and displace a control. |
| Heatmap Recolor | MOTION OFF selector (a control, no state); rows: PALETTE BIOLUM, INTENSE 1.1 | Palette ramp | Intensity curve | **Keep** — Effect parameters only; the graphic would restate the rows below and displace a control. |
| Hue Rotate | MOTION OFF selector (a control, no state); rows: HUE 0 DEG, SPEED 0 | Hue wheel with angle | Rotating marker (SPEED) | **Keep** — Effect parameters only; the graphic would restate the rows below and displace a control. |
| Ascii Solarpunk | MOTION OFF selector (a control, no state); rows: CELL 12 PX, COLOR SAMPLED | Cell-size glyph grid | Colour-mode swatch | **Keep** — Effect parameters only; the graphic would restate the rows below and displace a control. |
| Bioluminescence | MOTION OFF selector (a control, no state); rows: LEVEL 0.30, GLOW 1.2 | Threshold + glow curve | Glow meter | **Keep** — Effect parameters only; the graphic would restate the rows below and displace a control. |
| Chromatic Aberration | MOTION OFF selector (a control, no state); rows: AMOUNT 2.0, RADIAL 0.5 | Radial RGB offset glyph | Offset bars | **Keep** — Effect parameters only; the graphic would restate the rows below and displace a control. |
| Edge Glow | MOTION OFF selector (a control, no state); rows: EDGE 3.00, GLOW 1.2 | Edge/halo profile | Two meters | **Keep** — Effect parameters only; the graphic would restate the rows below and displace a control. |
| Ink Outlines | MOTION OFF selector (a control, no state); rows: INK 0.8, LEVELS 6 | Posterize staircase at LEVELS | Ink weight line | **Keep** — Effect parameters only; the graphic would restate the rows below and displace a control. |
| Pixel Drift | MOTION OFF selector (a control, no state); rows: AMOUNT 12 PX, SPEED 1.87 | Displacement vectors | Speed marker | **Keep** — Effect parameters only; the graphic would restate the rows below and displace a control. |
| Water Refraction | MOTION OFF selector (a control, no state); rows: AMPL 6 PX, SPEED 1.00 | Wave at AMPL/SPEED | Two meters | **Keep** — Effect parameters only; the graphic would restate the rows below and displace a control. |

### Symbiotic Optics — Keep (already done)

**Today:** Live schematic with two text lines.
**Feasibility:** Reference implementation (`schematic.v1`).

| Mode | Primary state now | Option A | Option B | Recommendation and why |
|---|---|---|---|---|
| Basic Mirror | live schematic + “MIRROR X 2 COPIES / VERTICAL SEAM” | Add faint source-region label | Larger diagram (wide variant) | **Keep** — Does its job. |
| Mechanical Iris | live schematic + “ORDER 6 OPEN 29% / OPEN PHASE 60 DEG +2” | Include satellite apertures in the diagram | Opening-cycle strip | **Keep** — Optionally adopt A later: satellites are only shown as “+2”. |

## Totals

103 rows: Option A recommended in 62, Option B in 20, keep original in 21.

## Open questions

- Should the diagram be allowed more width (and less text) than today?
- Are true colour swatches worth a colour extension to the payload (Novelty Atlas Color Trays, effect ramps)?
- Should the Shared Effects Gallery MOTION selector stay in the primary slot?
