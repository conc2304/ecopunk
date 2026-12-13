#pragma once

#include "FragmentEchoRenderer.h"
#include "SceneContract.h"
#include "SpatialFragmentationRenderer.h"
#include "SymbioticFrame.h"
#include "VideoEffectService.h"
#include "VideoPlaybackService.h"

#include "ofFbo.h"

#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

// SpatialFragmentationScene - the "Spatial Fragmentation" family as ONE scene with a mode list (SceneCommand::NextMode /
// PreviousMode, the HUD mode catalog), the same way Optical Lens lists its compositions. Independent scene: consumes ONLY the
// runtime's canonical VideoPlaybackService texture (currentTexture()).
//
// Modes (index order = NextMode order):
//   GRID: <pattern>   10 modes. Grid Displacement: a stationary grid of SQUARE cells; each cell shows the live video sampled at its own
//                     animated offset (cells never move/rotate/scale; every pixel of a cell gets the same UV shift). Patterns: coherent
//                     noise (default), unstructured noise, traveling wave, cross waves, radial, row slip, column slip, spiral, checker, stepped.
//                     Dials: STRENGTH, TILE, SPEED, COHERENCE, TONE (colour / mono / mono by displacement / negative by displacement).
//   ECHO: <preset>     9 modes. Fragment Echo (shared/src/spatial-fragmentation/FragmentEcho.h): wave-driven rectangular clones of the live
//                     frame over the base image, merged-grid subdivisions, selective regional inversion (step or fade), regional mono,
//                     bounded secondary clones; one batched mesh. Dials: INVERT, FADE, TONE (mono scope), CHILDREN.
//   FX: <effect>       one mode per curated SHARED video effect (shared/src/video-effects, via VideoEffectService - this scene owns no shader
//                     source for them): the live frame is run through the canonical effect once into a scene FBO and Fragment Echo
//                     samples it - by default the CLONES show the effected video over the natural base, or the reverse, or both.
//                     Dials: SCOPE, AMOUNT (the effect's main canonical parameter, narrowed to a curated range), INVERT, FADE.
//                     Only single-pass, safeForAutomaticSelection, piSafe-not-false effects are admitted (same rule as the FX Gallery).
// Regenerate reseeds. Dials persist across modes of the same family; an ECHO/FX mode change restarts a fresh deterministic run.
// HUD: the active mode's dials as selector rows (Tier-C option port + scene.spatfrag.metric.c<N>_label|value|pos, profile
// "spatial-fragmentation" in the shared selector group) and a live schematic in the primary-state slot: the displacement field (arrows
// on a coarse grid) or the fragments (source -> destination arrows, inverted regions).
// Adaptive quality: none registered (see the Fragment Echo report: CPU cost is microseconds, GPU cost unmeasured on the Pi).
// Desktop GL 2.1 / GLSL 1.20; Pi/GLES2 UNTESTED.
class SpatialFragmentationScene : public IEcopunkScene {
public:
	static constexpr const char* kSceneId = "spatial-fragmentation";
	static constexpr int kNativeWidth = 1280;
	static constexpr int kNativeHeight = 720;
	static constexpr uint32_t kDefaultSeed = 20261211u;
	static constexpr int kMaxDials = 5;

	explicit SpatialFragmentationScene(VideoPlaybackService& video);

	void setup(const SceneServices& services) override;
	void activate() override;
	void deactivate() override;
	void update(float dt) override;
	void drawToCurrentTarget() override;

	glm::ivec2 nativeRenderSize() const override { return glm::ivec2(kNativeWidth, kNativeHeight); }
	std::string sceneId() const override { return kSceneId; }
	std::string displayName() const override { return "SPATIAL FRAGMENTATION"; }

	SceneHudStatus hudStatus() const override;
	SceneCapabilities capabilities() const override;
	bool executeCommand(SceneCommand command) override;
	bool selectMedia(const std::string& mediaId) override;
	std::vector<SceneModeDescriptor> modeCatalog() const override;
	bool selectMode(const std::string& modeId) override;
	bool stepOption(int axisIndex, int delta) override;

	void reset() override;
	void shutdown() override;

	enum class Family { Grid, Echo, Fx, Hybrid };
	int modeCount() const;
	int modeIndexForTesting() const { return mode_; }
	Family modeFamilyForTesting() const { return family(mode_); }
	const spatfrag::Dials& dialsForTesting() const { return dials_; }
	const fragecho::Engine& echoForTesting() const { return echo_; }
	int fxModeCountForTesting() const { return int(fx_.size()); }

private:
	struct FxEntry {
		std::string effectId, title, mainParam;
		float minV = 0.f, maxV = 1.f;
		std::vector<std::pair<std::string, float>> fixed;
	};
	struct Dial { std::string label, value; int detent = 0, count = 0; };

	Family family(int mode) const;
	int familyIndex(int mode) const;
	const FxEntry& curFx() const { return fx_[size_t(std::clamp(fxSel_, 0, int(fx_.size()) - 1))]; }
	std::string modeKey(int mode) const;
	std::string modeTitle(int mode) const;
	int dialCount() const;
	Dial dial(int axis) const;
	void setMode(int mode);
	void reseed(uint32_t seed);
	void buildFxRoster();
	bool ensureFx(const std::string& effectId);
	void allocFbos();
	void renderCoverFit(const ofTexture& video);
	void runEffect(const FxEntry& e, const ofTexture& in, const videoeffects::VideoEffectParameters& params);
	void buildFxParams(const FxEntry& e, float amount, videoeffects::VideoEffectParameters& out);
	int findFx(const char* title) const;
	void applyFxParams();
	void drawFx(const ofTexture& video);
	void updateHybrid();
	void drawHybrid(const ofTexture& video);
	const std::string& schematic() const;
	void logEchoStats();

	VideoPlaybackService& video_; // not owned
	spatfrag::SpatialFragmentationRenderer renderer_;
	fragecho::FragmentEchoRenderer echoRenderer_;
	fragecho::Engine echo_;
	std::vector<fragecho::RenderRegion> echoRegions_;
	spatfrag::Dials dials_;
	spatfrag::RenderParams params_;
	uint32_t seed_ = kDefaultSeed;
	uint64_t generation_ = 0;
	int mode_ = 1; // GRID: coherent noise (the default pattern)
	float time_ = 0.f;

	// FX family
	videoeffects::VideoEffectService effects_;
	std::vector<FxEntry> fx_;
	std::vector<std::string> fxExcluded_;
	std::map<std::string, std::unique_ptr<videoeffects::VideoEffectInstance>> instances_;
	std::set<std::string> failed_;
	videoeffects::VideoEffectParameters fxParams_;
	ofFbo srcFbo_, effFbo_; // allocated on first FX frame; reused (never reallocated per frame)
	// Hybrid family: a drifting composition of grid + echo + shared effect
	struct HybridState {
		int mov = 0, base = 0, clone = 0, fxIdx = -1;
		float e = 1.f, period = 30.f;
		bool pinned = false, fxOnGrid = false, fxUsed = false, needGrid = false;
		spatfrag::Dials dials;
	};
	HybridState hyb_;
	int hybPhase_ = -1, hybSel_ = 0; // hybSel_: 0 AUTO, 1..8 pinned movement
	float hybDrift_ = 0.6f, hybIntensity_ = 0.5f;
	videoeffects::VideoEffectParameters hybFxParams_;
	ofFbo gridFbo_;
	int fxSel_ = 0; // selected shared effect (the EFFECT dial)
	float fxAmount_ = 0.5f;
	int fxScope_ = 0; // 0 clones, 1 base, 2 all
	float dt_ = 1.f / 30.f;
	bool fxReady_ = false;

	// verification only
	bool echoStats_ = false;
	double echoBuildUsSum_ = 0.0, echoBuildUsMax_ = 0.0; int echoFrames_ = 0, echoMaxRegions_ = 0, echoMaxFrags_ = 0; float echoStatAt_ = 0.f;

	// HUD schematic, rebuilt at most ~15 Hz
	mutable symbio::Schematic schematic_;
	mutable float schematicAt_ = -1.f;

	bool active_ = false, didSetup_ = false, didShutdown_ = false, haveFrame_ = false, shaderOk_ = false, echoShaderOk_ = false;
};
