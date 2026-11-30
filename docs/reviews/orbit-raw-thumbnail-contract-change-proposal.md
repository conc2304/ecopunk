# Contract change proposal: Orbit RAW frame thumbnail

Date: 2026-11-30
Status: APPROVED by the project owner in the implementing session, 2026-11-30 ("build the 2 Hz thumbnail and the change meter, approved"); implementation not yet accepted

## Why

The Orbit shows a small image of the frame that produced the newest colour sample.

## Change (additive only)

1. New OF-free header `shared/src/hud-runtime/RawThumbnailSnapshot.h`: revision, generation, timestamp, source
   size, and the 160x90 display-encoded RGB8 reduction of that frame.
2. One new optional field in `HudFrameData`:
   `std::shared_ptr<const scenethumb::RawThumbnailSnapshot> sceneColorRawThumbnail;`
   Null means no current frame (nothing measured yet, a gap, or a new generation).

## Unchanged

All existing fields and snapshots. RAW video only, 2 Hz (the colour sampling cadence), no new GPU readback,
no decoder or Shared Video API change. The "Now" palette breakdown beside it (which replaced the change meter) needs no contract change: the HUD
reads it from the approved palette history.

## Ownership and rollback

`ExperienceRuntime` builds the image; the HUD uploads and draws it. Rollback: remove the field and header.
