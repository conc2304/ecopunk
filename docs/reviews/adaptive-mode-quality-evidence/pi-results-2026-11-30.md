# Optical Lens Metaballs on ROCK Pi 4B, 2026-11-30

Transcribed from operator-pasted output of `pi_measure.sh <copy> modes 4` on an isolated test copy (commit `44b9acd` plus
the Metaballs tile rendering, dedicated shader and size levels, before the mode was re-enabled). The raw logs stay on the
Pi under `~/qtest-results/modes-20261130-184230/` and were not reviewed directly. Binary SHA-256:
`b687b3184663c39b968585bc8f1d89c3cc6e66f2c1e7c38161bfe8a5db5ac98d`.

60 s measured after 60 s splash and 15 s warm-up, 180 s idle gaps, one order, 7 balls, render path `mergetiles`.
PASS15: p95 at most 66.7 ms. TARGET20: median at most 50 ms.

| Level | Ball size | Median ms | p95 ms | p99 ms | CPU C | GPU C | PASS15 | TARGET20 |
|---|---|---:|---:|---:|---:|---:|---|---|
| original | 100% | 50.89 | 57.41 | 59.92 | 65.0 | 65.0 | yes | **no** |
| balanced | 85% | 46.38 | 52.71 | 55.46 | 65.6 | 65.6 | yes | yes |
| performance | 70% | 42.25 | 48.73 | 52.00 | 66.7 | 66.1 | yes | yes |

Before the change (2026-11-28, original only): 97.66 ms median, 110.79 ms p95.

The script reported no GPU fault, app error or unconfirmed level. The logged tile area (0.34 for every row) is written on
the mode's first frame, before a reduced level applies, so it describes original only.

## Decision

Metaballs removed from the ARM Linux disable list (`OpticalLensScene.h`). The owner reviewed the result and reported it
"acceptable" (2026-11-30).

## Not established

Soak, long-run thermals, GPU stability (the 2026-11-28 Panfrost fault is still unexplained), reverse run order, more than
one clip, Dynamic switching on the Pi.
