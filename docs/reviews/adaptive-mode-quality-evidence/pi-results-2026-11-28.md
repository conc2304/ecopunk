# Optical Lens on ROCK Pi 4B, 2026-11-28

Transcribed from operator-pasted output of `pi_measure.sh` on an isolated test copy (1280x720, one clip, fixed quality
settings, Mesa `GALLIUM_HUD` frame log). The raw logs stay on the Pi under `~/qtest-results/` and were not reviewed
directly.

## All modes after the optimization and Pill Rows resize

Runs `modes-20261128-215134` and `modes-20261128-223030`: 60 s measured after 60 s splash and 15 s warm-up, 180 s idle
gaps, one order. No GPU fault and no temperature stop. PASS15: p95 at most 66.7 ms. TARGET20: median at most 50 ms.

| Mode | Level | Median ms | p95 ms | p99 ms | CPU C | GPU C | PASS15 | TARGET20 |
|---|---|---:|---:|---:|---:|---:|---|---|
| Portrait Capsule | original | 37.76 | 42.81 | 44.96 | 64.4 | 63.8 | yes | yes |
| Specimen Lens | original | 34.11 | 39.42 | 42.63 | 66.1 | 64.4 | yes | yes |
| Drift Field | original | 33.32 | 38.45 | 41.00 | 66.1 | 65.0 | yes | yes |
| Rising Bubbles | original | 35.74 | 42.43 | 46.69 | 66.1 | 65.0 | yes | yes |
| | balanced | 32.70 | 37.89 | 39.95 | 67.2 | 65.6 | yes | yes |
| | performance | 33.16 | 37.47 | 39.22 | 67.2 | 66.1 | yes | yes |
| Metaballs | original | 97.66 | 110.79 | 127.13 | 57.8 | 60.6 | **no** | **no** |
| Pill Rows | original | 36.64 | 41.46 | 44.56 | 67.2 | 66.1 | yes | yes |
| | balanced | 34.44 | 39.46 | 42.52 | 67.2 | 66.1 | yes | yes |
| | performance | 33.17 | 38.83 | 41.55 | 67.2 | 65.6 | yes | yes |
| Bounce | original | 35.78 | 40.58 | 42.75 | 65.6 | 64.4 | yes | yes |

## Before the change (run `run-20261128-174457`)

120 s measured, one order, stopped at the sixth run.

| Mode | Level | Median ms | p95 ms | p99 ms | CPU C | GPU C |
|---|---|---:|---:|---:|---:|---:|
| Rising Bubbles | original | 53.16 | 66.05 | 70.32 | 68.9 | 69.4 |
| | balanced | 35.09 | 40.80 | 43.29 | 73.9 | 72.2 |
| | performance | 32.67 | 37.71 | 40.31 | 72.8 | 71.7 |
| Pill Rows | original | 264.76 | 305.25 | 337.27 | 61.9 | 63.8 |
| | balanced | 203.21 | 211.06 | 214.41 | 63.8 | 65.6 |
| | performance | 57.60 | 74.85 | 80.78 | 68.3 | 67.8 |

**GPU fault:** the Pill Rows performance run ended with Panfrost `Unhandled Page fault`, `JOB_BUS_FAULT` and
`gpu sched timeout` at 18:29:35, 195 s after start, which was the run's time limit (app told to stop). Cause unknown.
It did not recur in the 11 later runs, which does not show it is fixed. Contours was never measured.
