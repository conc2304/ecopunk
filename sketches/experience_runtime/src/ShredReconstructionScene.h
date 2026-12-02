#pragma once

#include "ShredEngine.h"

#include "EffectActivityStatus.h"
#include "RenderScaleProfiles.h"
#include "SceneContract.h"
#include "SymbioticFrame.h"
#include "VideoEffectService.h"
#include "VideoPlaybackService.h"

#include "ofFbo.h"
#include "ofMesh.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// ShredReconstructionScene — a machine that keeps trying to rebuild the playing video from paper-shred-like
// fragments and never quite succeeds. Independent IEcopunkScene (NOT a Blueprint Emergence submode).
//
//   canonical VideoPlaybackService frame -> cover-fit srcFbo -> canonical `desaturate` (the default look)
//        -> fragments (batched meshes, GPU UV crops) ; up to TWO canonical non-default effects, each
//        rendered once into its own FBO and revealed only through <= 25% (conservative destination area) of fragments.
//
// All composition logic lives in ShredEngine.h (OF-free, unit-tested). This adapter owns only: canonical
// media/effect consumption, FBOs, and rendering.
//
// Authorities: media = RuntimeServices' VideoPlaybackService (read-only here; NextMedia/PreviousMedia delegate);
// effects = the shared VideoEffectService/knowledge base (own service instance, same pattern as
// SharedEffectsGalleryScene; no local catalog); effect activity = currentEffectActivitySnapshot() ->
// SceneManager's generic EffectActivitySource -> HudFrameData.effects.
//
// Modes: 13 (see ShredEngine.h modeSpecs()). NextMode (existing SceneCommand) steps modes; autonomous
// cycling runs with no GUI. The active mode's two dials are HUD selector rows (scene.shred.metric.c0/c1_*, data-only
// `shred-reconstruction` presentation profile), stepped via stepOption. There is no debug window or overlay. Regenerate = reseed.
//
// Desktop GL 2.1 validated only. Pi 3B+ not measured: EXPERIENCE_RUNTIME_SHRED_QUALITY=pi selects a Pi-safe
// profile (fewer fragments, 0.5 render scale, piSafe==true-only effects).
//
// Quality (adaptive::QualityTarget, RenderScaleProfiles.h): source, desaturation and both effect targets at 1280x720 /
// 960x540 / 640x360, live. Fragments, layout, random sequence, effect choice and timing, and output size do not change.
// Shader parameters expressed in pixels are scaled with the targets (applyPixelScale). Patterns built into a shader on
// the target's own pixel grid (scanlines pitch, dither blocks and matrix, 1 px edge neighbours) cannot be, and look coarser.
// Driven by the adaptive runtime only with EXPERIENCE_RUNTIME_SHRED_TIERS=1. The legacy ..._QUALITY=pi profile takes
// precedence: while it is set the scene refuses live profiles and leaves the effect parameters as before.
class ShredReconstructionScene : public IEcopunkScene, public adaptive::QualityTarget {
public:
	static constexpr const char* kSceneId = "shred-reconstruction";
	static constexpr int kNativeWidth = 1280;
	static constexpr int kNativeHeight = 720;

	explicit ShredReconstructionScene(VideoPlaybackService& video);

	void setup(const SceneServices& services) override;
	void activate() override;
	void deactivate() override;
	void update(float dt) override;
	void drawToCurrentTarget() override;

	glm::ivec2 nativeRenderSize() const override { return glm::ivec2(kNativeWidth, kNativeHeight); }
	std::string sceneId() const override { return kSceneId; }
	std::string displayName() const override { return "SHRED RECONSTRUCTION"; }

	SceneHudStatus hudStatus() const override;
	SceneCapabilities capabilities() const override;
	bool executeCommand(SceneCommand command) override;
	bool selectMedia(const std::string& mediaId) override;
	std::vector<SceneModeDescriptor> modeCatalog() const override;
	bool selectMode(const std::string& modeId) override;
	// Axis 0/1 = the ACTIVE mode's two dials, 11 detents (0..10 -> normalized 0..1), clamped. Same Tier C option port
	// (capabilities().optionAxes + stepOption) CRT Phosphor / FX Gallery / Raw Video use; no new command.
	bool stepOption(int axisIndex, int delta) override;

	void reset() override;
	void shutdown() override;

	// Canonical effect activity (SceneManager's EffectActivitySource). nullopt before setup / after shutdown;
	// present with EMPTY slots when no non-default effect is visible ("present, zero active").
	std::optional<videoeffects::EffectActivityStatus> currentEffectActivitySnapshot() const;

	// adaptive::QualityTarget (runtime-internal, not part of IEcopunkScene). One profile list for all modes; the key is
	// the mode ID so that a mode change cancels a pending request and restarts the load measurement.
	bool qualityTiersAvailable(std::string& whyNot) const override;
	std::string qualityCapabilityKey() const override;
	std::string effectiveQualityProfile() const override;
	bool applyQualityProfile(const std::string& profileId) override;

	// For a target `scale` times the authored size: scales the effect's pixel-unit parameters (the value already in
	// `params`, else the catalog default) so the pattern covers the same share of the picture. Sets nothing at scale 1 or for other effects.
	static void applyPixelScale(const videoeffects::VideoEffectDefinition& def, float scale, videoeffects::VideoEffectParameters& params);

	// Verification only (test/adaptive_desktop).
	glm::ivec2 targetSizeForTesting(int i) const;
	unsigned effectTextureForTesting(int slot) const { return effFbo_[slot].isAllocated() ? effFbo_[slot].getTexture().getTextureData().textureID : 0; }
	std::string effectDrawnForTesting(int slot) const { return effFboId_[slot]; }
	const std::vector<std::string>& candidatesForTesting() const { return candidates_; }
	const std::vector<std::string>& excludedForTesting() const { return excluded_; }
	void failTargetForTesting(int index) { failTarget_ = index; }
	shred::Engine& engineForTesting() { return engine_; }


private:
	void buildCandidates();
	void ensureEffect(const std::string& id);
	void renderSource(const ofTexture* tex);
	const videoeffects::VideoEffectParameters& settingsForSlot(int slot, const std::string& effectId);
	void drawFragments();

	VideoPlaybackService& video_;
	shred::Engine engine_;
	videoeffects::VideoEffectService effects_;
	std::map<std::string, std::unique_ptr<videoeffects::VideoEffectInstance>> instances_;
	std::vector<std::string> candidates_;
	std::vector<std::string> excluded_;
	bool pi_ = false;
	float renderScale_ = 1.f;
	int rw_ = kNativeWidth, rh_ = kNativeHeight; // source, desaturation and effect target size
	float pixelScale_ = 1.f; // applied to pixel-unit effect parameters; stays 1 under the legacy pi profile
	int failTarget_ = -1;    // test only
	bool logEffects_ = false; // EXPERIENCE_RUNTIME_SHRED_EFFECT_POOL diagnostic
	std::string loggedEffects_;

	ofFbo srcFbo_, desatFbo_, effFbo_[2];
	std::string effFboId_[2];
	// Whitelist/blacklist choice per effect slot, made when a slot takes an effect (DEC-021).
	std::string settingsId_[2];
	videoeffects::VideoEffectParameters settings_[2];
	uint64_t seed_ = 0, choices_ = 0;

	ofMesh mesh_;
	std::string lastMediaId_;
	// HUD fragment map (schematic.v1), rebuilt at most ~15 Hz from the fragments being drawn.
	const std::string& fragmentMap() const;
	mutable symbio::Schematic fragmentMap_;
	mutable float fragmentMapAt_ = -1.f;
	float time_ = 0, dt_ = 1.f / 60.f;
	bool active_ = false, didSetup_ = false, didShutdown_ = false, haveFrame_ = false, desatOk_ = false;
	uint64_t generation_ = 0;
};
