#pragma once

#include "MorphogenicEngine.h"

#include "RenderScaleProfiles.h"
#include "SceneContract.h"
#include "SceneQualityRegistry.h"
#include "SymbioticFrame.h"
#include "VideoPlaybackService.h"
#include "EffectActivityStatus.h"
#include "VideoEffectInstance.h"
#include "VideoEffectParameters.h"
#include "VideoEffectService.h"

#include "ofMesh.h"
#include "ofTexture.h"

#include <array>
#include <chrono>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// MorphogenicAtlasScene — live video fragments compete for rectangular territory while a PERSISTENT binary space
// partition evolves. Independent IEcopunkScene (not a Temporal Fields / Blueprint submode).
//
// All geometry, animation, modes, quality caps and telemetry live in MorphogenicEngine.h (OF-free, unit-tested).
// This adapter owns only: consuming the canonical shared video texture (read-only; NextMedia/PreviousMedia delegate to
// VideoPlaybackService), ONE preallocated indexed textured mesh for every video quad (a single draw call, the shared
// texture bound once), batched solid-panel and partition-line meshes, and the Specimen Archive overlay: contained
// widgets built from the existing hud:: graphics primitives (DataBar, TickRail, GraphicBlock, curated collage palette).
//
// No FBOs, no per-cell video players, no texture copies, no CPU readbacks, no history buffers, no shader effects.
// Every number drawn in a widget is derived from live geometry (leaf areas, strain); nothing decorative is numeric.
//
// Modes: cellular_respiration, territorial_competition, specimen_archive, continuous_flow, spatial_dislocation, chromatic_mutation, and the
// Spatial Deformation family: elastic_membrane, differential_growth, vascular_flow, tectonic_strain, morphogenic_lens
// (NextMode/PreviousMode/selectMode). The three mesh modes draw ONE conforming indexed mesh (MorphogenicMesh.h); the other two are rectangular.
// Dials (Tier C option port, as Mosaic/Shred): axis 0 = Metabolism, axis 1 = Complexity, 11 detents.
// Quality (adaptive::QualityTarget): normal / balanced / aggressive cap leaves (32/20/12) and overlay work; the
// elastic deformation and the three modes are identical on every tier. Registered unless
// EXPERIENCE_RUNTIME_MORPHO_TIERS=0. No hardware qualification stands behind these caps (desktop only).
class MorphogenicAtlasScene : public IEcopunkScene, public adaptive::QualityTarget {
public:
	static constexpr const char* kSceneId = "morphogenic-atlas";
	static constexpr int kNativeWidth = 1280;
	static constexpr int kNativeHeight = 720;
	static constexpr const char* kProfileNormal = "normal";
	static constexpr const char* kProfileBalanced = "balanced";
	static constexpr const char* kProfileAggressive = "aggressive";

	explicit MorphogenicAtlasScene(VideoPlaybackService& video);

	void setup(const SceneServices& services) override;
	void activate() override;
	void deactivate() override;
	void update(float dt) override;
	void drawToCurrentTarget() override;

	glm::ivec2 nativeRenderSize() const override { return glm::ivec2(kNativeWidth, kNativeHeight); }
	std::string sceneId() const override { return kSceneId; }
	std::string displayName() const override { return "MORPHOGENIC ATLAS"; }

	SceneHudStatus hudStatus() const override;
	SceneCapabilities capabilities() const override;
	bool executeCommand(SceneCommand command) override;
	bool selectMedia(const std::string& mediaId) override;
	std::vector<SceneModeDescriptor> modeCatalog() const override;
	bool selectMode(const std::string& modeId) override;
	// Axis 0 = Metabolism, axis 1 = Complexity; 11 detents (0..10 -> normalized 0..1), clamped.
	bool stepOption(int axisIndex, int delta) override;

	void reset() override;
	void shutdown() override;

	// adaptive::QualityTarget (runtime-internal, not part of IEcopunkScene).
	bool qualityTiersAvailable(std::string& whyNot) const override;
	std::string qualityCapabilityKey() const override { return std::string(); }
	std::string effectiveQualityProfile() const override { return morpho::tierId(engine_.tier()); }
	bool applyQualityProfile(const std::string& profileId) override;

	// Current HUD theme (pushed by the runtime each frame, like Blueprint / Seismograph). Archive widgets and panels use these;
	// until the first call they fall back to the curated collage palette.
	void setThemeColors(const ofColor& primary, const ofColor& secondary, const ofColor& accent, const ofColor& surface) {
		themed_ = true; thPrimary_ = primary; thSecondary_ = secondary; thAccent_ = accent; thSurface_ = surface;
	}

	// Verification only.
std::optional<videoeffects::EffectActivityStatus> currentEffectActivitySnapshot() const;
	const morpho::Engine& engineForTesting() const { return engine_; }
	morpho::Engine& engineForTesting() { return engine_; }
	int drawBatchesForTesting() const { return batches_; }

private:
	struct Snapshot { // refreshed at telemetryHz(tier), independently of per-frame geometry
		std::array<float, morpho::kMaxLeaves> areaFrac{};
		std::array<std::string, morpho::kMaxLeaves> label;
		std::array<bool, morpho::kMaxLeaves> showLabel{};
		std::array<int, morpho::kMaxLeaves> byArea{};
		float strain = 0, dominance = 0;
		uint32_t generation = 0, topology = 0;
	};
	struct Look { ofColor fg, p1, p2, bg, solidA, solidB; };
	Look look() const;
	void refreshSnapshot();
	void updateVideoMesh(const ofTexture* tex);
	void updateDeformMesh(const ofTexture* tex); // Spatial Deformation modes: one conforming indexed mesh, anchored UVs
	void drawDeformLines();
void drawFades(const ofTexture* tex);
	void drawMutations(const ofTexture* tex);
	void buildCandidates();
	void ensureEffect(const std::string& id);
	void refreshSlotEffects();
	void drawPanels();
	void drawLines();
	void drawLabels();
	void drawWidget(int leafIndex);
	const std::string& territoryMap() const;
	std::string modeText() const;

	VideoPlaybackService& video_;
	morpho::Engine engine_;
ofMesh videoMesh_, solidMesh_, lineMesh_, fadeMesh_, coverMesh_;
	// Chromatic Mutation: canonical shared effects only (the engine budgets slots; the scene maps each slot to one eligible effect id)
	videoeffects::VideoEffectService effects_;
	std::map<std::string, std::unique_ptr<videoeffects::VideoEffectInstance>> instances_;
	std::vector<std::string> candidates_;
	std::array<std::string, 2> slotEffect_;
	std::array<videoeffects::VideoEffectParameters, 2> slotParams_;
	std::array<uint32_t, 2> slotEpochSeen_{0, 0};
	bool desatOk_ = false; uint32_t choices_ = 0; float lastDt_ = 0.016f;
	ofTexture checker_;
	bool themed_ = false;
	ofColor thPrimary_, thSecondary_, thAccent_, thSurface_;
	bool useChecker_ = false, active_ = false, didSetup_ = false, didShutdown_ = false, haveFrame_ = false;
	std::string lastMediaId_;
	Snapshot snap_;
	int meshLeaves_ = -1, batches_ = 0;
	uint32_t deformVer_ = 0xFFFFFFFFu, deformUv_ = 0xFFFFFFFFu; int deformN_ = -1; bool deformFlip_ = false, usedDeform_ = false; float deformTexW_ = 0, deformTexH_ = 0;
	uint64_t seed_ = 20261209, reseeds_ = 0;
	float time_ = 0;
	// HUD territory map (schematic.v1), rebuilt at most ~15 Hz from the leaves being drawn.
	mutable symbio::Schematic territory_;
	mutable float territoryAt_ = -1.f;
	// Developer profiling (EXPERIENCE_RUNTIME_MORPHO_PROFILE=1): per-frame costs averaged and logged every 10 s.
	bool profile_ = false;
	// Developer capture (EXPERIENCE_RUNTIME_MORPHO_CAPTURE_DIR, off by default): saves the scene's own output every
	// EXPERIENCE_RUNTIME_MORPHO_CAPTURE_EVERY scene-seconds (a readback; evidence runs only, never steady state).
	std::string captureDir_; float captureEvery_ = 1.f, captureClock_ = 0; int captureCount_ = 0, captureMax_ = 600;
	std::array<float, 2048> frameMs_{}; int frameN_ = 0;
	double accUpdate_ = 0, accMesh_ = 0, accOverlay_ = 0, accDraw_ = 0; int accFrames_ = 0; float accClock_ = 0;
};
