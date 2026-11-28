# Change proposal: protective cooldown (Tier C, not implemented)

**Status:** PROPOSED. Needs owner/Architecture approval before any implementation.

## Problem

When dynamic quality has no cheaper step left (or its scene has none) and frame time or temperature stays high, the runtime only logs `cooldown SUPPRESSED`. Nothing reduces load.

## Proposal

1. Add `SceneManager::requestSceneById(id)`: accept/reject, honoured only while idle, sharing the path of `requestSwitch`.
2. On sustained pressure with no quality step left, switch to Raw Video, remember the previous scene, and pause scene auto-cycle.
3. Return to the previous scene when the exit rule is met.
4. A manual Next/Previous wins: it ends the cooldown and blocks another one for a lockout period.
5. If the Raw Video activation fails, re-activate the previous scene once.

`IEcopunkScene` and `RuntimeCommand` do not change.

## Why Tier C

A second, internal source of scene switches changes SceneManager command ownership. A failed activation currently leaves the switch controller in a terminal `Failed` state, so step 5 is required.

## Values to decide (none are measured or previously defined)

| Value | Suggested start |
|---|---|
| Trigger | the controller's pressure test (45 ms over 10 s, or 72 °C for 10 s) |
| Minimum duration | 120 s |
| Exit | minimum elapsed and 66 °C or lower for 60 s; without a temperature reading, 300 s |
| Manual-override lockout | 600 s |
| Frame-time trigger | decide whether slow frames alone may switch scenes, or temperature only (recommended: temperature only, since several scenes are above 45 ms in normal use) |

## Unknowns

Raw Video's cooling benefit on the target board is untested (it is a screening candidate: ring median 24.67 ms). Temperature is read from the GPU zone only.

## Verification

Switch-controller tests for busy, failed-load and auto-cycle suspension; desktop harness with injected telemetry; then a separately authorized Pi thermal run.
