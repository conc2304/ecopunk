#pragma once

// RawThumbnailSnapshot.h - runtime-to-HUD thumbnail of the RAW video frame behind the newest colour
// sample (docs/reviews/orbit-raw-thumbnail-contract-change-proposal.md). Carried by
// HudFrameData::sceneColorRawThumbnail as an immutable shared_ptr; null = no current frame.
// OF-free: standard library only.

#include <array>
#include <cstddef>
#include <cstdint>

namespace scenethumb {

constexpr int kWidth = 160, kHeight = 90; // the colour sampler's reduction grid

struct RawThumbnailSnapshot {
	uint64_t revision = 0;   // monotonic; bumps with every new image
	uint64_t generation = 0; // RAW generation of the frame
	double t = 0.0;          // equal to the colour sample's timestamp
	int sourceWidth = 0, sourceHeight = 0; // the grid is stretched to 16:9; draw at this aspect
	std::array<uint8_t, static_cast<size_t>(kWidth) * kHeight * 3> rgb {}; // display-encoded sRGB, top row first
};

} // namespace scenethumb
