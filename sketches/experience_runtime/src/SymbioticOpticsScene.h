#pragma once

#include "SceneContract.h"
#include "SceneQualityRegistry.h"
#include "SymbioticDirector.h"
#include "SymbioticRenderer.h"
#include "VideoPlaybackService.h"

#include <cstdint>
#include <string>

// SymbioticOpticsScene - five optical compositions of the one shared video, as an IEcopunkScene: Basic Mirror,
// Mechanical Iris, Symmetry Lattice, Reflection Hinge and Reflection Strata.
// Consumes ONLY the runtime's canonical VideoPlaybackService texture (NextMedia/PreviousMedia delegate to it).
// Registered unconditionally in the Production roster, above the Shared Effects Gallery / Raw Video tail.
//
// Rendering: every mode describes its frame as textured triangles (shared/src/symbiotic-optics); one draw call
// into the runtime's current target. No FBO, readback, history or extra decoder.
//
// Modes: SceneCommand::NextMode / PreviousMode / selectMode (the runtime's modeAutoCycle schedules them; the
// scene never self-cycles). Parameters are kept per mode for the life of the process, as in the other scenes.
// HUD: the active mode's controls are the two Tier-C option rows (a row that does not apply publishes no metrics,
// so it is not shown and stepOption refuses it); primary telemetry is the generic "schematic.v1" variant, built
// from the composition being rendered. Effects: none (HudFrameData.effects = nullopt).
// Quality (adaptive::QualityTarget): "original" | "balanced" | "aggressive". Basic Mirror, Symmetry Lattice, Reflection Hinge
// and Reflection Strata have the original path only (one batched draw; no measured saving to trade); Mechanical Iris
// shows 2 / 1 / 0 satellite apertures.
// Hardware (ROCK Pi, Raspberry Pi) NOT measured.
class SymbioticOpticsScene : public IEcopunkScene, public adaptive::QualityTarget {
public:
	static constexpr const char* kProfileOriginal = "original";
	static constexpr const char* kProfileBalanced = "balanced";
	static constexpr const char* kProfileAggressive = "aggressive";

	static constexpr const char* kSceneId = "symbiotic-optics";
	static constexpr int kNativeWidth = 1280;
	static constexpr int kNativeHeight = 720;
	static constexpr float kSchematicInterval = 1.f / 15.f; // HUD schematic refresh while animating

	explicit SymbioticOpticsScene(VideoPlaybackService& video);

	void setup(const SceneServices& services) override;
	void activate() override;
	void deactivate() override;
	void update(float dt) override;
	void drawToCurrentTarget() override;

	glm::ivec2 nativeRenderSize() const override { return glm::ivec2(kNativeWidth, kNativeHeight); }
	std::string sceneId() const override { return kSceneId; }
	std::string displayName() const override { return "SYMBIOTIC OPTICS"; }

	SceneHudStatus hudStatus() const override;
	SceneCapabilities capabilities() const override;
	bool executeCommand(SceneCommand command) override;
	// Axis 0/1 = the ACTIVE mode's two controls; clamped (no wrap). False for an inapplicable control.
	bool stepOption(int axisIndex, int delta) override;
	std::vector<SceneModeDescriptor> modeCatalog() const override;
	bool selectMode(const std::string& modeId) override;
	bool selectMedia(const std::string& mediaId) override;

	void reset() override;
	void shutdown() override;

	bool qualityTiersAvailable(std::string& whyNot) const override;
	std::string qualityCapabilityKey() const override; // catalog ID of the composition being rendered
	std::string effectiveQualityProfile() const override;
	bool applyQualityProfile(const std::string& profileId) override;

	// Verification only.
	symbio::Director& directorForTesting() { return director_; }
	const symbio::Renderer::Stats& renderStatsForTesting() const { return renderer_.lastStats(); }

private:
	void refreshSchematic();

	VideoPlaybackService& video_; // not owned
	symbio::Director director_;
	symbio::Frame frame_;
	symbio::Renderer renderer_;
	symbio::Schematic schematic_;
	std::string requestedProfile_ = kProfileOriginal; // survives mode changes and reactivation
	uint64_t generation_ = 0;
	float time_ = 0.f, schematicAge_ = 0.f;
	bool active_ = false, didSetup_ = false, didShutdown_ = false, haveFrame_ = false, shaderOk_ = false;
};
