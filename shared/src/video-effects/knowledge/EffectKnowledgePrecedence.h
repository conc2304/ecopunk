#pragma once

#include "EffectKnowledgeBase.h"
#include "EffectLevelKnowledge.h"
#include <optional>
#include <string>

// Approved precedence rules — Shared Effect Knowledge v1 Freeze Policy
// (DEC-016, amended by DEC-021). This file is the ONLY place the piSafe rule
// is implemented. Selection itself lives in EffectSettingsSelector.h.

namespace videoeffects {

	// Scene compatibility (§3.1) was removed by DEC-021: a whitelist entry
	// applies to every scene using the effect. compatibleSceneIds stays in the
	// schema and is ignored.

	// §3.2 Pi metadata: preset piSafe override -> effect-level piSafe ->
	// Unknown (nullopt). Never returns true merely because both inputs are
	// absent — "Unknown must never become true" (DEC-016).
	std::optional<bool> resolvePiSafe(const KnowledgeEntry& preset, const EffectLevelKnowledge* effectDefault);

} // namespace videoeffects
