#pragma once

// ============================================================================
// PaletteHistorySnapshot.h - runtime-to-HUD RAW video palette history (Orbit palette stacks).
// Contract: docs/reviews/orbit-palette-stacks-contract-change-proposal.md (additive; SceneColorSnapshot
// is untouched). Carried by HudFrameData::sceneColorRawPalette as an immutable shared_ptr; null =
// unavailable. Measured and published by ExperienceRuntime only. OF-free: standard library only.
//
//   history   oldest -> newest, same cadence, timestamps and window as the RAW SceneColorSnapshot
//   valid     false = gap (no measurable frame); the slots are then all unused
//   slots     the array index is the stable vertical position, NOT the rank: a colour keeps its slot
//             while it persists, so a used slot may follow an unused one
//   r,g,b     linear light, 0..1 (meaningful only when used)
//   coverage  fraction of the frame's pixels in this bucket. Dominant "Other" = 1 - sum(dominant
//             coverage). Vibrant coverage counts only the saturated pixels of the accent.
// ============================================================================

#include <array>
#include <cstddef>
#include <cstdint>

namespace scenepalette {

constexpr size_t kSlots = 4;
constexpr size_t kCapacity = 120; // 60 s at the 2 Hz sampling cadence

struct Entry {
	bool used = false;
	float r = 0.0f, g = 0.0f, b = 0.0f;
	float coverage = 0.0f;
};

using Slots = std::array<Entry, kSlots>;

struct Sample {
	double t = 0.0; // monotonic seconds, equal to the colour sample of the same frame
	bool valid = false;
	Slots dominant {};
	Slots vibrant {};
};

struct PaletteHistorySnapshot {
	uint64_t revision = 0;   // monotonic; bumps on every new sample or gap
	uint64_t generation = 0; // RAW generation of the newest sample (history accumulates across generations)
	uint32_t count = 0;      // entries used in `history`
	std::array<Sample, kCapacity> history {};
};

} // namespace scenepalette
