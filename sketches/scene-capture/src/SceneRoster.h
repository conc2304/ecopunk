#pragma once

// SceneRoster: every production scene, constructed the way ExperienceRuntime constructs them (each one bound to the
// single Shared Video service), in the same ring order. This is the ONE place a new scene is added for thumbnails:
// add it here (in registry order, above the Shared Effects Gallery and Raw Video), then run
//   python3 sketches/scene-capture/sync-sources.py
// `thumbnails.py verify` compares this list with ExperienceRuntime's registrations and reports any difference.

#include "SceneContract.h"
#include "VideoPlaybackService.h"

#include <memory>
#include <vector>

class QuadrantProductionScene;
class TemporalProductionScene;

class SceneRoster {
public:
	explicit SceneRoster(VideoPlaybackService& video);
	~SceneRoster();

	// Registry order (the NextScene ring).
	const std::vector<IEcopunkScene*>& scenes() const { return scenes_; }

	// What ExperienceRuntime does around the scene interface, outside it (see ExperienceRuntime.cpp).
	void beforeSetup(IEcopunkScene& scene);   // Temporal: prepare its immutable ambient textures once
	void beforeFrame(IEcopunkScene& scene);   // Quadrant: re-apply the installation ENERGY default every frame

private:
	std::vector<std::unique_ptr<IEcopunkScene>> owned_;
	std::vector<IEcopunkScene*> scenes_;
	TemporalProductionScene* temporal_ = nullptr;
	QuadrantProductionScene* quadrant_ = nullptr;
};
