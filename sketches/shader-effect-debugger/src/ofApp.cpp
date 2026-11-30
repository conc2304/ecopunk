#include "ofApp.h"
#include "../../../shared/src/video-playback/SharedMediaRoot.h"
#include "EffectKnowledgePack.h"
#include "SharedEffectKnowledge.h"
#include "EffectPresetId.h"
#include "KnowledgePackSelfTest.h"
#include "MotionExtractionEffect.h"
#include <algorithm>

using namespace videoeffects;

namespace {
	// The canonical authored pack (DEC-016), relative to bin/data.
	const std::string kSharedPackPath = "../../../../assets/shared/video-effects/knowledge/effect-knowledge-pack.json";
	// Present once this working copy has been merged into the shared pack.
	const std::string kSyncMarkerPath = "knowledge/.synced-with-pack";
}

namespace {
	constexpr float kToastDuration = 2.0f;
}

void ofApp::setup() {
	ofSetWindowTitle("shader-effect-debugger");
	ofBackground(10, 10, 12);
	ofSetVerticalSync(true);
	ofEnableAlphaBlending();
	// Shared effect shaders sample sampler2D with normalized coords, so the
	// video texture must be GL_TEXTURE_2D (set before any video loads).
	ofDisableArbTex();

	VideoEffectServiceConfig config;
	config.knowledgePackPath = ""; // this app authors the pack, so it needs a writable store
	service.setup(config);
	ofLogNotice("ofApp") << "registered effects: " << service.registry().allIds().size();

	for (const auto & id : service.registry().allIds()) {
		const VideoEffectDefinition * def = service.getDefinition(id);
		if (def != nullptr && def->debuggerAvailable) {
			effectIds.push_back(id);
		}
	}

	// Engineering Session 2 acceptance criterion: prove the debugger's
	// export path and the shared import path round-trip real knowledge
	// without semantic loss, using the real registered catalog to exercise
	// unknown-effect-id rejection. Runs unconditionally at startup (not
	// gated behind a keypress) so this is provable from a console log
	// without GUI interaction — see KnowledgePackSelfTest.h.
	runKnowledgePackRoundTripSelfTest(service.registry().allIds());

	syncWithSharedPack();

	scanMediaFiles();
	if (!videoFiles.empty()) {
		loadVideo(0);
	} else {
		ofLogWarning("ofApp") << "no media found in assets/shared/media/ — drop .mp4 clips there to preview effects against real footage";
	}

	gui.setup("Shader Effect Debugger");
	globalGroup.setName("Global");
	globalGroup.add(pEvolutionEnabled);
	globalGroup.add(pDriftEnabled);
	globalGroup.add(pSeed);

	if (!effectIds.empty()) {
		switchToEffect(0);
	} else {
		ofLogError("ofApp") << "no effects registered — nothing to preview";
	}

}

// ----------------------------------------------------------------- video ----

void ofApp::scanMediaFiles() {
	videoFiles.clear();
	ofDirectory dir(ecopunk::sharedMediaRoot());
	if (!dir.exists()) return;
	dir.allowExt("mp4");
	dir.allowExt("mov");
	dir.listDir();
	for (size_t i = 0; i < dir.size(); ++i) {
		videoFiles.push_back(dir.getPath(i));
	}
}

void ofApp::loadVideo(int index) {
	if (videoFiles.empty()) return;
	index = ((index % static_cast<int>(videoFiles.size())) + static_cast<int>(videoFiles.size())) % static_cast<int>(videoFiles.size());
	currentVideoIndex = index;
	video.load(videoFiles[index]);
	video.play();
	videoPaused = false;
	showToast("Video: " + ofFilePath::getFileName(videoFiles[index]));
}

void ofApp::nextVideo() {
	if (videoFiles.empty()) return;
	loadVideo(currentVideoIndex + 1);
}

void ofApp::prevVideo() {
	if (videoFiles.empty()) return;
	loadVideo(currentVideoIndex - 1);
}

void ofApp::togglePausePlay() {
	videoPaused = !videoPaused;
	video.setPaused(videoPaused);
}

// ---------------------------------------------------------------- effects ----

VideoEffectParameters ofApp::defaultParamsForCurrent() const {
	VideoEffectParameters result;
	if (currentEffectIndex < 0 || currentEffectIndex >= static_cast<int>(effectIds.size())) return result;
	const VideoEffectDefinition * def = service.getDefinition(effectIds[currentEffectIndex]);
	if (def == nullptr) return result;
	for (const auto & p : def->params) {
		result.set(p.id, p.defaultValue);
	}
	return result;
}

void ofApp::switchToEffect(int index) {
	if (effectIds.empty()) return;
	index = ((index % static_cast<int>(effectIds.size())) + static_cast<int>(effectIds.size())) % static_cast<int>(effectIds.size());

	// Skip ids that fail to instantiate (e.g. a shader failed to compile) —
	// try the whole ring once before giving up, so one broken effect doesn't
	// strand the debugger.
	for (int attempts = 0; attempts < static_cast<int>(effectIds.size()); ++attempts) {
		auto instance = service.createInstance(effectIds[index]);
		if (instance) {
			currentEffectIndex = index;
			currentInstance = std::move(instance);
			auxMotionExtraction.reset();
			if (effectIds[index] == "motion_composite") {
				auxMotionExtraction = service.createInstance("motion_extraction");
			}
			browseIndex = -1;
			rebuildEffectGui();
			resetCurrentToDefaults();
			const VideoEffectDefinition * def = service.getDefinition(effectIds[index]);
			if (def != nullptr) {
				evolution.reset(*def, currentRenderParams);
				PatternDriftConfig driftConfig;
				driftConfig.enabled = pDriftEnabled.get();
				drift.setup(*def, driftConfig);
			}
			showToast("Effect: " + effectIds[index]);
			return;
		}
		ofLogError("ofApp") << "failed to create instance for effect: " << effectIds[index] << " — skipping";
		index = (index + 1) % static_cast<int>(effectIds.size());
	}

	ofLogError("ofApp") << "every registered effect failed to instantiate";
	currentInstance.reset();
}

void ofApp::nextEffect() { switchToEffect(currentEffectIndex + 1); }
void ofApp::prevEffect() { switchToEffect(currentEffectIndex - 1); }

void ofApp::rebuildEffectGui() {
	// Clear + rebuild rather than swap in place — no addListener() is used
	// anywhere in this class (values are pulled each frame in
	// pullGuiIntoCurrentParams() instead), so there is nothing that can dangle
	// when the old ofParameter storage is destroyed here.
	guiFloatParams.clear();
	guiIntParams.clear();
	guiBoolParams.clear();
	effectParamGroup = ofParameterGroup();
	// Rebuild the whole panel: gui.add() creates a new widget section each time
	// and clearing the parameter group does not remove the old one.
	gui.clear();
	gui.add(globalGroup);

	if (currentEffectIndex < 0) return;
	const VideoEffectDefinition * def = service.getDefinition(effectIds[currentEffectIndex]);
	if (def == nullptr) return;

	effectParamGroup.setName(def->displayName.empty() ? def->id : def->displayName);

	for (const auto & schema : def->params) {
		if (!schema.visibleInDebugger) continue;
		switch (schema.type) {
			case VideoEffectParameterType::Float: {
				auto entry = std::make_shared<GuiFloatParam>();
				entry->id = schema.id;
				entry->param.set(schema.label.empty() ? schema.id : schema.label, asFloat(schema.defaultValue), asFloat(schema.hardMin), asFloat(schema.hardMax));
				guiFloatParams.push_back(entry);
				effectParamGroup.add(entry->param);
				break;
			}
			case VideoEffectParameterType::Int: {
				auto entry = std::make_shared<GuiIntParam>();
				entry->id = schema.id;
				entry->param.set(schema.label.empty() ? schema.id : schema.label, asInt(schema.defaultValue), asInt(schema.hardMin), asInt(schema.hardMax));
				guiIntParams.push_back(entry);
				effectParamGroup.add(entry->param);
				break;
			}
			case VideoEffectParameterType::Bool: {
				auto entry = std::make_shared<GuiBoolParam>();
				entry->id = schema.id;
				entry->param.set(schema.label.empty() ? schema.id : schema.label, asBool(schema.defaultValue));
				guiBoolParams.push_back(entry);
				effectParamGroup.add(entry->param);
				break;
			}
			default:
				break; // Vec2/3/4 — not GUI-exposed in v1, see EffectRandomizer.h
		}
	}

	gui.add(effectParamGroup);
}

void ofApp::pullGuiIntoCurrentParams() {
	for (const auto & e : guiFloatParams) currentRenderParams.set(e->id, e->param.get());
	for (const auto & e : guiIntParams) currentRenderParams.set(e->id, e->param.get());
	for (const auto & e : guiBoolParams) currentRenderParams.set(e->id, e->param.get());
}

void ofApp::pushParamsIntoGui(const VideoEffectParameters & params) {
	// Sliders track the animated value while evolution/drift are active —
	// they remain technically editable (no widget-level lock implemented),
	// but a manual edit is overwritten again next frame, same net effect.
	for (auto & e : guiFloatParams) e->param.set(params.getFloat(e->id, e->param.get()));
	for (auto & e : guiIntParams) e->param.set(params.getInt(e->id, e->param.get()));
	for (auto & e : guiBoolParams) e->param.set(params.getBool(e->id, e->param.get()));
}

void ofApp::resetCurrentToDefaults() {
	currentRenderParams = defaultParamsForCurrent();
	pushParamsIntoGui(currentRenderParams);
	showToast("Reset to defaults");
}

void ofApp::randomizeCurrent() {
	if (currentEffectIndex < 0) return;
	const VideoEffectDefinition * def = service.getDefinition(effectIds[currentEffectIndex]);
	if (def == nullptr) return;

	// The same shared rules every scene uses (DEC-021).
	SettingsRequest request;
	if (pSeed.get() != 0) request.seed = static_cast<uint32_t>(pSeed.get());
	const SettingsSelection selection = chooseEffectSettings(*def, service.knowledgeBase(), request);

	currentRenderParams = defaultParamsForCurrent();
	for (const auto & kv : selection.params.all()) currentRenderParams.set(kv.first, kv.second);
	pushParamsIntoGui(currentRenderParams);
	browseIndex = -1;
	if (selection.source == SettingsSource::Whitelist) showToast("Randomized: whitelist preset");
	else if (selection.source == SettingsSource::Fallback) showToast("Every random draw was blacklisted; showing defaults");
	else showToast("Randomized: random settings");
}

KnowledgeEntry ofApp::entryFromGui(const std::string & list) {
	pullGuiIntoCurrentParams();
	KnowledgeEntry entry;
	entry.effect = effectIds[currentEffectIndex];
	entry.list = list;
	entry.sourceSketch = "shader-effect-debugger";
	entry.sourceVideo = currentVideoIndex >= 0 ? ofFilePath::getFileName(videoFiles[currentVideoIndex]) : "";
	entry.timestampUtc = ofGetTimestampString("%Y-%m-%dT%H:%M:%SZ");
	for (const auto & e : guiFloatParams) entry.snapshot[e->id] = e->param.get();
	for (const auto & e : guiIntParams) entry.snapshot[e->id] = static_cast<float>(e->param.get());
	for (const auto & e : guiBoolParams) entry.snapshot[e->id] = e->param.get() ? 1.0f : 0.0f;
	return entry;
}

void ofApp::saveCurrentToWhitelist() {
	if (currentEffectIndex < 0 || !packWritable) {
		showToast("Not saved: the shared pack cannot be read");
		return;
	}
	KnowledgeEntry entry = entryFromGui("whitelist");

	// Stable preset identity (DEC-016): timestamp plus a per-run counter,
	// deliberately not derived from the snapshot values.
	static int presetSaveCounter = 0;
	std::string slug = ofGetTimestampString("%Y%m%d_%H%M%S") + "_" + ofToString(++presetSaveCounter);
	std::string candidateId = videoeffects::synthesizeMigrationPresetId(entry.effect, slug);
	if (!candidateId.empty()) entry.presetId = candidateId;

	if (!service.knowledgeBase().appendWhitelist(entry)) {
		showToast("Save failed (duplicate or write error, see log)");
		return;
	}
	const VideoEffectDefinition * def = service.getDefinition(entry.effect);
	const bool blocked = def != nullptr && matchesBlacklist(*def, entry.snapshot, service.knowledgeBase().loadBlacklist(entry.effect));
	if (exportKnowledgePack()) {
		showToast(blocked ? "Saved, but a blacklist entry blocks it" : "Saved to whitelist");
	}
}

void ofApp::saveCurrentToBlacklist() {
	if (currentEffectIndex < 0 || !packWritable) {
		showToast("Not saved: the shared pack cannot be read");
		return;
	}
	const KnowledgeEntry entry = entryFromGui("blacklist");
	if (!service.knowledgeBase().appendBlacklist(entry)) {
		showToast("Save failed (duplicate or write error, see log)");
		return;
	}
	if (exportKnowledgePack()) showToast("Saved to blacklist");
}

void ofApp::browseSaved(int delta) {
	if (currentEffectIndex < 0) return;
	const std::string & id = effectIds[currentEffectIndex];
	std::vector<KnowledgeEntry> entries = service.knowledgeBase().loadWhitelist(id);
	const size_t whites = entries.size();
	for (auto & e : service.knowledgeBase().loadBlacklist(id)) entries.push_back(std::move(e));
	if (entries.empty()) {
		showToast("No saved entries for this effect");
		return;
	}
	const int n = static_cast<int>(entries.size());
	if (browseIndex < 0) browseIndex = delta > 0 ? 0 : n - 1;
	else browseIndex = ((browseIndex + delta) % n + n) % n;

	// Evolution and drift would overwrite the entry being shown.
	pEvolutionEnabled.set(false);
	pDriftEnabled.set(false);

	const KnowledgeEntry & entry = entries[browseIndex];
	currentRenderParams = defaultParamsForCurrent();
	const VideoEffectDefinition * def = service.getDefinition(id);
	for (const auto & kv : entry.snapshot) {
		const VideoEffectParameterSchema * p = def != nullptr ? def->findParam(kv.first) : nullptr;
		if (p == nullptr) continue;
		if (p->type == VideoEffectParameterType::Int) currentRenderParams.set(kv.first, static_cast<int>(std::lround(kv.second)));
		else if (p->type == VideoEffectParameterType::Bool) currentRenderParams.set(kv.first, kv.second >= 0.5f);
		else if (p->type == VideoEffectParameterType::Float) currentRenderParams.set(kv.first, kv.second);
	}
	pushParamsIntoGui(currentRenderParams);
	const bool isWhite = static_cast<size_t>(browseIndex) < whites;
	const size_t position = isWhite ? browseIndex : browseIndex - whites;
	showToast(std::string(isWhite ? "WHITELIST " : "BLACKLIST ") + ofToString(position + 1) + "/"
		+ ofToString(isWhite ? whites : entries.size() - whites) + "  [x] delete");
}

void ofApp::deleteShownEntry() {
	if (currentEffectIndex < 0 || browseIndex < 0 || !packWritable) {
		showToast("Nothing to delete: show a saved entry with [,] or [.] first");
		return;
	}
	const std::string & id = effectIds[currentEffectIndex];
	const size_t whites = service.knowledgeBase().loadWhitelist(id).size();
	const bool isWhite = static_cast<size_t>(browseIndex) < whites;
	const bool removed = service.knowledgeBase().removeEntry(
		id, isWhite ? "whitelist" : "blacklist", isWhite ? browseIndex : browseIndex - whites);
	browseIndex = -1;
	if (removed && exportKnowledgePack()) showToast(std::string("Deleted from ") + (isWhite ? "whitelist" : "blacklist"));
	else showToast("Delete failed (see log)");
}

void ofApp::syncWithSharedPack() {
	const std::vector<std::string> ids = service.registry().allIds();
	if (!ofFile(ofToDataPath(kSharedPackPath, true)).exists()) {
		exportKnowledgePack();
		return;
	}
	EffectKnowledgePack pack;
	const EffectKnowledgePackImportReport report = readEffectKnowledgePack(kSharedPackPath, pack, ids);
	if (!report.ok) {
		packWritable = false; // never overwrite a pack this app cannot read
		ofLogError("ofApp") << "shared knowledge pack cannot be read; saving is disabled";
		return;
	}
	if (ofFile(ofToDataPath(kSyncMarkerPath, true)).exists()) {
		service.knowledgeBase().replaceContents(ids, pack.whitelist, pack.blacklist, pack.effectDefaults);
		return;
	}
	// First run of this working copy: merge, so entries saved before saving
	// published automatically are kept.
	importEffectKnowledgePack(kSharedPackPath, service.knowledgeBase(), ids);
	if (exportKnowledgePack()) {
		ofBuffer marker;
		marker.set("merged\n");
		ofBufferToFile(ofToDataPath(kSyncMarkerPath, true), marker);
	}
}

bool ofApp::exportKnowledgePack() {
	if (!packWritable) {
		showToast("Export disabled: the shared pack cannot be read");
		return false;
	}
	// A full snapshot of every registered effect, written straight to the
	// canonical authored root. Consumers receive copies through
	// scripts/sync-video-effect-assets.py.
	bool ok = videoeffects::exportEffectKnowledgePack(service.knowledgeBase(), service.registry().allIds(), kSharedPackPath, "shader-effect-debugger");
	showToast(ok ? "Exported knowledge pack" : "Export failed, see log");
	return ok;
}

// ------------------------------------------------------------------ loop ----

void ofApp::update() {
	video.update();

	float dt = ofGetLastFrameTime();
	if (dt <= 0.0f || dt > 0.5f) dt = 1.0f / 60.0f;

	pullGuiIntoCurrentParams();

	drift.setConfig([this] {
		PatternDriftConfig c = drift.getConfig();
		c.enabled = pDriftEnabled.get();
		return c;
	}());

	if (pEvolutionEnabled.get()) {
		evolution.update(dt, &service.randomizer(), &service.knowledgeBase());
		currentRenderParams = evolution.getCurrent();
		pushParamsIntoGui(currentRenderParams);
	}

	if (pDriftEnabled.get()) {
		bool transitionActive = pEvolutionEnabled.get() && evolution.getPhase() == EvolutionPhase::Transitioning;
		drift.update(dt, transitionActive);
		currentRenderParams = drift.apply(currentRenderParams);
	}

	if (currentInstance) {
		VideoEffectContext context;
		if (video.isLoaded()) {
			context.sourceTexture = &video.getTexture();
			context.sourcePixels = &video.getPixels();
		}
		context.time = ofGetElapsedTimef();
		context.deltaTime = dt;
		currentInstance->update(context, currentRenderParams);
	}

	if (auxMotionExtraction && video.isLoaded()) {
		VideoEffectContext auxContext;
		auxContext.sourceTexture = &video.getTexture();
		auxContext.time = ofGetElapsedTimef();
		auxContext.deltaTime = dt;
		VideoEffectParameters auxParams; // defaults are fine for preview purposes
		auxMotionExtraction->update(auxContext, auxParams);
	}
}

void ofApp::draw() {
	ofRectangle destRect(0, 0, static_cast<float>(ofGetWidth()), static_cast<float>(ofGetHeight()));

	if (currentInstance && video.isLoaded()) {
		VideoEffectContext context;
		context.sourceTexture = &video.getTexture();
		context.sourcePixels = &video.getPixels();
		context.destinationRect = destRect;
		context.time = ofGetElapsedTimef();
		context.deltaTime = ofGetLastFrameTime();
		context.alpha = 1.0f;

		if (auxMotionExtraction) {
			auto * me = dynamic_cast<MotionExtractionEffect *>(auxMotionExtraction.get());
			if (me != nullptr) {
				context.auxiliaryTextures["motionTex"] = &me->getMotionTexture();
				context.auxiliaryTextures["motionDelayedTex"] = &me->getDelayedMotionTexture();
			}
		}

		currentInstance->render(context, currentRenderParams);
	} else {
		ofSetColor(120);
		ofDrawBitmapString(
			video.isLoaded() ? "No effect selected" : "No video loaded — drop .mp4/.mov clips in bin/data/media/", 20, ofGetHeight() * 0.5f);
	}

	// --- overlay ---
	ofSetColor(255);
	std::string effectName = currentEffectIndex >= 0 ? effectIds[currentEffectIndex] : "(none)";
	std::string videoName = currentVideoIndex >= 0 ? ofFilePath::getFileName(videoFiles[currentVideoIndex]) : "(none)";
	std::string phaseStr = pEvolutionEnabled.get() ? (evolution.getPhase() == EvolutionPhase::Transitioning ? "transitioning" : "holding") : "off";

	std::stringstream ss;
	ss << "EFFECT: " << effectName << "  (" << (currentEffectIndex + 1) << "/" << effectIds.size() << ")  [Left/Right cycle]\n";
	ss << "VIDEO:  " << videoName << "  [/] cycle, [space] pause\n";
	ss << "evolution: " << phaseStr << "   drift: " << (pDriftEnabled.get() ? "on" : "off") << "\n";
	ss << "[r] randomize  [0] reset  [e] evolution  [p] drift\n";
	ss << "[w] whitelist  [b] blacklist  [,/.] browse saved  [x] delete shown  [k] export pack\n";
	if (currentEffectIndex >= 0) {
		ss << "saved: " << service.knowledgeBase().loadWhitelist(effectName).size() << " whitelist, "
		   << service.knowledgeBase().loadBlacklist(effectName).size() << " blacklist\n";
	}

	const VideoEffectDefinition * def = currentEffectIndex >= 0 ? service.getDefinition(effectIds[currentEffectIndex]) : nullptr;
	if (def != nullptr) {
		ss << "kind: " << toString(def->kind);
		if (!def->capabilities.safeForAutomaticSelection) ss << "  [NOT VALIDATED for automatic selection]";
		ss << "\n";
	}

	if (ofGetElapsedTimef() - lastToastAt < kToastDuration) {
		ss << ">> " << lastToastMessage << "\n";
	}

	ofDrawBitmapStringHighlight(ss.str(), gui.getShape().getRight() + 20, 20);

	gui.draw();
}

void ofApp::keyPressed(int key) {
	if (key == OF_KEY_LEFT) {
		prevEffect();
	} else if (key == OF_KEY_RIGHT) {
		nextEffect();
	} else if (key == '[') {
		prevVideo();
	} else if (key == ']') {
		nextVideo();
	} else if (key == ' ') {
		togglePausePlay();
	} else if (key == 'r' || key == 'R') {
		randomizeCurrent();
	} else if (key == '0') {
		resetCurrentToDefaults();
	} else if (key == 'w' || key == 'W') {
		saveCurrentToWhitelist();
	} else if (key == 'b' || key == 'B') {
		saveCurrentToBlacklist();
	} else if (key == 'k' || key == 'K') {
		exportKnowledgePack();
	} else if (key == ',') {
		browseSaved(-1);
	} else if (key == '.') {
		browseSaved(1);
	} else if (key == 'x' || key == 'X') {
		deleteShownEntry();
	} else if (key == 'e' || key == 'E') {
		pEvolutionEnabled.set(!pEvolutionEnabled.get());
	} else if (key == 'p' || key == 'P') {
		pDriftEnabled.set(!pDriftEnabled.get());
	}
}

void ofApp::showToast(const std::string & message) {
	lastToastMessage = message;
	lastToastAt = ofGetElapsedTimef();
}
