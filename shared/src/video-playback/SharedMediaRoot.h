#pragma once

#include "ofUtils.h"

#include <cstdlib>
#include <string>

// SharedMediaRoot — the one place that spells out where the canonical media
// library (assets/shared/media/, DEC-011) lives relative to a sketch.
//
// Every sketch builds to sketches/<name>/bin/, so its data root is
// sketches/<name>/bin/data/ and the repo root is four levels up. That holds on
// macOS (ofToDataPath resolves bin/data/ from inside the .app bundle), on
// Linux, and on the Pi: scripts/deploy.sh rsyncs the repo with the same
// layout and builds in place, so no platform-specific path is needed.
//
// Header-only and openFrameworks-only on purpose: sketches that exclude
// shared/src/video-playback% from their build (quadrant-crosshair,
// fragment-trail) or don't pull in shared/src at all (contour-portrait) can
// still include it by relative path. Call after ofApp setup has begun —
// ofToDataPath needs the data root openFrameworks sets at startup.
namespace ecopunk {

inline std::string sharedMediaRoot() {
	return ofToDataPath("../../../../assets/shared/media", true);
}

// The device-local asset tree (assets/local/): clips uploaded or imported on the Pi, their Blob presets,
// clip-activity curves and thumbnails. Same layout as assets/shared (media/, blob/, clip-activity/,
// thumbnails/). scripts/deploy.sh never sends, overwrites or deletes it, and nothing in git owns it, so a
// deployment and the device's own uploads cannot conflict. A clip here is catalogued as "local/<file>" (see
// VideoPlaybackService), which keeps its mediaId distinct from a deployed clip of the same file name.
// ECOPUNK_LOCAL_ASSETS relocates the tree (tests, dev).
inline std::string localAssetsRoot() {
	if (const char * e = std::getenv("ECOPUNK_LOCAL_ASSETS")) {
		if (*e != '\0') {
			return e;
		}
	}
	return ofToDataPath("../../../../assets/local", true);
}

inline std::string localMediaRoot() {
	return localAssetsRoot() + "/media";
}

} // namespace ecopunk
