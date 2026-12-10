#pragma once

#include "SceneContract.h"
#include "SymbioticFrame.h"
#include "SeismographEngine.h"
#include "VideoPlaybackService.h"

#include <string>

// TemporalSeismographScene - production adapter for the Temporal Seismograph (shared tseis::Engine, also used by
// sketches/temporal-seismograph). Distinct from temporal-fields; it does not touch that scene.
//
// Media: consumes ONLY the canonical VideoPlaybackService (currentTexture / currentPixels / isFrameNew /
// status().positionSeconds); NextMedia/PreviousMedia delegate to it. No second player.
// Resources: one 256 x 720 RGBA history FBO (720 KiB), allocated in setup(), released in deactivate()/shutdown().
// Capture and analysis run only while active. Controls: NextMedia, PreviousMedia, NextMode (cycles the five modes:
// LINE / ZIGZAG / HORIZONTAL / DUAL FALL / RADIAL) plus two option axes SAMPLE and TIME shown as selector rows in
// universal.effect_summary. History is continuous: no reset on media change, loop, mode or parameter change.
// Reset restores default mode/parameters (the record is kept) and is honored but not advertised.
class TemporalSeismographScene : public IEcopunkScene {
public:
	static constexpr const char* kSceneId = "temporal-seismograph";
	static constexpr int kNativeWidth = 1280;
	static constexpr int kNativeHeight = 720;

	explicit TemporalSeismographScene(VideoPlaybackService& video) : video_(video) {}

	void setup(const SceneServices& services) override;
	void activate() override;
	void deactivate() override;
	void update(float dt) override;
	void drawToCurrentTarget() override;

	glm::ivec2 nativeRenderSize() const override { return glm::ivec2(kNativeWidth, kNativeHeight); }
	std::string sceneId() const override { return kSceneId; }
	std::string displayName() const override { return "SEISMOGRAPH"; }

	SceneHudStatus hudStatus() const override;
	SceneCapabilities capabilities() const override;
	bool executeCommand(SceneCommand command) override;
	bool selectMedia(const std::string& mediaId) override;
	std::vector<SceneModeDescriptor> modeCatalog() const override;
	bool selectMode(const std::string& modeId) override;
	// Axis 0 = SAMPLE (gate position in the source), axis 1 = TIME (history window); wraps. Never resets history.
	bool stepOption(int axisIndex, int delta) override;
	// Not part of IEcopunkScene (frozen): ExperienceRuntime calls this on its own instance each frame.
	void setThemeColors(const ofColor& primary, const ofColor& secondary, const ofColor& accent);
	void reset() override;
	void shutdown() override;


private:
	// HUD history strip (schematic.wide.v1): the recorded activity over the history window, newest at right, with
	// event ticks along the bottom.
	const std::string& historyStrip(const char* word) const;
	mutable symbio::Schematic strip_;
	mutable float stripAt_ = -1.f;
	tseis::MediaIn mediaIn() const;

	VideoPlaybackService& video_; // not owned: RuntimeServices' canonical instance
	tseis::Engine engine_;
	bool didSetup_ = false, didShutdown_ = false, active_ = false;
	float activeSeconds_ = 0.f;
	uint64_t generation_ = 0;
};
