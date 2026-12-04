#include "HudCompositorBridge.h"
#include "HudReactiveControlArt.h"

#include "ofLog.h"

#include <fstream>
#include <sstream>

void HudCompositorBridge::setup() {
	// The one and only canonical canvas size — see this class's header
	// comment for why no destRect/scale step is needed downstream.
	renderer_.setup(1280.0f, 720.0f);

	// Production behavior, not Validation Studio behavior: an invalid
	// binding is skipped + logged once, never rendered as a visible
	// BindingPlaceholder (HudWireframeRenderer::setStudioMode()'s own
	// doc comment) — studioMode_ defaults to false already, this call is
	// here only to make the choice explicit rather than implicit.
	renderer_.setStudioMode(false);
}

void HudCompositorBridge::update(float dt, const HudFrameData& frame) {
	// Scene epoch, frame freshness, and generation are all derived inside
	// this call from frame.sceneManager.activeSceneId /
	// frame.sceneFrame.frameNumber / frame.scene.semantic->timing.generation
	// respectively — see HudWireframeRenderer::update(float, const
	// HudFrameData&)'s own comment. This bridge adds no logic of its own.
	renderer_.update(dt, frame);
	// A hidden HUD cannot be edited: cancel (restore) rather than leave an invisible modal consuming input.
	if (!visible_ && renderer_.orbitUi().isOpen()) renderer_.orbitUi().cancel();
	refreshFocus(); // availability follows this frame's resolved controls
	refreshInteraction();
}

void HudCompositorBridge::refreshInteraction() {
	using hudpresent::HudInteractionPhase;
	// A row's focus is scene-specific context. When the intended row stops rendering but its region
	// still has rows (a mode with fewer controls), focus goes to the region's last row; when the whole
	// region is gone the navigator's usual "restore the intended control" must NOT bring focus back later.
	int region = 0, row = 0;
	if (focus_.intended() && hudpresent::parameterRowForFocusId(*focus_.intended(), region, row)
		&& !parameterRowAvailable(region, row)) {
		if (!interactiveRegionAvailable(region)
			|| !focus_.focusSlot(hudpresent::parameterRowFocusId(region, renderer_.interactiveRowCount(region) - 1))) {
			focus_.confirmFocus();
		}
		renderer_.setFocusedControl(focus_.focused());
	}
	const bool onRow = focus_.focused() && hudpresent::parameterRowForFocusId(*focus_.focused(), region, row);
	for (int i = 0; i < hudpresent::HudWireframeRenderer::kMaxInteractiveRegions; ++i) {
		HudInteractionPhase phase = HudInteractionPhase::Passive;
		if (renderer_.interactiveRegion(i)) phase = !interactiveRegionAvailable(i) ? HudInteractionPhase::Disabled
			: (onRow && region == i) ? HudInteractionPhase::Focused : HudInteractionPhase::Idle;
		renderer_.setInteraction(phase, onRow && region == i ? row : 0, i);
	}
}

void HudCompositorBridge::refreshFocus() {
	focus_.refresh([this](const std::string& regionId) {
		if (isOrbitFocusId(regionId)) { // observations: focusable once their regions are laid out and the HUD is shown
			return (hudpresent::kOrbitMetricSelectionEnabled && visible_ && renderer_.orbitObservationsPresent()) ? HudControlAvailability::Enabled : HudControlAvailability::Hidden;
		}
		if (regionId == hudpresent::HudWireframeRenderer::kBrightnessFocus) { // gauge: HUD shown
			return (visible_ && renderer_.brightnessGaugeAvailable()) ? HudControlAvailability::Enabled : HudControlAvailability::Hidden;
		}
		if (int region = 0, row = 0; hudpresent::parameterRowForFocusId(regionId, region, row)) {
			return parameterRowAvailable(region, row) ? HudControlAvailability::Enabled : HudControlAvailability::Hidden;
		}
		if (hudpresent::isSelectorRegionId(regionId) && !visible_) return HudControlAvailability::Hidden; // never edit unseen
		const std::optional<bool> enabled = renderer_.controlEnabled(regionId);
		if (!enabled) return HudControlAvailability::Hidden;
		return *enabled ? HudControlAvailability::Enabled : HudControlAvailability::Disabled;
	});
	renderer_.setFocusedControl(focus_.focused());
}

bool HudCompositorBridge::stepFocus(int delta) {
	const bool moved = focus_.step(delta);
	renderer_.setFocusedControl(focus_.focused());
	refreshInteraction(); // the row chevrons follow focus in this frame
	return moved;
}

bool HudCompositorBridge::openOrbitEditorForFocus() {
	const auto& f = focus_.focused();
	if (!f || !isOrbitFocusId(*f) || !focus_.activationTarget()) return false;
	renderer_.orbitUi().open(*f == hudpresent::HudWireframeRenderer::kOrbitFocusA ? hudpresent::OrbitObs::A : hudpresent::OrbitObs::B);
	return renderer_.orbitUi().isOpen();
}

bool HudCompositorBridge::orbitEditorStep(int delta) {
	if (!renderer_.orbitUi().isOpen()) return false;
	renderer_.orbitUi().step(delta);
	return true;
}

bool HudCompositorBridge::orbitEditorActivate() {
	if (!renderer_.orbitUi().isOpen()) return false;
	return renderer_.orbitUi().activate() == hudpresent::OrbitConfigEditor::Result::Committed;
}

bool HudCompositorBridge::orbitEditorBack() {
	return renderer_.orbitUi().cancel() == hudpresent::OrbitConfigEditor::Result::Cancelled;
}

void HudCompositorBridge::draw() const {
	drawCallCount_++;
	if (!visible_) return;
	renderer_.draw();
}

void HudCompositorBridge::configureSkins(const HudAssetPaths& paths,
	const hudskin::SkinManifestValidationPolicy& expectedBlueprint) {
	hudskin::SkinLoaderConfig config;
	config.skinsRoot = paths.skinsRoot;
	config.expectedBlueprint = expectedBlueprint;
	const ofRectangle b = renderer_.pixelBoundsFor(hudpresent::reactive::kSceneNextRegionId);
	const auto sprite = hudpresent::reactive::pressedSpriteRect(b.x, b.y, b.width, b.height);
	config.pressedSpriteWidth = static_cast<uint32_t>(sprite.width);
	config.pressedSpriteHeight = static_cast<uint32_t>(sprite.height);
	// Shared button faces: control region + 4 px bleed per side. Every
	// utility control is the same square, so one size serves both.
	const ofRectangle ctl = renderer_.pixelBoundsFor("controls.fullscreen");
	const auto face = hudpresent::reactive::buttonFaceRect(ctl.x, ctl.y, ctl.width, ctl.height);
	config.buttonFaceWidth = static_cast<uint32_t>(face.width);
	config.buttonFaceHeight = static_cast<uint32_t>(face.height);
	skinLoader_.configure(std::move(config));
}


hudskin::SkinLoadOutcome HudCompositorBridge::requestSkin(const std::string& selection) {
	// The renderer keeps drawing the currently active shell (or wireframe)
	// throughout: the request is synchronous and nothing is drawn mid-call,
	// and the loader only releases the previous texture AFTER the candidate
	// is fully staged — syncShellTexture() then repoints the renderer before
	// the next draw.
	hudskin::SkinLoadOutcome outcome = skinLoader_.requestSkin(selection);
	syncShellTexture();

	const std::string active = outcome.activeSkinIdAfter ? *outcome.activeSkinIdAfter : std::string("none (wireframe)");
	for (const auto& d : outcome.optionalDiagnostics) {
		ofLogWarning("HudSkin") << "optional asset '" << d.asset << "' not used (nonfatal) at " << hudskin::stageName(d.stage)
			<< " [" << d.code << "]: " << d.detail;
	}
	if (outcome.activated) {
		ofLogNotice("HudSkin") << "optional controls/button faces: " << outcome.buttonFacesLoaded << "/3 loaded (idle, focused, active)";
		ofLogNotice("HudSkin") << "optional " << hudpresent::reactive::kSceneNextPressedPath << ": "
			<< (outcome.sceneNextPressedLoaded ? "loaded" : outcome.optionalDiagnostics.empty() ? "absent" : "invalid (fallback)");
		ofLogNotice("HudSkin") << "activated '" << selection << "'"
			<< (outcome.releasedPrevious ? " (previous skin released)" : "")
			<< "; peak GPU " << outcome.peakGpuBytesDuringRequest << " B, steady " << skinLoader_.steadyGpuBytes() << " B";
	} else {
		ofLogWarning("HudSkin") << "rejected '" << selection << "' at stage " << hudskin::stageName(outcome.stage)
			<< " [" << outcome.code << "]" << (outcome.asset.empty() ? "" : " asset=" + outcome.asset)
			<< ": " << outcome.detail << "; active: " << active
			<< (outcome.retainedPreviousActive ? " (retained)" : "");
	}
	return outcome;
}

void HudCompositorBridge::shutdownSkins() {
	renderer_.setShellTexture(nullptr); // stop referencing before release
	renderer_.setPressedArtwork(hudpresent::reactive::kSceneNextRegionId, nullptr);
	renderer_.setButtonFaces(nullptr, nullptr, nullptr);
	skinLoader_.shutdown();
}

HudCompositorBridge::LayoutOutcome HudCompositorBridge::requestLayoutProfile(const std::string& selection, const std::string& profilesRoot) {
	LayoutOutcome out;
	out.profileId = layoutProfileId_;
	const bool isPath = selection.find('/') != std::string::npos || (selection.size() > 5 && selection.compare(selection.size() - 5, 5, ".json") == 0);
	if (!isPath && !hudpresent::isValidLayoutProfileId(selection)) {
		out.errors.push_back("LAYOUT_BAD_SELECTION: '" + selection + "' is neither a valid profile id nor a .json path");
	} else {
		const std::string path = isPath ? selection : profilesRoot + "/" + selection + ".json";
		std::ifstream in(path, std::ios::binary);
		if (!in) {
			out.errors.push_back("LAYOUT_UNREADABLE: cannot read " + path);
		} else {
			std::stringstream ss;
			ss << in.rdbuf();
			hudpresent::HudLayoutParseResult parsed = hudpresent::parseLayoutProfile(ss.str(), renderer_.regionCatalog());
			if (!parsed.ok) {
				out.errors = parsed.errors;
			} else {
				// Fully validated: one atomic whole-map replacement, then the shell policy follows.
				renderer_.setPlacementOverrides(parsed.profile.placementMap());
				layoutProfileId_ = parsed.profile.isCanonical() ? std::string() : parsed.profile.profileId;
				layoutAllowsShell_ = parsed.profile.isCanonical() || parsed.profile.shell == hudpresent::LayoutShellPolicy::Canonical;
				syncShellTexture();
				out.applied = true;
				out.profileId = layoutProfileId_;
				ofLogNotice("HudLayout") << "applied profile '" << parsed.profile.profileId << "' (" << parsed.profile.placements.size()
					<< " placements, shell " << (layoutAllowsShell_ ? "allowed" : "suppressed: canonical art does not fit a custom arrangement") << ")";
				if (!parsed.profile.isCanonical() && layoutAllowsShell_)
					ofLogWarning("HudLayout") << "profile declares artwork.shell=canonical: the baked shell is NOT authored for this arrangement";
			}
		}
	}
	for (const auto& e : out.errors) ofLogWarning("HudLayout") << "rejected '" << selection << "': " << e;
	if (!out.applied) ofLogWarning("HudLayout") << "keeping " << (layoutProfileId_.empty() ? "the canonical layout" : "profile '" + layoutProfileId_ + "'");
	return out;
}

void HudCompositorBridge::clearLayoutProfile() {
	renderer_.clearPlacementOverrides();
	layoutProfileId_.clear();
	layoutAllowsShell_ = true;
	syncShellTexture();
}

void HudCompositorBridge::syncShellTexture() {
	const auto& active = skinLoader_.active();
	// A skin's shell is baked at canonical positions: it is drawn only when the layout allows it.
	renderer_.setShellTexture(active && layoutAllowsShell_ ? skinBackend_.texture(active->handle) : nullptr);
	// Reactive Control Artwork v0.1: the optional pressed face follows the
	// active skin exactly — a replacement without it, or a failed load of it,
	// clears the pointer (the previous texture was released with its skin).
	const ofTexture* pressed = (active && active->sceneNextPressed)
		? skinBackend_.texture(active->sceneNextPressed->handle) : nullptr;
	renderer_.setPressedArtwork(hudpresent::reactive::kSceneNextRegionId, pressed);
	auto faceTex = [&](const std::optional<hudskin::OptionalSkinImage>& img) -> const ofTexture* {
		return (active && img) ? skinBackend_.texture(img->handle) : nullptr;
	};
	renderer_.setButtonFaces(active ? faceTex(active->buttonIdle) : nullptr, active ? faceTex(active->buttonFocused) : nullptr,
		active ? faceTex(active->buttonActive) : nullptr);
}
