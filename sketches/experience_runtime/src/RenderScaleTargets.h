#pragma once

// All-or-nothing replacement of a scene's RGBA offscreen targets. GL thread, between frames.

#include "ofFbo.h"
#include "ofGraphics.h"
#include "ofLog.h"

#include <initializer_list>
#include <vector>

namespace renderscale {

// Builds a complete replacement for every target first and swaps only if all of them are usable. On false every
// target is untouched. The old and new sets exist together for the duration of the call (the memory peak).
// `failAtForTesting` >= 0 makes that target's allocation count as failed; no production caller passes it.
inline bool replaceTargets(std::initializer_list<ofFbo*> targets, int width, int height, int failAtForTesting = -1) {
	if (width <= 0 || height <= 0) return false;
	for (int i = 0; i < 16 && glGetError() != GL_NO_ERROR; ++i) {} // do not blame this allocation for an older error
	std::vector<ofFbo> next(targets.size());
	for (size_t i = 0; i < next.size(); ++i) {
		next[i].allocate(width, height, GL_RGBA);
		if (static_cast<int>(i) == failAtForTesting || !next[i].isAllocated() || glGetError() != GL_NO_ERROR) {
			ofLogError("RenderScale") << "target " << i << " at " << width << "x" << height << " could not be allocated; keeping the previous set";
			return false;
		}
		next[i].begin();
		ofClear(0, 0, 0, 255);
		next[i].end();
	}
	size_t i = 0;
	// Copy assignment (reference counted): ofFbo's move assignment in OF 0.12.1 drops the active draw buffer list.
	for (ofFbo* target : targets) *target = next[i++];
	return true;
}

} // namespace renderscale
