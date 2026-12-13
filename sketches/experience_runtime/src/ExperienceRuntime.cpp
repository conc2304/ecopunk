#include <chrono>
#include <sstream>
#include <filesystem>
#include <fstream>
#include "ExperienceRuntime.h"
#include "RenderScaleProfiles.h"
#include "AdaptiveTelemetryAdapter.h"
#include "MediaPortalLaunch.h"
#include "SharedMediaRoot.h"
#include "AppearancePageView.h"
#include "ExperienceSettingsPageView.h"
#include "MediaUploadScreenView.h"
#include "MediaImportScreenView.h"

#include "SceneRenderGuard.h"
#include "BrightnessModel.h"

#include "ofAppRunner.h"
#include "ofFileUtils.h"
#include "ofGraphics.h"
#include "ofLog.h"

#include <algorithm>
#include <cstdio>
#include <limits>
#include <cstdlib> // std::getenv (EXPERIENCE_RUNTIME_HUD_SKIN)
#include <unistd.h> // access (upload portal tool lookup)
#include <ctime>   // localtime_r (day/night skin schedule)

ExperienceRuntime::ExperienceRuntime()
	: blobScene_(runtimeServices_.video())
	, temporalScene_(runtimeServices_.video())
	, blueprintScene_(runtimeServices_.video())
	, fragmentScene_(runtimeServices_.video())
	, quadrantScene_(runtimeServices_.video())
	, crtPhosphorScene_(runtimeServices_.video())
	, phosphorContoursScene_(runtimeServices_.video())
	, rawVideoScene_(runtimeServices_.video())
	, shredReconstructionScene_(runtimeServices_.video())
	, mosaicAssemblyScene_(runtimeServices_.video())
	, morphogenicAtlasScene_(runtimeServices_.video())
	, opticalLensScene_(runtimeServices_.video())
	, spatialFragmentationScene_(runtimeServices_.video())
	, symbioticOpticsScene_(runtimeServices_.video())
	, temporalSeismographScene_(runtimeServices_.video())
	, noveltyAtlasScene_(runtimeServices_.video())
	, sharedEffectsGalleryScene_(runtimeServices_.video()) {
	regionOptionSink_ = [this](int row, int delta) { return sceneManager_.dispatchSceneOption(row, delta); };
	// See ExperienceRuntime.h's constructor comment and blobScene_'s own
	// declaration comment: runtimeServices_.video() is a valid, stable
	// reference from the moment runtimeServices_ itself is constructed
	// (declaration order, above blobScene_/temporalScene_ in the header),
	// independent of whether RuntimeServices::setup() has run yet — that
	// happens later, in setup() below, before either scene is activated.
}

void ExperienceRuntime::installProductionScenes(const std::string& startupSceneId, ProductionRoster roster) {
	if (!productionScenesInstalled_) {
		// Fixed registry order = NextScene ring order: Blob, Temporal, Blueprint, Fragment, Quadrant, (Production roster only) CrtPhosphor, PhosphorContours, ShredReconstruction, MosaicAssembly, OpticalLens, SymbioticOptics, SpatialFragmentation (after Morphogenic Atlas), TemporalSeismograph, NoveltyAtlas, SharedEffectsGallery (second to last), RawVideo (always last).
		sceneManager_.registerProductionScene(&blobScene_); // no canonical effect producer -> effects = nullopt
		sceneManager_.registerProductionScene(
			&temporalScene_, [this] { return temporalScene_.currentEffectActivitySnapshot(); });
		if (roster != ProductionRoster::BlobTemporal) {
			sceneManager_.registerProductionScene(&blueprintScene_); // no canonical effect producer -> effects = nullopt
			if (BlueprintProductionScene::kMediaAdvancesAtCycleBoundary) {
				boundaryDrivenMediaScenes_.push_back(BlueprintProductionScene::kSceneId);
			}
		}
		if (roster == ProductionRoster::Full || roster == ProductionRoster::Production) {
			// Neither has a canonical effect producer -> effects = nullopt.
			// Both use timer-driven Shared Video cadence (not boundary-driven),
			// like Blob/Temporal.
			sceneManager_.registerProductionScene(&fragmentScene_);
			sceneManager_.registerProductionScene(&quadrantScene_);
		}
		if (roster == ProductionRoster::Production) {
			// Sixth scene, normal run only (harness rosters unchanged). No canonical
			// effect producer -> effects = nullopt; timer-driven Shared Video cadence.
			sceneManager_.registerProductionScene(&crtPhosphorScene_);
			// Phosphor Contours (approved into the default Production roster by the user). No canonical
			// effect producer -> effects = nullopt; timer-driven Shared Video cadence.
			sceneManager_.registerProductionScene(&phosphorContoursScene_);
			// Shred Reconstruction. Canonical effect activity = the (<=2) visible non-default effects; timer-driven
			// Shared Video cadence.
			sceneManager_.registerProductionScene(
				&shredReconstructionScene_, [this] { return shredReconstructionScene_.currentEffectActivitySnapshot(); });
			// Mosaic Assembly (registered unconditionally). No canonical effect producer (no non-default effects) -> effects
			// = nullopt; timer-driven Shared Video cadence. Sits above the gallery and Raw Video, which stay second-to-last and last in the ring.
			sceneManager_.registerProductionScene(&mosaicAssemblyScene_);
			// Optical Lens (registered unconditionally, no flag). No canonical effect producer -> effects = nullopt; timer-driven Shared Video cadence.
			sceneManager_.registerProductionScene(&opticalLensScene_);
			// Symbiotic Optics (registered unconditionally, no flag). No canonical effect producer -> effects = nullopt; timer-driven Shared Video cadence.
			sceneManager_.registerProductionScene(&symbioticOpticsScene_);
			// Temporal Seismograph (registered unconditionally, no flag). No canonical effect producer -> effects = nullopt; timer-driven Shared Video cadence.
			sceneManager_.registerProductionScene(&temporalSeismographScene_);
			// Novelty Atlas (registered unconditionally, no flag). No canonical effect producer -> effects = nullopt; timer-driven Shared Video cadence.
			sceneManager_.registerProductionScene(&noveltyAtlasScene_);
			// Morphogenic Atlas (registered unconditionally, no flag). Canonical effect activity = the (<=2) mutation slots of Chromatic Mutation (empty in every other mode); timer-driven Shared Video cadence.
sceneManager_.registerProductionScene(&morphogenicAtlasScene_, [this] { return morphogenicAtlasScene_.currentEffectActivitySnapshot(); });
			// Spatial Fragmentation / Grid Displacement (registered unconditionally, no flag). No canonical effect producer -> effects = nullopt; timer-driven Shared Video cadence.
			sceneManager_.registerProductionScene(&spatialFragmentationScene_);
			// ---- ROSTER RULE: Shared Effects Gallery then Raw Video are ALWAYS the LAST TWO scenes ---------------
			// They are the most basic scenes, so they close the ring (product direction). Add any NEW scene ABOVE
			// this line, never after it. Enforced by the "last two scenes" check in PhosphorContoursHarness.
			// Gallery canonical effect activity = the active mode's effect.
			sceneManager_.registerProductionScene(
				&sharedEffectsGalleryScene_, [this] { return sharedEffectsGalleryScene_.currentEffectActivitySnapshot(); });

			// Raw Video: the very last scene (the ring still wraps: NEXT from it returns to Blob). See the ROSTER RULE above.
			// No canonical effect producer -> effects = nullopt; timer-driven Shared Video cadence.
			sceneManager_.registerProductionScene(&rawVideoScene_);
		}
		productionScenesInstalled_ = true;
	}
	sceneManager_.setStartupScene(startupSceneId);
}

void ExperienceRuntime::applyMediaCadence(bool liveThisFrame) {
	const std::string& owner = sceneManager_.status().activeSceneId;
	const bool boundaryDriven = liveThisFrame
		&& std::find(boundaryDrivenMediaScenes_.begin(), boundaryDrivenMediaScenes_.end(), owner) != boundaryDrivenMediaScenes_.end();
	// Installation mediaAutoCycle: the setting gates Shared Video's own
	// automatic-advance timer (still the only media scheduler); boundary-
	// driven scenes keep it off as before.
	const installation::AutoCycle& media = installation_.settings().mediaAutoCycle;
	const bool timerWanted = media.enabled && !boundaryDriven && !settingsPage_.isOpen() && !catalog_.isOpen(); // paused while Settings or the catalog is open; re-enabling starts a fresh dwell
	VideoPlaybackService& video = runtimeServices_.video();
	if (video.minimumDwellSeconds() != media.durationSeconds) video.setMinimumDwellSeconds(media.durationSeconds);
	if (video.automaticAdvanceEnabled() != timerWanted) {
		video.setAutomaticAdvanceEnabled(timerWanted);
		ofLogNotice("ExperienceRuntime") << "media cadence -> "
			<< (boundaryDriven ? "scene-boundary-driven (" + owner + ")" : timerWanted ? std::string("automatic") : std::string("manual only (installation setting)"));
	}
}

namespace {
// Monotonic seconds: Settings-page timing (OK debounce, OS-clock re-read
// cadence) must not move when the wall clock is changed.
double steadySeconds() {
	return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
} // namespace


// -- Experience Settings page v0.1 -------------------------------------------
void ExperienceRuntime::refreshSettingsContext(bool rereadOsClock) {
	const double now = steadySeconds();
	if (rereadOsClock || now - clockSnapshotAt_ > 10.0) {
		clockSnapshot_ = clockService_.read(); // one fixed-argv `timedatectl show` on Linux
		clockSnapshotAt_ = now;
	}
	settingspage::Context c;
	c.settings = installation_.settings();
	c.persistenceEnabled = !installationSettingsPath_.empty();
	c.persistenceStatus = saveStatus_;
	c.persistenceFailed = saveFailed_;
	c.clock = clockSnapshot_;
	// The seconds tick live without re-running timedatectl.
	const std::time_t t = std::time(nullptr);
	std::tm lt{};
	if (localtime_r(&t, &lt) != nullptr) {
		c.clock.local = {lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday, lt.tm_hour, lt.tm_min};
		c.clock.second = lt.tm_sec;
	}
	const systemclock::WriteCapability cap = clockService_.writeCapability();
	c.clockWritable = cap.enabled;
	c.clockWriteNote = cap.note;
	c.clockResult = clockResult_;
	c.clockResultFailed = clockResultFailed_;
	c.modeOptions = minimaltheme::modeOptions(skinSchedule_.valid() ? skinSchedule_.allSkins() : std::vector<std::string>{}, themes_);
	for (const auto& b : themes_.light.backgrounds) c.lightBackgrounds.push_back(b.name);
	for (const auto& b : themes_.dark.backgrounds) c.darkBackgrounds.push_back(b.name);
	c.zones = &clockService_.zones();
	c.commonZones = clockService_.commonCount();
	{ // Media Management is offered only when the portal can actually run here.
		std::string why;
		c.uploadAvailable = uploadPortalAvailable(why);
		c.uploadNote = why;
		std::string iwhy;
		c.importAvailable = importAvailable(iwhy);
		c.importNote = iwhy;
		c.importDrive = removableWatch_.summary();   // passive: names only, on its own thread
	}
	settingsPage_.setContext(c);
}

void ExperienceRuntime::openSettingsPage() {
	if (settingsPage_.isOpen() || immersive_) return;
	if (installation_.energyAdjusting()) { // never leave ENERGY capturing steps behind the page
		installation::Request r;
		r.kind = installation::Request::Kind::EndEnergyAdjust;
		installation_.submit(r);
	}
	saveStatus_.clear();
	saveFailed_ = false;
	clockResult_.clear();
	clockResultFailed_ = false;
	lastOkInputAt_ = steadySeconds(); // swallow the OK (and its key-repeat) that opened the page
	hudCompositorBridge_.orbitEditorBack(); // OC-005: an open Orbit editor yields to the Settings page (restores)
	refreshSettingsContext(true);
	settingsPage_.open(settingsPage_.context());
	ofSetEscapeQuitsApp(false); // ESC returns to the experience while the page is open
	escapeQuitSuppressed_ = true;
	ofLogNotice("Settings") << "page opened (scene/media auto-cycle paused; artwork keeps running)";
}

void ExperienceRuntime::closeSettingsPage() {
	if (!settingsPage_.isOpen()) return;
	closeAppearancePage();
	settingsPage_.close();
	settingsClosedAt_ = steadySeconds();
	installation_.setAutomationSuspended(false); // fresh period; no catch-up burst
	ofLogNotice("Settings") << "page closed (automation resumes with a fresh period)";
}

void ExperienceRuntime::performSettingsAction(const settingspage::Action& a) {
	using K = settingspage::Action::Kind;
	installation::Request r;
	const installation::Settings& s = installation_.settings();
	switch (a.kind) {
		case K::Close: closeSettingsPage(); return;
		case K::OpenImportMedia: openImportScreen(); return;
		case K::OpenUploadMedia:
			if (portallaunch::supervised()) requestMaintenance(); else openUploadScreen();
			return;
		case K::SetSceneAuto:
			r.kind = installation::Request::Kind::SetSceneAutoCycle; r.flag = a.flag; break;
		case K::SetSceneInterval:
			r.kind = installation::Request::Kind::SetSceneAutoCycle; r.flag = s.sceneAutoCycle.enabled; r.durationSeconds = a.seconds; break;
		case K::SetModeAuto:
			r.kind = installation::Request::Kind::SetModeAutoCycle; r.flag = a.flag; break;
		case K::SetModeInterval:
			r.kind = installation::Request::Kind::SetModeAutoCycle; r.flag = s.modeAutoCycle.enabled; r.durationSeconds = a.seconds; break;
		case K::SetMediaAuto:
			r.kind = installation::Request::Kind::SetMediaAutoCycle; r.flag = a.flag; break;
		case K::SetMediaInterval:
			r.kind = installation::Request::Kind::SetMediaAutoCycle; r.flag = s.mediaAutoCycle.enabled; r.durationSeconds = a.seconds; break;
		case K::SetBrightness:
			r.kind = installation::Request::Kind::SetBrightness; r.value = a.value; break;
		case K::SetClock24:
			r.kind = installation::Request::Kind::SetClock24Hour; r.flag = a.flag; break;
		case K::OpenAppearance: openAppearancePage(); return;
		case K::SetMinimalBackground:
			r.kind = installation::Request::Kind::SetMinimalBackground; r.flag = a.dark; r.steps = a.index; break;
		case K::SetButtonLabels:
			r.kind = installation::Request::Kind::SetButtonLabels; r.text = a.text; break;
		case K::SetPerformanceProfile:
			r.kind = installation::Request::Kind::SetPerformanceProfile; r.text = a.text; break;
		case K::ApplyClock: {
			const systemclock::ApplyResult res = clockService_.apply(a.change);
			clockResult_ = res.message;
			clockResultFailed_ = !res.ok;
			ofLogNotice("Settings") << "clock apply: " << (res.ok ? "ok" : "FAILED") << " - " << res.message;
			refreshSettingsContext(true); // show the OS's actual state, never the requested one
			return;
		}
	}
	const installation::Result result = installation_.submit(r);
	if (!result.accepted) {
		saveStatus_ = "REJECTED (" + result.code + ")";
		saveFailed_ = true;
		return;
	}
	// Confirmed edit: persist now (not on every D-pad step) and report the outcome.
	if (a.kind == K::SetButtonLabels) applyButtonLabelMode();
	if (a.kind == K::SetMinimalBackground && minimaltheme::isMinimalId(installation_.settings().systemMode)) {
		applySystemMode(installation_.settings().systemMode, "Settings page (background)");
	}
	if (installation_.takeSettingsChanged()) saveInstallationSettings();
}

// -- Media Management > Upload Media ------------------------------------------
using portallaunch::scriptPath;
using portallaunch::onPath;

bool ExperienceRuntime::uploadPortalAvailable(std::string& why) const {
	if (!std::filesystem::exists(portallaunch::scriptPath())) { why = "Upload service not found: " + portallaunch::scriptPath(); return false; }
	if (!onPath("python3")) { why = "python3 is not installed on this device."; return false; }
	if (!onPath("ffprobe")) { why = "ffprobe is not installed (needed to check uploaded videos)."; return false; }
	return true;
}

// -- Media Management > Import Media (USB / SD) ---------------------------------------------------------------
bool ExperienceRuntime::importAvailable(std::string& why) const {
	if (!std::filesystem::exists(portallaunch::importScriptPath())) { why = "Import service not found: " + portallaunch::importScriptPath(); return false; }
	if (!onPath("python3")) { why = "python3 is not installed on this device."; return false; }
	if (!onPath("ffprobe")) { why = "ffprobe is not installed (needed to check videos)."; return false; }
	return true;
}

void ExperienceRuntime::openImportScreen() {
	if (importScreen_.isOpen()) return;
	const mediaportal::Config cfg = portallaunch::makeImportConfig("browse");
	importStatus_ = mediaimport::Status();
	importLocalNote_.clear();
	std::string err;
	importEverStarted_ = importSvc_.start(cfg, err);
	if (!importEverStarted_) {
		importStatus_.valid = true;
		importStatus_.state = "Error";
		importStatus_.phase = "browse";
		importStatus_.message = err;
		ofLogError("MediaImport") << err;
	} else {
		ofLogNotice("MediaImport") << "import service started (pid " << importSvc_.pid() << ", state dir " << cfg.stateDir << ")";
	}
	importCloseRequestedAt_ = -1.0;
	lastImportOkAt_ = steadySeconds(); // swallow the OK that opened the screen
	importScreen_.open();
}

void ExperienceRuntime::closeImportScreen() {
	importSvc_.stop();
	importScreen_.dismiss();
	importEverStarted_ = false;
	ofLogNotice("MediaImport") << "import screen closed; service stopped";
}

void ExperienceRuntime::tickImportScreen() {
	if (!importScreen_.isOpen()) return;
	importSvc_.update();
	if (importEverStarted_ && !importSvc_.raw().empty()) {
		mediaimport::Status s = mediaimport::parseStatus(importSvc_.raw());
		if (s.valid) importStatus_ = s;
	}
	if (!importLocalNote_.empty()) importStatus_.message = importLocalNote_;   // a runtime-side notice outranks the service's line
	importScreen_.sync(importStatus_);
	if (importScreen_.phase() == mediaimport::Phase::Closing) {
		const double now = steadySeconds();
		if (!importSvc_.running()) { closeImportScreen(); closeSettingsPage(); }
		else if (importCloseRequestedAt_ >= 0.0 && now - importCloseRequestedAt_ > 20.0) {
			ofLogWarning("MediaImport") << "import service did not exit within 20 s; terminating it";
			closeImportScreen();
			closeSettingsPage();
		}
	}
}

bool ExperienceRuntime::handleImportKey(int key) {
	if (!importScreen_.isOpen()) return false;
	if (auto d = inputRouter_.translateToDpad(key)) {
		if (*d == DpadInput::Ok) {
			const double now = steadySeconds();
			if (lastImportOkAt_ >= 0.0 && now - lastImportOkAt_ < 0.25) return true;
			lastImportOkAt_ = now;
		}
		const mediaimport::Action a = importScreen_.handle(*d, importStatus_);
		switch (a.kind) {
			case mediaimport::Action::Kind::Send: importLocalNote_.clear(); if (importSvc_.running()) importSvc_.commandJson(a.json); break;
			case mediaimport::Action::Kind::Exit:
				if (importSvc_.running()) { importSvc_.commandJson("{\"cmd\":\"exit\"}"); importCloseRequestedAt_ = steadySeconds(); }
				break;
			case mediaimport::Action::Kind::CancelExit:
				if (importSvc_.running()) { importSvc_.commandJson("{\"cmd\":\"cancel_exit\"}"); importCloseRequestedAt_ = steadySeconds(); }
				break;
			case mediaimport::Action::Kind::ProcessNow:
				// Processing is heavy (ffmpeg, calibration). It runs in the maintenance phase, with every scene and
				// decoder released: the experience ends itself and the supervisor starts the maintenance shell.
				if (portallaunch::supervised()) {
					importSvc_.stop();   // release the service's lock; the maintenance shell resumes the same job store
					portallaunch::writeMarker("import");
					ofLogNotice("Maintenance") << "leaving the experience to process staged clips (exit " << portallaunch::kExitEnterMaintenance << ")";
					ofExit(portallaunch::kExitEnterMaintenance);
				} else {
					importLocalNote_ = "Processing needs the supervised launcher (tools/supervisor/ecopunk_supervisor.sh) so the experience can release its resources.";
				}
				break;
			case mediaimport::Action::Kind::None: break;
		}
	}
	return true;
}

// Supervised production path: instead of running a heavy job beside the scenes and video decoders, the experience
// ends itself with a code the supervisor understands. The OS then reclaims every scene, decoder and GL object;
// the supervisor runs the maintenance shell and starts the experience again afterwards.
void ExperienceRuntime::requestMaintenance() {
	portallaunch::writeMarker("upload");
	ofLogNotice("Maintenance") << "leaving the experience for maintenance (exit " << portallaunch::kExitEnterMaintenance << ")";
	ofExit(portallaunch::kExitEnterMaintenance);
}

void ExperienceRuntime::openUploadScreen() {
	if (uploadScreen_.isOpen()) return;
	// In-process (unsupervised/dev) portal: trial by default, never touches assets/shared. The supervised
	// production path never gets here; see requestMaintenance().
	const mediaportal::Config cfg = portallaunch::makeConfig("trial");
	portalStartFailure_ = mediaportal::Status();
	std::string err;
	portalEverStarted_ = portal_.start(cfg, err);
	if (!portalEverStarted_) {
		portalStartFailure_.valid = true;
		portalStartFailure_.state = "Error";
		portalStartFailure_.message = err;
		ofLogError("MediaPortal") << err;
	} else {
		ofLogNotice("MediaPortal") << "portal process started (pid " << portal_.pid() << ", state dir " << cfg.stateDir << ")";
	}
	portalCloseRequestedAt_ = -1.0;
	lastUploadOkAt_ = steadySeconds(); // swallow the OK (and its key-repeat) that opened the screen
	uploadScreen_.open();
}

void ExperienceRuntime::closeUploadScreen() {
	portal_.stop();
	uploadScreen_.dismiss();
	portalEverStarted_ = false;
	ofLogNotice("MediaPortal") << "upload screen closed; portal stopped";
}

void ExperienceRuntime::tickUploadScreen() {
	if (!uploadScreen_.isOpen()) {
		// Dev/screenshot hook, same family as the other EXPERIENCE_RUNTIME_* switches.
		if (!uploadScreenAutoOpened_ && std::getenv("EXPERIENCE_RUNTIME_OPEN_UPLOAD_SCREEN") && ofGetFrameNum() > 45) {
			uploadScreenAutoOpened_ = true;
			openUploadScreen();
		}
		return;
	}
	portal_.update();
	uploadScreen_.sync(portal_.status());
	if (uploadScreen_.phase() == uploadscreen::Phase::Closing) {
		const double now = steadySeconds();
		if (!portal_.running()) { // the portal said goodbye and exited: back to the experience
			closeUploadScreen();
			closeSettingsPage();
		} else if (portalCloseRequestedAt_ >= 0.0 && now - portalCloseRequestedAt_ > 20.0) {
			ofLogWarning("MediaPortal") << "portal did not exit within 20 s of the close request; terminating it";
			closeUploadScreen();
			closeSettingsPage();
		}
	}
}

bool ExperienceRuntime::handleUploadKey(int key) {
	if (!uploadScreen_.isOpen()) return false;
	if (auto d = inputRouter_.translateToDpad(key)) {
		if (*d == DpadInput::Ok) {
			const double now = steadySeconds();
			if (lastUploadOkAt_ >= 0.0 && now - lastUploadOkAt_ < 0.25) return true;
			lastUploadOkAt_ = now;
		}
		const uploadscreen::Action a = uploadScreen_.handle(*d, portal_.status());
		if (a.kind == uploadscreen::Action::Kind::CloseSession) {
			if (portal_.running()) { portal_.command("close"); portalCloseRequestedAt_ = steadySeconds(); }
		} else if (a.kind == uploadscreen::Action::Kind::CancelAndClose) {
			if (portal_.running()) { portal_.command("cancel_close"); portalCloseRequestedAt_ = steadySeconds(); }
		}
	}
	return true;
}

bool ExperienceRuntime::handleSettingsKey(int key) {
	if (!settingsPage_.isOpen()) {
		if (inputRouter_.isSettingsToggle(key) && !immersive_) { openSettingsPage(); return true; }
		return false;
	}
	// Open: the page is the sole input consumer — nothing reaches scene, HUD
	// focus or runtime commands (ESC returns to the experience, never exits).
	if (inputRouter_.isSettingsToggle(key)) { closeSettingsPage(); return true; }
	if (auto d = inputRouter_.translateToDpad(key)) {
		if (*d == DpadInput::Ok) { // OK is debounced; Left/Right keep auto-repeat for stepping
			const double now = steadySeconds();
			if (lastOkInputAt_ >= 0.0 && now - lastOkInputAt_ < 0.25) return true;
			lastOkInputAt_ = now;
		}
		for (const auto& action : settingsPage_.handle(*d)) performSettingsAction(action);
		if (settingsPage_.isOpen()) refreshSettingsContext(false);
	}
	return true;
}

void ExperienceRuntime::loadInstallationSettings() {
	installation::Settings s;
	if (!installationSettingsPath_.empty() && ofFile::doesFileExist(installationSettingsPath_, false)) {
		ofJson j = ofLoadJson(installationSettingsPath_);
		auto num = [](const ofJson& o, const char* k, float d) { return o.contains(k) && o[k].is_number() ? o[k].get<float>() : d; };
		auto flag = [](const ofJson& o, const char* k, bool d) { return o.contains(k) && o[k].is_boolean() ? o[k].get<bool>() : d; };
		if (j.contains("sceneAutoCycle") && j["sceneAutoCycle"].is_object()) {
			s.sceneAutoCycle.enabled = flag(j["sceneAutoCycle"], "enabled", s.sceneAutoCycle.enabled);
			s.sceneAutoCycle.durationSeconds = num(j["sceneAutoCycle"], "durationSeconds", s.sceneAutoCycle.durationSeconds);
		}
		if (j.contains("modeAutoCycle") && j["modeAutoCycle"].is_object()) {
			s.modeAutoCycle.enabled = flag(j["modeAutoCycle"], "enabled", s.modeAutoCycle.enabled);
			s.modeAutoCycle.durationSeconds = num(j["modeAutoCycle"], "durationSeconds", s.modeAutoCycle.durationSeconds);
		}
		if (j.contains("mediaAutoCycle") && j["mediaAutoCycle"].is_object()) {
			s.mediaAutoCycle.enabled = flag(j["mediaAutoCycle"], "enabled", s.mediaAutoCycle.enabled);
			s.mediaAutoCycle.durationSeconds = num(j["mediaAutoCycle"], "durationSeconds", s.mediaAutoCycle.durationSeconds);
		}
		s.launchFullscreen = flag(j, "launchFullscreen", s.launchFullscreen);
		s.clock24Hour = flag(j, "clock24Hour", s.clock24Hour);
		if (j.contains("buttonLabels") && j["buttonLabels"].is_string()) s.buttonLabels = j["buttonLabels"].get<std::string>();
		if (j.contains("renderQuality") && j["renderQuality"].is_string()) s.performanceProfile = j["renderQuality"].get<std::string>();
		if (j.contains("systemMode") && j["systemMode"].is_string()) s.systemMode = j["systemMode"].get<std::string>();
		if (j.contains("minimalBackground") && j["minimalBackground"].is_object()) {
			auto idx = [](const ofJson& o, const char* k, int d) { return o.contains(k) && o[k].is_number_integer() ? o[k].get<int>() : d; };
			s.minimalBackgroundLight = idx(j["minimalBackground"], "light", s.minimalBackgroundLight);
			s.minimalBackgroundDark = idx(j["minimalBackground"], "dark", s.minimalBackgroundDark);
		}
		// Light/Dark changeover times ("HH:MM", installation-local). Absent -> unset (seeded from the installed
		// schedule). Present but malformed -> -2/-2 so load() rejects the pair and logs it.
		if (j.contains("schedule") && j["schedule"].is_object()) {
			const auto l = HudSkinSchedule::parseClock(j["schedule"].value("lightStart", std::string()));
			const auto d = HudSkinSchedule::parseClock(j["schedule"].value("darkStart", std::string()));
			s.lightStartMinute = l && d ? *l : -2;
			s.darkStartMinute = l && d ? *d : -2;
		}
		if (j.contains("manualHoldUntil") && j["manualHoldUntil"].is_number_integer()) s.manualHoldUntil = j["manualHoldUntil"].get<long long>();
		if (j.contains("shuffleIntervalMinutes") && j["shuffleIntervalMinutes"].is_number_integer()) s.shuffleIntervalMinutes = j["shuffleIntervalMinutes"].get<int>();
		// Rotation collections by stable theme id. A malformed entry is left unseeded (the controller also validates).
		if (j.contains("collections") && j["collections"].is_object()) {
			static const char* keys[rotation::kCollectionCount] = {"skins.light", "skins.dark", "minimal.light", "minimal.dark"};
			auto strings = [](const ofJson& o, const char* k) {
				std::vector<std::string> v;
				if (o.contains(k) && o[k].is_array()) for (const auto& e : o[k]) if (e.is_string()) v.push_back(e.get<std::string>());
				return v;
			};
			for (int i = 0; i < rotation::kCollectionCount; ++i) {
				if (!j["collections"].contains(keys[i]) || !j["collections"][keys[i]].is_object()) continue;
				const ofJson& c = j["collections"][keys[i]];
				s.collections[i].members = strings(c, "members");
				s.collections[i].bag = strings(c, "bag");
				if (c.contains("pick") && c["pick"].is_string()) s.collections[i].pick = c["pick"].get<std::string>();
				if (c.contains("stamp") && c["stamp"].is_number_integer()) s.collections[i].stamp = c["stamp"].get<long long>();
				if (c.contains("slot") && c["slot"].is_number_integer()) s.collections[i].slot = c["slot"].get<long long>();
			}
		}
		if (j.contains("energy") && j["energy"].is_object()) s.energyTarget = num(j["energy"], "target", s.energyTarget);
		// Brightness: a missing key keeps the 100 % default; a mistyped/NaN/out-of-range value is rejected by installation_.load() below.
		if (j.contains("brightness")) s.brightness = j["brightness"].is_number() ? j["brightness"].get<float>() : std::numeric_limits<float>::quiet_NaN();
		// OC-005 Stage 2: committed Orbit observations. A missing/mistyped value keeps the documented default
		// (A = fx/avg, B = raw/avg) for that field; an unknown token is rejected by installation_.load() below.
		if (j.contains("orbitObservations") && j["orbitObservations"].is_object()) {
			auto sel = [](const ofJson& o, const char* k, installation::Settings::OrbitSelection& out) {
				if (!o.contains(k) || !o[k].is_object()) return;
				const ofJson& e = o[k];
				if (e.contains("source") && e["source"].is_string()) out.source = e["source"].get<std::string>();
				if (e.contains("metric") && e["metric"].is_string()) out.metric = e["metric"].get<std::string>();
			};
			sel(j["orbitObservations"], "a", s.orbitA);
			sel(j["orbitObservations"], "b", s.orbitB);
		}
		ofLogNotice("Installation") << "settings loaded from " << installationSettingsPath_;
	} else {
		ofLogNotice("Installation") << "settings: defaults" << (installationSettingsPath_.empty() ? " (persistence off)" : " (no file yet)");
	}
	for (const auto& field : installation_.load(s)) ofLogWarning("Installation") << "invalid " << field << " in settings; default kept";
	const installation::Settings& applied = installation_.settings();
	ofLogNotice("Installation") << "applied: sceneAutoCycle " << (applied.sceneAutoCycle.enabled ? "on" : "off") << " "
		<< applied.sceneAutoCycle.durationSeconds << " s, mediaAutoCycle " << (applied.mediaAutoCycle.enabled ? "on" : "off") << " "
		<< applied.mediaAutoCycle.durationSeconds << " s, modeAutoCycle " << (applied.modeAutoCycle.enabled ? "on" : "off") << " "
		<< applied.modeAutoCycle.durationSeconds << " s, launchFullscreen " << (applied.launchFullscreen ? "on" : "off")
		<< ", energy.target " << applied.energyTarget << ", renderQuality " << applied.performanceProfile;
	applyOrbitSettingsToHud();
	installationLoaded_ = true;
}

// OC-005 Stage 2: the committed Orbit selection (installation settings) -> the HUD-owned configuration.
void ExperienceRuntime::applyOrbitSettingsToHud() {
	const installation::Settings& s = installation_.settings();
	hudpresent::OrbitConsoleConfig c;
	hudpresent::orbitFromTokens(s.orbitA.source.c_str(), s.orbitA.metric.c_str(), c.a); // validated at load; defaults on any miss
	hudpresent::orbitFromTokens(s.orbitB.source.c_str(), s.orbitB.metric.c_str(), c.b);
	hudCompositorBridge_.orbitUi().setCommitted(c);
	ofLogNotice("Installation") << "orbit observations: A " << s.orbitA.source << "/" << s.orbitA.metric << ", B " << s.orbitB.source << "/" << s.orbitB.metric;
}

// Done on the Orbit editor: commit ONE observation to the installation settings (the other is untouched; an
// unchanged value writes nothing). Preview and Escape never reach here.
void ExperienceRuntime::commitOrbitObservation(hudpresent::OrbitObs which) {
	const hudpresent::OrbitObservationConfig& c = hudCompositorBridge_.orbitUi().config().at(which);
	installation::Request r;
	r.kind = installation::Request::Kind::SetOrbitObservation;
	r.flag = which == hudpresent::OrbitObs::B;
	r.text = std::string(hudpresent::orbitSourceToken(c.source)) + "." + hudpresent::orbitMetricToken(c.metric);
	installation_.submit(r);
	if (installation_.takeSettingsChanged()) saveInstallationSettings();
}

void ExperienceRuntime::saveInstallationSettings() {
	if (installationSettingsPath_.empty()) { saveStatus_ = "not saved (persistence off)"; saveFailed_ = false; return; }
	const installation::Settings& s = installation_.settings();
	ofJson j;
	j["sceneAutoCycle"] = {{"enabled", s.sceneAutoCycle.enabled}, {"durationSeconds", s.sceneAutoCycle.durationSeconds}};
	j["modeAutoCycle"] = {{"enabled", s.modeAutoCycle.enabled}, {"durationSeconds", s.modeAutoCycle.durationSeconds}};
	j["mediaAutoCycle"] = {{"enabled", s.mediaAutoCycle.enabled}, {"durationSeconds", s.mediaAutoCycle.durationSeconds}};
	j["launchFullscreen"] = s.launchFullscreen;
	j["energy"] = {{"target", s.energyTarget}};
	j["brightness"] = brightness::toPermille(s.brightness) / 1000.0; // normalized 0.10..1.00, exact decimal
	j["clock24Hour"] = s.clock24Hour;
	j["buttonLabels"] = s.buttonLabels;
	j["renderQuality"] = s.performanceProfile;
	j["systemMode"] = s.systemMode;
	j["minimalBackground"] = {{"light", s.minimalBackgroundLight}, {"dark", s.minimalBackgroundDark}};
	if (s.lightStartMinute >= 0 && s.darkStartMinute >= 0) {
		j["schedule"] = {{"lightStart", HudSkinSchedule::formatClock(s.lightStartMinute)}, {"darkStart", HudSkinSchedule::formatClock(s.darkStartMinute)}};
	}
	if (s.manualHoldUntil > 0) j["manualHoldUntil"] = s.manualHoldUntil;
	if (s.shuffleIntervalMinutes > 0) j["shuffleIntervalMinutes"] = s.shuffleIntervalMinutes; // absent == off (the default)
	{
		static const char* keys[rotation::kCollectionCount] = {"skins.light", "skins.dark", "minimal.light", "minimal.dark"};
		ofJson cj = ofJson::object();
		for (int i = 0; i < rotation::kCollectionCount; ++i) {
			const auto& c = s.collections[i];
			if (c.members.empty()) continue; // unseeded: nothing to write
			cj[keys[i]] = {{"members", c.members}, {"pick", c.pick}, {"stamp", c.stamp}, {"slot", c.slot}, {"bag", c.bag}};
		}
		if (!cj.empty()) j["collections"] = cj;
	}
	j["orbitObservations"] = {{"a", {{"source", s.orbitA.source}, {"metric", s.orbitA.metric}}},
		{"b", {{"source", s.orbitB.source}, {"metric", s.orbitB.metric}}}};
	// Write a sibling temp file, then rename over the target: a crash or full
	// disk can never leave a truncated settings file behind.
	namespace fs = std::filesystem;
	const std::string tmp = installationSettingsPath_ + ".tmp";
	std::error_code ec;
	bool ok = false;
	{
		std::ofstream out(tmp, std::ios::trunc);
		if (out) { out << j.dump(4) << "\n"; out.flush(); ok = static_cast<bool>(out); }
	}
	if (ok) { fs::rename(tmp, installationSettingsPath_, ec); ok = !ec; }
	if (!ok) fs::remove(tmp, ec);
	saveFailed_ = !ok;
	saveStatus_ = ok ? "saved" : "SAVE FAILED (cannot write " + installationSettingsPath_ + ")";
	if (ok) ofLogNotice("Installation") << "settings saved to " << installationSettingsPath_;
	else ofLogError("Installation") << saveStatus_;
}

// Start of every frame — the same point key events reach the runtime, so a
// scheduled NextScene takes exactly the path a ']' press takes.
void ExperienceRuntime::tickInstallation(float dt) {
	tickCatalog();
	// Settings page or catalog open: scene/mode/media autoplay paused.
	installation_.setAutomationSuspended(settingsPage_.isOpen() || catalog_.isOpen());
	for (const auto& result : installation_.drainQueue()) {
		if (!result.accepted) ofLogWarning("Installation") << "queued request rejected: " << result.code;
		else interactionPending_ = true; // an accepted remote request is an interaction
	}
	// Any interaction (input, navigation, scene/mode/media change, parameter or setting change)
	// restarts every autoplay period: scene + mode here, media's dwell in Shared Video.
	if (interactionPending_) {
		interactionPending_ = false;
		installation_.noteInteraction();
		runtimeServices_.video().restartAutomaticDwell();
	}
	if (installation_.takeFullscreenToggle()) {
		ofToggleFullscreen();
		ofLogNotice("Installation") << "fullscreen toggle requested";
	}
	// Any completed activation (manual or automatic) restarts the period.
	if (sceneManager_.activationSucceededThisFrame()) installation_.noteSceneChanged();
	const bool sceneIdle = sceneManager_.hasProductionScenes() && sceneManager_.status().transitionPhase == SceneTransitionPhase::Idle;
	if (installation_.tickSceneCycle(dt, sceneIdle)) {
		ofLogNotice("Installation") << "scene auto-cycle -> NextScene";
		handleRuntimeCommand(RuntimeCommand::NextScene);
	}
	// Mode auto-cycle: the runtime is the only mode scheduler (scenes no longer self-cycle).
	// Fires NextMode on the active scene when it advertises one; a refused step is retried
	// shortly (retryModeSoon) rather than waiting a full period.
	{
		const auto& cmds = sceneManager_.activeCapabilities().commands;
		const bool modeAvailable = std::any_of(cmds.begin(), cmds.end(),
			[](const SceneCommandDescriptor& d) { return d.command == SceneCommand::NextMode; });
		if (installation_.tickModeCycle(dt, sceneIdle, modeAvailable)) {
			if (sceneManager_.dispatchSceneCommand(SceneCommand::NextMode)) {
				ofLogNotice("Installation") << "mode auto-cycle -> NextMode";
			} else {
				ofLogNotice("Installation") << "mode auto-cycle: NextMode refused, retrying shortly";
				installation_.retryModeSoon();
			}
		}
	}
	// ENERGY: smoothed once per frame; Quadrant is the one mapped scene in
	// v0.1 (re-applied every frame, so it survives activation resets).
	quadrantScene_.setEnergy(installation_.tickEnergy(dt));
	if (installation_.takeSettingsChanged()) saveInstallationSettings();
}

InstallationStatus ExperienceRuntime::buildInstallationStatus() const {
	const installation::Settings& s = installation_.settings();
	InstallationStatus st;
	st.sceneAutoCycleEnabled = s.sceneAutoCycle.enabled;
	st.sceneAutoCycleSeconds = s.sceneAutoCycle.durationSeconds;
	st.sceneAutoCycleElapsedSeconds = installation_.sceneCycleElapsed();
	st.mediaAutoCycleEnabled = s.mediaAutoCycle.enabled;
	st.mediaAutoAdvanceActive = runtimeServices_.video().automaticAdvanceEnabled();
	st.mediaAutoCycleSeconds = s.mediaAutoCycle.durationSeconds;
	st.fullscreen = ofGetWindowMode() == OF_FULLSCREEN;
	st.launchFullscreen = s.launchFullscreen;
	st.energyTarget = s.energyTarget;
	st.energy = installation_.energySmoothed();
	st.energyAdjusting = installation_.energyAdjusting();
	st.brightness = s.brightness;
	st.brightnessLevel = brightness::levelFor(s.brightness);
	return st;
}

void ExperienceRuntime::establishGlobalRenderingBaseline() {
	// Moved out of scene setup() code per the placement/readiness probe's
	// discovery report §6 — every one of these was previously set
	// independently, inconsistently, or (for ofDisableArbTex) redundantly
	// by individual scenes.
	ofSetVerticalSync(true);
	ofSetFrameRate(kProvisionalDevelopmentFrameRateFps);

	// blob-region-prototype's own setup() comment explains why this is
	// required globally: every shared ShaderLibrary/video-effects shader
	// assumes normalized [0,1] sampler2D texcoords; without this call, OF
	// defaults to GL_TEXTURE_RECTANGLE textures and shaded output samples
	// as solid black.
	ofDisableArbTex();
}

void ExperienceRuntime::setup() {
	removableWatch_.start(); // passive drive detection: names only, own thread, no side effects
	// HUD activity log: wrap the current logger channel (the console prints
	// exactly as before) and keep the last lines for HudFrameData::activityLog.
	if (!logCapture_) {
		logCapture_ = std::make_shared<HudLogCapture>(ofGetLoggerChannel());
		ofSetLoggerChannel(logCapture_);
	}

	establishGlobalRenderingBaseline();

	// VideoPlaybackService setup, per Implement-Shared-Video-Playback-
	// System-Agent-Prompt.md §2/§9's approved ownership (RuntimeServices
	// owns VideoPlaybackService) — moved ahead of SceneManager setup/
	// activation (Blob First Complete Production Migration): blobScene_
	// consumes runtimeServices_.video() directly (the ONE canonical
	// instance — see BlobProductionScene's constructor comment for why
	// this must never be a second/local instance), so the video service
	// must be configured before the scene that reads it is set up and
	// activated below.
	VideoPlaybackService::Config videoConfig;
	videoConfig.mediaRoot = ofToDataPath("../../../../assets/shared/media", true);
	// Clips uploaded on this device live outside the deployed tree (assets/local), so a deployment never touches them.
	videoConfig.localMediaRoot = ecopunk::localMediaRoot();
	// Dwell policy (VideoSelectionPolicy.h): 30 s minimum dwell; long clips
	// (> 2 x 120 s) play 120 s resume windows that advance across visits.
	videoConfig.holdDurationSeconds = 30.0f;
	videoConfig.maxDwellSeconds = 120.0f;
	videoConfig.automaticAdvance = true;
	// Verification only: EXPERIENCE_RUNTIME_VIDEO_DWELL="<min>,<max>" scales
	// the policy down so the real catalog (longest clip ~100 s) contains
	// "long" clips. Never set in a normal run.
	if (const char* dwell = std::getenv("EXPERIENCE_RUNTIME_VIDEO_DWELL")) {
		float minDwell = 0.0f;
		float maxDwell = 0.0f;
		if (std::sscanf(dwell, "%f,%f", &minDwell, &maxDwell) == 2 && minDwell > 0.0f && maxDwell >= minDwell) {
			videoConfig.holdDurationSeconds = minDwell;
			videoConfig.maxDwellSeconds = maxDwell;
			ofLogWarning("ExperienceRuntime") << "verification dwell override: min " << minDwell << " s, max " << maxDwell << " s";
		}
	}
	// Verification only (OC-003 attribution): EXPERIENCE_RUNTIME_VIDEO_STARTUP_MEDIA_ID=<canonical mediaId> selects the
	// startup item through the normal selection policy; an unknown/unplayable id is rejected visibly (no fallback).
	// Unset = unchanged random startup. Never set in a normal run.
	if (const char* id = std::getenv("EXPERIENCE_RUNTIME_VIDEO_STARTUP_MEDIA_ID")) {
		if (*id) {
			videoConfig.verificationStartupMediaId = id;
			ofLogWarning("ExperienceRuntime") << "verification startup media override: " << id;
		}
	}
	runtimeServices_.setup(videoConfig);

	// Whether the production scene pair (vs. the tooling-only FakeScene) is
	// what gets set up/activated below is decided by the CALLER, before this
	// method runs — see installBlobProductionScene()'s own comment for why
	// (GlRestorationHarness must keep exercising FakeScene unmodified).

	// SceneServices construction.
	//
	// Engineering Session 2 §3.1 — exact meaning, documented here per that
	// task's instruction, near the public contract and this runtime setup
	// path:
	//
	//   SceneServices::canvasSize        = canonical runtime composition canvas
	//   IEcopunkScene::nativeRenderSize() = active scene native render size
	//   ExperienceRuntime scene FBO size  = active scene native render size
	//
	// canvasSize is NOT a synonym for the scene FBO size — the FBO always
	// follows nativeRenderSize() (see below, "glm::ivec2 nativeSize =
	// sceneManager_.activeSceneNativeRenderSize()"), deliberately
	// independent of whatever canvasSize reports. For the current product
	// the canonical composition canvas is 1280x720 (FakeScene reports a
	// deliberately different 320x180 nativeRenderSize() to prove this
	// independence holds in code, not just in comments).
	SceneServices services;
	services.canvasSize = glm::ivec2(1280, 720);

	// Canonical-shaped paths per Scene-HUD-Contract-v1.md §12's asset
	// tree. sharedMediaRoot resolves to the REAL canonical media root
	// (assets/shared/media/, Shared Video Playback Engineering Session 2,
	// Task C); videoConfig.mediaRoot above is populated independently, since
	// VideoPlaybackService takes an already-OF-resolved path via its own
	// Config. RT-003: sceneAssetRoot is filled in per scene by SceneManager
	// ("assets/scenes/<sceneId>/", derived from each registered scene's own
	// stable ID when that scene is set up) — still an inert, unread value
	// for every current scene.
	services.sceneAssetRoot = "";
	services.sharedMediaRoot = ofToDataPath("../../../../assets/shared/media", true);
	services.sharedEffectAssetRoot = "assets/shared/video-effects/";

	// PerfInstrumentation does not exist anywhere in this repo yet — left
	// null rather than invented here.
	services.perf = nullptr;

	sceneManager_.setup(services);        // sets up the startup scene only
	sceneManager_.activateScene();        // caches SceneCapabilities exactly once here

	// Temporal's immutable ambient textures are prepared here, once, before
	// the first frame — not on the first switch into Temporal, where loading
	// them froze the runtime for ~1.6 s. Scene setup/activation stay lazy and
	// unchanged (SceneManager still sets Temporal up on first use).
	if (productionScenesInstalled_) {
		temporalScene_.prepareImmutableAssets();
	}

	glm::ivec2 nativeSize = sceneManager_.activeSceneNativeRenderSize();
	sceneFbo_.allocate(nativeSize.x, nativeSize.y, GL_RGBA);
	presentationCounters_.sceneFboAllocations++;

	// Colour acquisition: CPU RAW is the only source. It reduces the decoder's CPU-resident frame (no GPU work,
	// no second decoder) and publishes AVG / DOMINANT / VIBRANT as HudFrameData::sceneColorRaw.
	// EXPERIENCE_RUNTIME_CPU_RAW_STATS=1 logs a 10 s statistics line.
	cpuRaw_.setPredominant(true);
	if (const char* v = std::getenv("EXPERIENCE_RUNTIME_CPU_RAW_STATS")) cpuRawStats_ = std::string(v) == "1";

	// Engineering Session 2: real HudCompositor bridge setup — establishes
	// the canonical 1280x720 canvas (see HudCompositorBridge's own header
	// comment for why the window is already sized to match this exactly).
	hudCompositorBridge_.setup();
	{ // HUD-007: pre-generated catalog thumbnails (tools/thumbnails); nothing is generated at runtime.
		const char* root = std::getenv("EXPERIENCE_RUNTIME_THUMBNAIL_ROOT");
		thumbnails_.setRoot(root && *root ? std::string(root) : ofToDataPath("../../../../assets/shared/thumbnails", true));
		thumbnails_.setFallbackRoot(ecopunk::localAssetsRoot() + "/thumbnails"); // device-local clips (media/ keys only)
	}

	// HUD-004 first shell-only skin loader. HUD asset paths reach the
	// compositor through HudAssetPaths, never SceneServices (Scene/HUD
	// Contract v1 §12), resolved the same host-relative way as
	// sharedMediaRoot above. The expected Blueprint pair is supplied
	// explicitly by this caller — the frozen HUD-006 identity (DEC-019) —
	// because the validator deliberately has no default.
	{
		HudAssetPaths hudPaths;
		hudPaths.skinsRoot = ofToDataPath("../../../../assets/hud/skins", true);
		hudskin::SkinManifestValidationPolicy expected;
		expected.expectedBlueprintId = "ecopunk-hud-blueprint";
		expected.expectedBlueprintVersion = 4u; // blueprint 4 (HUD art v6): older skins are rejected (SKIN_BLUEPRINT_VERSION_MISMATCH)
		hudCompositorBridge_.configureSkins(hudPaths, expected);

		// Shell palettes must be loaded before the first applySkin() below.
		loadShellPalettes(ofToDataPath("../../../../assets/hud/themes/shell-palettes.json", true));
		loadClipActivity(ofToDataPath("../../../../assets/shared/clip-activity/clip-activity.json", true));
		loadClipActivity(ecopunk::localAssetsRoot() + "/clip-activity/clip-activity.json", /*append=*/true);

		// Skin selection. EXPERIENCE_RUNTIME_HUD_SKIN (explicit) wins and fixes
		// the skin; otherwise, on normal runs, the day/night schedule picks it
		// by local time. Neither -> functional wireframe, as before. The 'v'
		// key cycles skins live (atomic loader replacement), 'V' resumes the
		// schedule — see ExperienceRuntime::keyPressed.
		if (skinScheduleEnabled_) loadSkinSchedule(ofToDataPath("../../../../assets/hud/skins/skin-schedule.json", true));
		const char* skin = std::getenv("EXPERIENCE_RUNTIME_HUD_SKIN");
		if (skin != nullptr && skin[0] != '\0') {
			envSkinPinned_ = true;
			applySkin(skin, "EXPERIENCE_RUNTIME_HUD_SKIN");
		} else if (skinScheduleEnabled_ && skinSchedule_.valid()) {
			skinAuto_ = true;
			tickSkinSchedule(true);
		} else {
			ofLogNotice("HudSkin") << "no HUD skin selected (EXPERIENCE_RUNTIME_HUD_SKIN unset, no schedule): functional wireframe";
		}
	}

	// Typography: the preset saved by the dev Live Typography Playground applies to the
	// production runtime too (fonts, sizes, per-skin colours). The playground's editing
	// keys and overlay are on only when explicitly requested; EXPERIENCE_RUNTIME_TYPOGRAPHY=off
	// disables the preset (stock HUD fonts).
	{
		const char* dirEnv = std::getenv("EXPERIENCE_RUNTIME_TYPOGRAPHY_DIR");
		const char* offEnv = std::getenv("EXPERIENCE_RUNTIME_TYPOGRAPHY");
		const bool off = !typographyPresetEnabled_ || (offEnv != nullptr && std::string(offEnv) == "off");
		const bool editing = TypographyPlayground::isRequested();
		const std::string dir = dirEnv ? std::string(dirEnv) : ofToDataPath("../../../../assets/hud/dev-typography", true);
		if (editing || (!off && std::filesystem::exists(std::filesystem::path(dir) / "preset.json"))) {
			typography_ = std::make_unique<TypographyPlayground>();
			typography_->load(dir);
			if (!editing) typography_->setApplyOnly();
			hudCompositorBridge_.setLabelTypography(typography_.get());
			typography_->setSkin(currentSkin_, currentSkin_.empty() ? std::string("night") : skinSchedule_.paletteFor(currentSkin_));
			ofLogNotice("Typography") << (editing ? "DEV typography playground ENABLED (EXPERIENCE_RUNTIME_TYPOGRAPHY_PLAYGROUND=1)"
			                                      : "typography preset applied from " + dir);
		}
	}

	// Installation Controls & ENERGY v0.1: settings (validated) and the
	// persistent launch preference. applyMediaCadence() applies the media
	// cadence every frame from here on.
	loadInstallationSettings();
	// System Mode: minimal-theme colours (optional file), then the saved mode. An explicit
	// EXPERIENCE_RUNTIME_HUD_SKIN still wins and fixes the skin for that launch.
	applyButtonLabelMode();
	loadMinimalThemes(ofToDataPath("../../../../assets/hud/themes/minimal-theme.json", true));
	applyInstalledSchedule();                 // saved Light/Dark times (else the installed 07:00 / 19:00) drive everything below
	seedCollections();                        // first run after upgrade: each collection starts as its existing scheduled choice
	if (!envSkinPinned_) resolveStartupLook(); // same schedule calculation as the runtime changeover
	// HUD Layout Profiles Stage 1: optional placement profile, explicit selection only. The canonical
	// layout is the default; an invalid profile is rejected whole and the canonical layout stays.
	// Applied after the skin / system mode so the shell policy sees the final look.
	if (const char* layout = std::getenv("EXPERIENCE_RUNTIME_HUD_LAYOUT")) {
		if (layout[0] != '\0') {
			hudCompositorBridge_.requestLayoutProfile(layout, ofToDataPath("../../../../assets/hud/layout-profiles", true));
		}
	}
	// RT-007 precedence for NATIVE host fullscreen at startup (one authority
	// per launch): an explicit EXPERIENCE_RUNTIME_FULLSCREEN=1/0 wins — main.cpp
	// already created the window in that mode — otherwise the persisted
	// Installation Controls launchFullscreen preference applies. The
	// preference itself is never rewritten by the override.
	if (const auto overrideFullscreen = fullscreenOverrideFromEnv()) {
		ofLogNotice("Presentation") << "EXPERIENCE_RUNTIME_FULLSCREEN=" << (*overrideFullscreen ? "1" : "0")
			<< " overrides launchFullscreen (" << (installation_.settings().launchFullscreen ? "on" : "off") << ")";
	} else if (installation_.settings().launchFullscreen) {
		ofSetFullscreen(true);
		ofLogNotice("Installation") << "launchFullscreen: starting fullscreen";
	}

	setupAdaptiveQuality();

	didSetup_ = true;
}

void ExperienceRuntime::setupAdaptiveQuality() {
	// On by default. "0" is the rollback: no automatic changes; the fixed render-quality choices still apply.
	const char* flag = std::getenv("EXPERIENCE_RUNTIME_ADAPTIVE_QUALITY");
	const bool dynamicAllowed = flag == nullptr || std::string(flag) != "0";
	adaptive_ = std::make_unique<adaptive::AdaptiveQualityRuntime>(
		adaptiveConfigOverride_.value_or(adaptive::AdaptiveQualityRuntime::defaultRuntimeConfig()),
		[](bool warning, const std::string& message) {
			if (warning) ofLogWarning("AdaptiveQuality") << message;
			else ofLogNotice("AdaptiveQuality") << message;
		},
		dynamicAllowed);
	// On by default. "0" is the rollback: Optical Lens stays unregistered (authored density only).
	const char* opticalFlag = std::getenv("EXPERIENCE_RUNTIME_OPTICAL_TIERS");
	const bool opticalTiers = opticalFlag == nullptr || std::string(opticalFlag) != "0";
	if (productionScenesInstalled_) {
		// Phosphor Contours: reduced profiles exist in PiSafe quality only (that setting is their opt-in).
		adaptive_->registerScene(PhosphorContoursScene::kSceneId,
			{{PhosphorContoursScene::kProfileOriginal, 100, true, true, true}, {PhosphorContoursScene::kProfileBalanced, 56, true, true, true},
				{PhosphorContoursScene::kProfilePerformance, 25, true, true, true}},
			{{"original", PhosphorContoursScene::kProfileOriginal}, {"balanced", PhosphorContoursScene::kProfileBalanced},
				{"performance", PhosphorContoursScene::kProfilePerformance}},
			&phosphorContoursScene_);
		if (opticalTiers) {
			// Every mode has the authored look only, except those with a lens-count or ball-size limit (costs order the profiles).
			adaptive_->registerScene(OpticalLensScene::kSceneId, {{OpticalLensScene::kProfileOriginal, 100, false, true, false}},
				{{"original", OpticalLensScene::kProfileOriginal}, {"balanced", OpticalLensScene::kProfileBalanced},
					{"performance", OpticalLensScene::kProfileAggressive}},
				&opticalLensScene_);
			for (const char* mode : {"rising_bubbles", "pill_rows", "metaballs"}) {
				adaptive_->registerCapability(OpticalLensScene::kSceneId, mode,
					{{OpticalLensScene::kProfileOriginal, 100, false, true, false}, {OpticalLensScene::kProfileBalanced, 75, false, true, false},
						{OpticalLensScene::kProfileAggressive, 50, false, true, false}});
			}
		}
	}
	// On by default. "0" is the rollback: Symbiotic Optics stays unregistered (original paths only). Experimental:
	// no hardware qualification stands behind these levels. Basic Mirror has the original path only.
	const char* symbioticFlag = std::getenv("EXPERIENCE_RUNTIME_SYMBIOTIC_TIERS");
	if (productionScenesInstalled_ && (symbioticFlag == nullptr || std::string(symbioticFlag) != "0")) {
		adaptive_->registerScene(SymbioticOpticsScene::kSceneId, {{SymbioticOpticsScene::kProfileOriginal, 100, false, true, false}},
			{{"original", SymbioticOpticsScene::kProfileOriginal}, {"balanced", SymbioticOpticsScene::kProfileBalanced},
				{"performance", SymbioticOpticsScene::kProfileAggressive}},
			&symbioticOpticsScene_);
		for (int m = 0; m < symbio::kModes; ++m) {
			if (!symbio::Director::modeHasQualityPaths(m)) continue;
			adaptive_->registerCapability(SymbioticOpticsScene::kSceneId, symbio::Director::modeId(m),
				{{SymbioticOpticsScene::kProfileOriginal, 100, false, true, true}, {SymbioticOpticsScene::kProfileBalanced, 70, false, true, true},
					{SymbioticOpticsScene::kProfileAggressive, 45, false, true, true}});
		}
	}
	// Morphogenic Atlas: leaf-budget tiers (32/20/12 cells, overlay work). On by default; "0" is the rollback.
	// Experimental: no hardware qualification stands behind these caps. No GPU resource is reallocated by a change.
	const char* morphoFlag = std::getenv("EXPERIENCE_RUNTIME_MORPHO_TIERS");
	if (productionScenesInstalled_ && (morphoFlag == nullptr || std::string(morphoFlag) != "0")) {
		adaptive_->registerScene(MorphogenicAtlasScene::kSceneId,
			{{MorphogenicAtlasScene::kProfileNormal, 100, false, true, true}, {MorphogenicAtlasScene::kProfileBalanced, 60, false, true, true},
				{MorphogenicAtlasScene::kProfileAggressive, 35, false, true, true}},
			{{"original", MorphogenicAtlasScene::kProfileNormal}, {"balanced", MorphogenicAtlasScene::kProfileBalanced},
				{"performance", MorphogenicAtlasScene::kProfileAggressive}},
			&morphogenicAtlasScene_);
	}
	// Render-scale candidates without hardware qualification: OFF unless "1", per scene. While off the scene is not
	// registered at all, so no setting (dynamic included) can change it.
	const auto optedIn = [](const char* name) { const char* v = std::getenv(name); return v != nullptr && std::string(v) == "1"; };
	if (productionScenesInstalled_ && optedIn("EXPERIENCE_RUNTIME_MOSAIC_TIERS")) {
		adaptive_->registerScene(MosaicAssemblyScene::kSceneId, renderscale::profiles(), renderscale::profileBySetting(), &mosaicAssemblyScene_);
		ofLogNotice("AdaptiveQuality") << "Mosaic Assembly render-scale levels enabled (unqualified, test only)";
	}
	if (productionScenesInstalled_ && optedIn("EXPERIENCE_RUNTIME_SHRED_TIERS")) {
		adaptive_->registerScene(ShredReconstructionScene::kSceneId, renderscale::profiles(), renderscale::profileBySetting(), &shredReconstructionScene_);
		ofLogNotice("AdaptiveQuality") << "Shred Reconstruction render-scale levels enabled (unqualified, test only)";
	}
	const char* synthetic = std::getenv("EXPERIENCE_RUNTIME_VITALS_SYNTHETIC"); // same condition as RuntimeTelemetryCollector
	adaptiveIgnoreTemperature_ = synthetic != nullptr && *synthetic != '\0';
	ofLogNotice("AdaptiveQuality") << "dynamic quality " << (dynamicAllowed ? "available" : "disabled by environment")
		<< (opticalTiers ? "" : "; Optical Lens levels disabled by environment")
		<< " (uncalibrated thresholds; not thermal protection)" << (adaptiveIgnoreTemperature_ ? "; synthetic vitals: temperature ignored" : "");
}

bool ExperienceRuntime::loadSkinSchedule(const std::string& path) {
	ofJson j;
	try {
		if (ofFile::doesFileExist(path, false)) j = ofLoadJson(path);
	} catch (...) {
		j = ofJson();
	}
	if (!j.is_object()) {
		ofLogNotice("HudSkin") << "no skin schedule at " << path;
		return false;
	}
	HudSkinSchedule s;
	if (auto m = HudSkinSchedule::parseClock(j.value("dayStart", std::string("07:00")))) s.dayStartMinute = *m;
	if (auto m = HudSkinSchedule::parseClock(j.value("nightStart", std::string("19:00")))) s.nightStartMinute = *m;
	auto readGroup = [&](const char* key, HudSkinSchedule::Group& g, const char* defaultPalette) {
		g.palette = defaultPalette;
		if (!j.contains(key) || !j[key].is_object()) return;
		g.palette = j[key].value("palette", std::string(defaultPalette));
		if (j[key].contains("skins") && j[key]["skins"].is_array()) {
			for (const auto& id : j[key]["skins"]) if (id.is_string()) g.skins.push_back(id.get<std::string>());
		}
	};
	readGroup("day", s.day, "day");
	readGroup("night", s.night, "night");
	skinSchedule_ = s;
	ofLogNotice("HudSkin") << "skin schedule: day " << s.day.skins.size() << " skin(s) from " << s.dayStartMinute / 60 << ":"
		<< ofToString(s.dayStartMinute % 60, 2, '0') << ", night " << s.night.skins.size() << " skin(s) from "
		<< s.nightStartMinute / 60 << ":" << ofToString(s.nightStartMinute % 60, 2, '0');
	return s.valid();
}

bool ExperienceRuntime::applySkin(const std::string& skinId, const std::string& reason) {
	if (skinId.empty()) return false;
	const auto outcome = hudCompositorBridge_.requestSkin(skinId); // atomic: a failure keeps the current skin
	if (outcome.activated) {
		leaveMinimal(); // a skin replaces the minimal look (viewport style, typography preset)
		currentSkin_ = skinId;
		const std::string palette = skinSchedule_.paletteFor(skinId);
		const auto shell = shellPalettes_.find(skinId);
		if (shell != shellPalettes_.end()) {
			const shelltheme::Tokens t = shelltheme::derive(shell->second);
			auto col = [](const shelltheme::Rgba& c) { return ofColor(c.r, c.g, c.b, c.a); };
			hudpresent::HudWidgetColors colors = hudpresent::hudPaletteNamed(palette); // keeps daytime/button settings
			colors.primary = col(t.primary);
			colors.secondary = col(t.secondary);
			colors.accent = col(t.accent);
			colors.muted = col(t.muted);
			colors.caption = col(t.caption);
			colors.background = col(t.panel);
			colors.surface = ofColor(shell->second.surface.r, shell->second.surface.g, shell->second.surface.b);
			colors.warning = col(t.warning);
			colors.dataA = col(t.dataA);
			colors.dataB = col(t.dataB);
			colors.shadow = col(t.shadow);
			if (shell->second.mode == shelltheme::Mode::Dark) colors.buttonText = col(t.primary); // light labels on the dark baked faces; day keeps its own
			hudCompositorBridge_.setColors(colors);
			// Under the video inside the media screen; skins draw their own frame, so the border stays off.
			hudCompositorBridge_.setViewportStyle(ofColor(t.viewportBacking.r, t.viewportBacking.g, t.viewportBacking.b, 255), col(t.border), false);
		} else {
			hudCompositorBridge_.setColors(hudpresent::hudPaletteNamed(palette));
		}
		if (typography_) typography_->setSkin(skinId, palette);
		ofLogNotice("HudSkin") << "skin '" << skinId << "' (" << palette << " palette) — " << reason;
	}
	return outcome.activated;
}

void ExperienceRuntime::applyButtonLabelMode() {
	const std::string& v = installation_.settings().buttonLabels;
	hudCompositorBridge_.setButtonLabelMode(v == "icon" ? 1 : v == "both" ? 2 : 0);
}

void ExperienceRuntime::leaveMinimal() {
	if (!minimalActive_) return;
	minimalActive_ = false;
	canvasBackground_ = ofColor(12, 12, 12);
	hudCompositorBridge_.setViewportStyle(ofColor(20, 26, 24, 255), ofColor(255), false);
	if (typography_) hudCompositorBridge_.setLabelTypography(typography_.get());
}

bool ExperienceRuntime::applySystemMode(const std::string& modeId, const std::string& reason) {
	if (modeId == "auto") {
		leaveMinimal();
		if (skinSchedule_.valid()) {
			skinAuto_ = true;
			tickSkinSchedule(true);
		}
		ofLogNotice("SystemMode") << "auto (day/night skins) — " << reason;
		return true;
	}
	if (const auto minimal = minimaltheme::parseMinimalId(modeId)) {
		const installation::Settings& s = installation_.settings();
		const int bg = minimal->group == minimaltheme::Group::Dark ? s.minimalBackgroundDark : s.minimalBackgroundLight;
		const auto d = minimaltheme::resolve(themes_, modeId, bg);
		if (!d) {
			ofLogWarning("SystemMode") << "unknown minimal theme '" << modeId << "'; keeping the current look";
			return false;
		}
		auto col = [](const minimaltheme::Rgba& c) { return ofColor(c.r, c.g, c.b, c.a); };
		skinAuto_ = false;
		hudCompositorBridge_.clearSkin();
		currentSkin_.clear();
		hudpresent::HudWidgetColors colors;
		colors.primary = col(d->primary);
		colors.secondary = col(d->secondary);
		colors.accent = col(d->accent);
		colors.muted = col(d->muted);
		colors.caption = col(d->caption);
		colors.background = col(d->panel);
		colors.surface = ofColor(d->background.r, d->background.g, d->background.b);
		colors.warning = col(d->warning);
		colors.shadow = col(d->shadow);
		colors.buttonText = col(d->buttonText);
		colors.buttonShadow = col(d->buttonShadow);
		hudCompositorBridge_.setColors(colors);
		hudCompositorBridge_.setViewportStyle(ofColor(d->viewportBacking.r, d->viewportBacking.g, d->viewportBacking.b, 255), col(d->border), true);
		canvasBackground_ = ofColor(d->background.r, d->background.g, d->background.b);
		hudCompositorBridge_.setLabelTypography(nullptr); // native bitmap look: no typography preset
		minimalActive_ = true;
		ofLogNotice("SystemMode") << modeId << " (background " << bg << ") — " << reason;
		return true;
	}
	// A skin package id.
	skinAuto_ = false;
	const bool ok = applySkin(modeId, reason);
	if (!ok) ofLogWarning("SystemMode") << "skin '" << modeId << "' could not be applied; keeping the current look";
	return ok;
}

void ExperienceRuntime::tickThemeFile(float dt) {
	themeCheckSeconds_ += dt;
	if (themeCheckSeconds_ < 1.0f || themePath_.empty()) return;
	themeCheckSeconds_ = 0.0f;
	std::error_code ec;
	const auto mtime = std::filesystem::last_write_time(themePath_, ec);
	if (ec || mtime == themeMtime_) return;
	loadMinimalThemes(themePath_); // records the new mtime; an invalid file keeps the previous themes
	if (minimalActive_) applySystemMode(installation_.settings().systemMode, "theme file changed");
}

void ExperienceRuntime::loadMinimalThemes(const std::string& path) {
	themePath_ = path;
	{
		std::error_code ec;
		const auto mtime = std::filesystem::last_write_time(path, ec);
		if (!ec) themeMtime_ = mtime;
	}
	if (!ofFile::doesFileExist(path, false)) return;
	ofJson j = ofLoadJson(path);
	if (!j.is_object()) { ofLogWarning("SystemMode") << "minimal theme file is not an object; defaults kept: " << path; return; }
	minimaltheme::ThemeSet t = minimaltheme::ThemeSet::defaults();
	int applied = 0;
	for (const auto g : {minimaltheme::Group::Light, minimaltheme::Group::Dark}) {
		const char* key = minimaltheme::groupKey(g);
		if (!j.contains(key) || !j[key].is_object()) continue;
		const ofJson& gj = j[key];
		if (gj.contains("primaries") && gj["primaries"].is_object()) {
			for (auto& hue : t.group(g).hues) {
				if (!gj["primaries"].contains(hue.id) || !gj["primaries"][hue.id].is_string()) continue;
				if (const auto rgb = minimaltheme::parseHex(gj["primaries"][hue.id].get<std::string>())) { hue.primary = *rgb; ++applied; }
				else ofLogWarning("SystemMode") << key << ".primaries." << hue.id << ": not a #RRGGBB colour; default kept";
			}
		}
		if (gj.contains("backgrounds") && gj["backgrounds"].is_array()) {
			std::vector<minimaltheme::Background> bgs;
			for (const auto& b : gj["backgrounds"]) {
				if (!b.is_object() || !b.contains("name") || !b["name"].is_string() || !b.contains("hex") || !b["hex"].is_string()) continue;
				if (const auto rgb = minimaltheme::parseHex(b["hex"].get<std::string>())) bgs.push_back({b["name"].get<std::string>(), *rgb});
			}
			if (!bgs.empty() && static_cast<int>(bgs.size()) <= installation::kMaxMinimalBackgrounds) { t.group(g).backgrounds = bgs; ++applied; }
		}
	}
	themes_ = t;
	ofLogNotice("SystemMode") << "minimal themes loaded from " << path << " (" << applied << " value(s) applied)";
}

void ExperienceRuntime::loadShellPalettes(const std::string& path) {
	shellPalettes_.clear();
	if (!ofFile::doesFileExist(path, false)) return;
	ofJson j;
	try { j = ofLoadJson(path); } catch (...) { j = ofJson(); }
	if (!j.is_object() || !j.contains("skins") || !j["skins"].is_object()) {
		ofLogWarning("HudSkin") << "shell palette file has no \"skins\" object; built-in palettes kept: " << path;
		return;
	}
	auto hex = [](const ofJson& o, const char* key) -> std::optional<shelltheme::Rgb> {
		if (!o.contains(key) || !o[key].is_string()) return std::nullopt;
		return shelltheme::parseHex(o[key].get<std::string>());
	};
	for (auto it = j["skins"].begin(); it != j["skins"].end(); ++it) {
		const ofJson& e = it.value();
		const auto primary = hex(e, "primary");
		const auto surface = hex(e, "surface");
		if (!e.is_object() || !primary || !surface) {
			ofLogWarning("HudSkin") << "shell palette '" << it.key() << "' needs #RRGGBB \"primary\" and \"surface\"; skipped";
			continue;
		}
		shelltheme::Seeds s;
		s.mode = e.value("mode", std::string("dark")) == "light" ? shelltheme::Mode::Light : shelltheme::Mode::Dark;
		s.primary = *primary;
		s.surface = *surface;
		s.secondary = hex(e, "secondary");
		if (e.contains("overrides") && e["overrides"].is_object()) {
			for (auto o = e["overrides"].begin(); o != e["overrides"].end(); ++o) {
				if (!o.value().is_string()) continue;
				if (const auto rgb = shelltheme::parseHex(o.value().get<std::string>())) s.overrides[o.key()] = *rgb;
				else ofLogWarning("HudSkin") << "shell palette '" << it.key() << "' override '" << o.key() << "' is not #RRGGBB; ignored";
			}
		}
		shellPalettes_[it.key()] = s;
	}
	ofLogNotice("HudSkin") << "shell palettes loaded from " << path << " (" << shellPalettes_.size() << " skin(s))";
}

void ExperienceRuntime::loadClipActivity(const std::string& path, bool append) {
	if (!append) {
		clipActivityIndex_.clear();
		clipActivityEnabled_ = false;
	}
	const char* off = std::getenv("EXPERIENCE_RUNTIME_CLIP_ACTIVITY");
	if (off != nullptr && std::string(off) == "0") {
		ofLogNotice("ClipActivity") << "disabled (EXPERIENCE_RUNTIME_CLIP_ACTIVITY=0)";
		return;
	}
	if (!ofFile::doesFileExist(path, false)) {
		if (append) return; // the device-local file only exists after the first upload
		ofLogNotice("ClipActivity") << "no clip-activity file at " << path << "; scene.visual.activity stays unavailable unless the live probe is enabled";
		return;
	}
	ofJson j;
	try { j = ofLoadJson(path); } catch (...) { j = ofJson(); }
	if (!j.is_object() || j.value("schemaVersion", 0) != 1 || !j.contains("clips") || !j["clips"].is_object()) {
		ofLogWarning("ClipActivity") << "unreadable or unsupported clip-activity file; ignored: " << path;
		return;
	}
	const double step = j.value("stepSeconds", 0.0);
	int skipped = 0;
	for (auto it = j["clips"].begin(); it != j["clips"].end(); ++it) {
		const ofJson& c = it.value();
		clipactivity::Curve curve;
		curve.stepSeconds = step;
		curve.durationSeconds = c.is_object() ? c.value("durationSeconds", 0.0) : 0.0;
		if (c.is_object() && c.contains("raw") && c["raw"].is_array()) {
			curve.raw.reserve(c["raw"].size());
			for (const auto& v : c["raw"]) curve.raw.push_back(v.is_number() ? v.get<float>() : -1.0f);
		}
		if (!clipActivityIndex_.add(it.key(), std::move(curve))) ++skipped;
	}
	clipActivityEnabled_ = !clipActivityIndex_.empty();
	ofLogNotice("ClipActivity") << "loaded " << clipActivityIndex_.size() << " clip curve(s) from " << path << (skipped ? " (" + ofToString(skipped) + " invalid skipped)" : std::string());
}

std::time_t ExperienceRuntime::nowEpoch() const { return clockOverride_ ? clockOverride_() : std::time(nullptr); }

int ExperienceRuntime::localMinuteNow() const {
	const std::time_t now = nowEpoch();
	std::tm local{};
	localtime_r(&now, &local);
	return local.tm_hour * 60 + local.tm_min;
}

void ExperienceRuntime::tickSkinSchedule(bool force) {
	if (envSkinPinned_) return;
	// A manual choice (Appearance > Use now) holds until the next changeover; reaching it hands control back.
	const long long holdUntil = installation_.settings().manualHoldUntil;
	if (holdUntil > 0) {
		if (static_cast<long long>(nowEpoch()) < holdUntil) return;
		endManualHold();
		skinAuto_ = !minimalActive_;
		force = true;
	}
	if (!skinAuto_ && !minimalActive_) return; // dev 'v' pin
	const HudSkinSchedule::Period p = skinSchedule_.periodAt(localMinuteNow());
	const long long slot = rotationSlot(); // moves only when interval shuffle is on
	if (!force && skinPeriod_ && *skinPeriod_ == p && skinSlot_ && *skinSlot_ == slot) return;
	skinPeriod_ = p;
	skinSlot_ = slot;
	applyScheduledLook(p, std::string("schedule: ") + (p == HudSkinSchedule::Period::Day ? "light" : "dark"));
}

// -- Admin > Appearance ------------------------------------------------------------------------
// Installed theme ids of one collection (presentation x period): the eligible universe for its rotation.
std::vector<std::string> ExperienceRuntime::availableThemeIds(appearance::Presentation pres, appearance::Period per) const {
	std::vector<std::string> ids;
	for (const auto& t : appearanceInventory()) {
		if (t.presentation == pres && (per == appearance::Period::Light ? t.light : t.dark)) ids.push_back(t.id);
	}
	return ids;
}

void ExperienceRuntime::saveCollection(int collection, const rotation::CollectionState& state) {
	installation::Request r;
	r.kind = installation::Request::Kind::SetCollection;
	r.collection = collection;
	r.collectionState = state;
	installation_.submit(r);
	if (installationLoaded_ && installation_.takeSettingsChanged()) saveInstallationSettings();
}

// The scheduled theme of the period in progress, for the active presentation. Idempotent within a period
// (see ThemeRotation.h): it draws only at an actual changeover, or the first time after a missed one, so
// startup, Resume and Use now only ever restore the stored pick. "" -> use the existing scheduled fallback.
std::string ExperienceRuntime::scheduledThemeFor(HudSkinSchedule::Period p) {
	if (!installationLoaded_) return std::string(); // settings not read yet: nothing to draw from, nothing to persist
	const appearance::Presentation pres = minimalActive_ ? appearance::Presentation::Minimal : appearance::Presentation::Skins;
	const appearance::Period per = appearance::toPeriod(p);
	const int ci = appearance::collectionIndex(pres, per);
	rotation::CollectionState st = installation_.settings().collections[ci];
	const rotation::IndexSource pick = [this](size_t n) { return std::uniform_int_distribution<size_t>(0, n - 1)(rotationRng_); };
	bool drew = false;
	const std::string id = rotation::scheduledPick(st, availableThemeIds(pres, per), static_cast<long long>(skinSchedule_.periodStartEpoch(nowEpoch())), rotationSlot(), pick, &drew);
	if (drew) {
		saveCollection(ci, st);
		ofLogNotice("Appearance") << appearance::collectionName(ci) << " rotation: pick '" << id << "' (slot " << st.slot << ", " << st.bag.size() << " left in this cycle)";
	}
	return id;
}

long long ExperienceRuntime::rotationSlot() const {
	const int interval = installation_.settings().shuffleIntervalMinutes;
	if (interval <= 0) return 0; // shuffle off: only a changeover draws
	const std::time_t now = nowEpoch();
	return std::max<long long>(0, (static_cast<long long>(now) - static_cast<long long>(skinSchedule_.periodStartEpoch(now))) / (static_cast<long long>(interval) * 60));
}

int ExperienceRuntime::nextShuffleMinutes() const {
	const int interval = installation_.settings().shuffleIntervalMinutes;
	const std::time_t now = nowEpoch();
	if (interval <= 0 || installation_.settings().manualHoldUntil > static_cast<long long>(now)) return -1;
	const long long step = static_cast<long long>(interval) * 60;
	const long long elapsed = static_cast<long long>(now) - static_cast<long long>(skinSchedule_.periodStartEpoch(now));
	const long long remaining = step - elapsed % step;
	if (remaining >= static_cast<long long>(skinSchedule_.nextChangeEpoch(now)) - static_cast<long long>(now)) return -1; // the changeover comes first
	return static_cast<int>((remaining + 59) / 60);
}

// After an edit that moves the period start or the slot size (schedule times, interval), carry every pick of the
// period in progress to the new stamp/slot so the edit alone never triggers a draw or changes the look.
void ExperienceRuntime::rebaseRotation(long long oldStamp) {
	const long long newStamp = static_cast<long long>(skinSchedule_.periodStartEpoch(nowEpoch()));
	const long long newSlot = rotationSlot();
	for (int ci = 0; ci < rotation::kCollectionCount; ++ci) {
		rotation::CollectionState st = installation_.settings().collections[ci];
		if (st.members.empty() || st.stamp != oldStamp || (st.stamp == newStamp && st.slot == newSlot)) continue;
		st.stamp = newStamp;
		st.slot = newSlot;
		saveCollection(ci, st);
	}
	skinSlot_ = newSlot;
}

// First run after upgrade: every unseeded collection gets its EXISTING effective scheduled choice, so an
// operator who never edits collections keeps the previous behaviour exactly.
void ExperienceRuntime::seedCollections() {
	bool any = false;
	for (int ci = 0; ci < rotation::kCollectionCount; ++ci) {
		if (!installation_.settings().collections[ci].members.empty()) continue;
		const bool skins = ci < 2;
		const bool light = ci % 2 == 0;
		std::string id;
		if (skins) {
			id = skinSchedule_.autoSkin(light ? HudSkinSchedule::Period::Day : HudSkinSchedule::Period::Night);
		} else {
			const minimaltheme::Group g = light ? minimaltheme::Group::Light : minimaltheme::Group::Dark;
			const auto cur = minimaltheme::parseMinimalId(installation_.settings().systemMode); // the hue that followed the schedule before
			const auto& hues = themes_.group(g).hues;
			const std::string hue = cur ? cur->hue : (hues.empty() ? std::string() : hues.front().id);
			if (!hue.empty()) id = minimaltheme::minimalModeId(g, hue);
		}
		if (id.empty()) continue; // nothing installed for it: stays unseeded, the scheduled fallback applies
		rotation::CollectionState st;
		st.members = {id};
		installation::Request r;
		r.kind = installation::Request::Kind::SetCollection;
		r.collection = ci;
		r.collectionState = st;
		installation_.submit(r);
		any = true;
		ofLogNotice("Appearance") << "seeded " << appearance::collectionName(ci) << " rotation with '" << id << "'";
	}
	if (any && installation_.takeSettingsChanged()) saveInstallationSettings();
}

void ExperienceRuntime::applyScheduledLook(HudSkinSchedule::Period p, const std::string& reason) {
	if (minimalActive_) {
		const auto cur = minimaltheme::parseMinimalId(installation_.settings().systemMode);
		const std::string hue = cur ? cur->hue : std::string("mono");
		std::string id = scheduledThemeFor(p);
		if (id.empty()) id = minimaltheme::minimalModeId(p == HudSkinSchedule::Period::Day ? minimaltheme::Group::Light : minimaltheme::Group::Dark, hue);
		if (id != installation_.settings().systemMode) {
			if (applySystemMode(id, reason)) {
				installation::Request r; r.kind = installation::Request::Kind::SetSystemMode; r.text = id;
				installation_.submit(r);
			}
		}
	} else {
		if (installationLoaded_) { // never persist before the saved settings have been read (the first tick runs earlier)
			installation::Request r; r.kind = installation::Request::Kind::SetSystemMode; r.text = "auto";
			installation_.submit(r);
		}
		skinAuto_ = true;
		std::string skin = scheduledThemeFor(p);
		if (skin.empty()) skin = skinSchedule_.autoSkin(p);
		if (!skin.empty() && skin != currentSkin_) applySkin(skin, reason);
	}
	if (installationLoaded_ && installation_.takeSettingsChanged()) saveInstallationSettings();
}

void ExperienceRuntime::endManualHold() {
	if (installation_.settings().manualHoldUntil == 0) return;
	installation::Request r; r.kind = installation::Request::Kind::SetManualHold; r.holdUntil = 0;
	installation_.submit(r);
	if (installation_.takeSettingsChanged()) saveInstallationSettings();
}

void ExperienceRuntime::applyInstalledSchedule() {
	const installation::Settings& s = installation_.settings();
	if (s.lightStartMinute >= 0 && s.darkStartMinute >= 0) {
		skinSchedule_.dayStartMinute = s.lightStartMinute;
		skinSchedule_.nightStartMinute = s.darkStartMinute;
	} // else: never saved -> keep the installed skin-schedule.json (or built-in 07:00 / 19:00) values
	ofLogNotice("Appearance") << "light starts " << HudSkinSchedule::formatClock(skinSchedule_.dayStartMinute)
		<< ", dark starts " << HudSkinSchedule::formatClock(skinSchedule_.nightStartMinute)
		<< (s.lightStartMinute >= 0 ? " (saved)" : " (installed defaults)");
}

void ExperienceRuntime::resolveStartupLook() {
	const std::string mode = installation_.settings().systemMode;
	if (installation_.settings().manualHoldUntil > 0 && static_cast<long long>(nowEpoch()) >= installation_.settings().manualHoldUntil) {
		endManualHold(); // the changeover passed while the runtime was off
	}
	const bool held = installation_.settings().manualHoldUntil > 0;
	const HudSkinSchedule::Period p = skinSchedule_.periodAt(localMinuteNow());
	skinPeriod_ = p;
	if (held && mode != "auto") { // a manual choice still holding: restore it exactly
		applySystemMode(mode, "saved setting (manual choice still holding)");
		return;
	}
	if (minimaltheme::isMinimalId(mode) && applySystemMode(mode, "saved setting")) {
		applyScheduledLook(p, "startup schedule"); // Minimal presentation: the scheduled group for this period
		return;
	}
	skinAuto_ = true; // Skins presentation (auto, or a saved skin id from before manual choices held)
	if (skinSchedule_.valid()) applyScheduledLook(p, "startup schedule");
}

void ExperienceRuntime::openAppearancePage() {
	if (appearancePage_.isOpen() || !settingsPage_.isOpen()) return;
	appearanceThemes_ = appearanceInventory();
	appearanceStatus_.clear();
	appearanceStatusFailed_ = false;
	lastAppearanceOkAt_ = steadySeconds(); // swallow the OK (and its key-repeat) that opened the page
	appearance::Context c;
	c.themes = appearanceThemes_;
	c.onScreenId = minimalActive_ ? installation_.settings().systemMode : currentSkin_;
	c.presentation = minimalActive_ ? appearance::Presentation::Minimal : appearance::Presentation::Skins;
	c.nowMinute = localMinuteNow();
	c.lightStartMinute = skinSchedule_.dayStartMinute;
	c.darkStartMinute = skinSchedule_.nightStartMinute;
	c.held = installation_.settings().manualHoldUntil > static_cast<long long>(nowEpoch());
	for (int i = 0; i < rotation::kCollectionCount; ++i) c.collections[i] = installation_.settings().collections[i].members;
	c.shuffleMinutes = installation_.settings().shuffleIntervalMinutes;
	c.nextShuffleMinutes = nextShuffleMinutes();
	appearancePage_.open(c);
	ofLogNotice("Appearance") << "page opened (" << appearanceThemes_.size() << " themes)";
}

void ExperienceRuntime::closeAppearancePage() {
	if (!appearancePage_.isOpen()) return;
	appearancePage_.close();
	releaseAppearancePreviews();
	lastOkInputAt_ = steadySeconds(); // the closing OK must not re-activate the Settings row underneath
	ofLogNotice("Appearance") << "page closed";
}

std::vector<appearance::Theme> ExperienceRuntime::appearanceInventory() const {
	const std::string root = ofToDataPath("../../../../assets/hud/previews", true);
	std::vector<appearance::Theme> v;
	auto addPreviews = [&](appearance::Theme& t) {
		t.previewPath = root + "/" + t.id + ".png";
		t.largePath = root + "/" + t.id + ".large.png";
	};
	auto listed = [](const std::vector<std::string>& skins, const std::string& id) { return std::find(skins.begin(), skins.end(), id) != skins.end(); };
	for (const auto& id : skinSchedule_.allSkins()) {
		appearance::Theme t;
		t.id = id;
		t.label = minimaltheme::skinLabel(id);
		t.presentation = appearance::Presentation::Skins;
		t.light = listed(skinSchedule_.day.skins, id);
		t.dark = listed(skinSchedule_.night.skins, id);
		addPreviews(t);
		v.push_back(std::move(t));
	}
	for (const auto g : {minimaltheme::Group::Light, minimaltheme::Group::Dark}) {
		for (const auto& h : themes_.group(g).hues) {
			appearance::Theme t;
			t.id = minimaltheme::minimalModeId(g, h.id);
			t.label = h.label;
			t.presentation = appearance::Presentation::Minimal;
			t.light = g == minimaltheme::Group::Light;
			t.dark = g == minimaltheme::Group::Dark;
			addPreviews(t);
			v.push_back(std::move(t));
		}
	}
	return v;
}

void ExperienceRuntime::refreshAppearanceContext() {
	appearance::Context c;
	c.themes = appearanceThemes_;
	c.onScreenId = minimalActive_ ? installation_.settings().systemMode : currentSkin_;
	c.presentation = minimalActive_ ? appearance::Presentation::Minimal : appearance::Presentation::Skins;
	c.nowMinute = localMinuteNow();
	c.lightStartMinute = skinSchedule_.dayStartMinute;
	c.darkStartMinute = skinSchedule_.nightStartMinute;
	c.held = installation_.settings().manualHoldUntil > static_cast<long long>(nowEpoch());
	for (int i = 0; i < rotation::kCollectionCount; ++i) c.collections[i] = installation_.settings().collections[i].members;
	c.shuffleMinutes = installation_.settings().shuffleIntervalMinutes;
	c.nextShuffleMinutes = nextShuffleMinutes();
	c.status = appearanceStatus_;
	c.statusFailed = appearanceStatusFailed_;
	appearancePage_.setContext(c);
}

bool ExperienceRuntime::handleAppearanceKey(int key) {
	if (!appearancePage_.isOpen()) return false;
	if (inputRouter_.isSettingsToggle(key)) { closeSettingsPage(); return true; } // F1 leaves the whole admin area
	if (auto d = inputRouter_.translateToDpad(key)) {
		if (*d == DpadInput::Ok) { // OK is debounced; Left/Right keep auto-repeat for stepping
			const double now = steadySeconds();
			if (lastAppearanceOkAt_ >= 0.0 && now - lastAppearanceOkAt_ < 0.25) return true;
			lastAppearanceOkAt_ = now;
		}
		interactionPending_ = true;
		for (const auto& action : appearancePage_.handle(*d)) performAppearanceAction(action);
		if (appearancePage_.isOpen()) refreshAppearanceContext();
	}
	return true;
}

void ExperienceRuntime::performAppearanceAction(const appearance::Action& a) {
	using K = appearance::Action::Kind;
	switch (a.kind) {
		case K::Close: closeAppearancePage(); return;
		case K::UseNow: useThemeNow(a.themeId); return;
		case K::ResumeSchedule: resumeSchedule(); return;
		case K::SetShuffle: {
			installation::Request r;
			r.kind = installation::Request::Kind::SetShuffleInterval;
			r.steps = a.minutes;
			const installation::Result res = installation_.submit(r);
			if (!res.accepted) { setStatusAppearance("REJECTED (" + res.code + ")", true); return; }
			// The slot size changed: keep the current pick as this period's pick for the new slot (no draw, look unchanged).
			rebaseRotation(static_cast<long long>(skinSchedule_.periodStartEpoch(nowEpoch())));
			if (installation_.takeSettingsChanged()) saveInstallationSettings();
			setStatusAppearance(a.minutes > 0 ? "Interval shuffle: every " + appearance::shuffleText(a.minutes) + ". Look on screen unchanged."
				: std::string("Interval shuffle off. Only the Light/Dark changeover picks."), saveFailed_);
			return;
		}
		case K::ToggleRotation: {
			if (a.collection < 0 || a.collection >= rotation::kCollectionCount) return;
			const appearance::Presentation pres = a.collection < 2 ? appearance::Presentation::Skins : appearance::Presentation::Minimal;
			const appearance::Period per = a.collection % 2 == 0 ? appearance::Period::Light : appearance::Period::Dark;
			rotation::CollectionState st = installation_.settings().collections[a.collection];
			std::string label = a.themeId;
			for (const auto& t : appearanceThemes_) if (t.id == a.themeId) label = t.label;
			if (a.include) {
				rotation::addMember(st, a.themeId);
			} else if (!rotation::removeMember(st, a.themeId, availableThemeIds(pres, per))) {
				setStatusAppearance("At least one theme must stay in the " + std::string(appearance::collectionName(a.collection)) + " rotation.", true);
				return;
			}
			saveCollection(a.collection, st); // saved at once; the pick (and the look on screen) are untouched
			setStatusAppearance((a.include ? "Included " : "Removed ") + label + (a.include ? " in " : " from ") + appearance::collectionName(a.collection)
				+ " rotation (" + std::to_string(rotation::eligible(st, availableThemeIds(pres, per)).size()) + " themes). Look on screen unchanged.", saveFailed_);
			return;
		}
		case K::SaveSchedule: {
			installation::Request r;
			r.kind = installation::Request::Kind::SetSchedule;
			r.lightMinute = a.lightMinute;
			r.darkMinute = a.darkMinute;
			const installation::Result res = installation_.submit(r); // both minutes together; identical times rejected here too
			if (!res.accepted) { setStatusAppearance("REJECTED (" + res.code + ")", true); return; }
			// Editing the times may move the start of the period in progress: carry the picks over so the edit alone
			// never counts as a changeover (no draw, no look change); a real period flip still does.
			const long long oldStamp = static_cast<long long>(skinSchedule_.periodStartEpoch(nowEpoch()));
			const HudSkinSchedule::Period oldPeriod = skinSchedule_.periodAt(localMinuteNow());
			skinSchedule_.dayStartMinute = a.lightMinute;
			skinSchedule_.nightStartMinute = a.darkMinute;
			if (skinSchedule_.periodAt(localMinuteNow()) == oldPeriod) rebaseRotation(oldStamp);
			if (installation_.settings().manualHoldUntil > 0) { // a manual choice now holds until the NEXT changeover under the new times
				installation::Request h; h.kind = installation::Request::Kind::SetManualHold;
				h.holdUntil = static_cast<long long>(skinSchedule_.nextChangeEpoch(nowEpoch()));
				installation_.submit(h);
			} else {
				skinPeriod_.reset(); // the edit may change the current period: re-evaluate now
				tickSkinSchedule(false);
			}
			if (installation_.takeSettingsChanged()) saveInstallationSettings();
			setStatusAppearance(saveFailed_ ? saveStatus_ : "Schedule saved: Light starts " + HudSkinSchedule::formatClock(a.lightMinute)
				+ ", Dark starts " + HudSkinSchedule::formatClock(a.darkMinute), saveFailed_);
			return;
		}
	}
}

void ExperienceRuntime::useThemeNow(const std::string& themeId) {
	std::string label = themeId;
	for (const auto& t : appearanceThemes_) if (t.id == themeId) label = t.label;
	if (!applySystemMode(themeId, "Appearance: Use now")) {
		setStatusAppearance("Could not apply " + label + "; the current look is unchanged.", true);
		return;
	}
	installation::Request m; m.kind = installation::Request::Kind::SetSystemMode; m.text = themeId;
	installation_.submit(m);
	// Hold until the next changeover: the tick resumes the schedule (within this presentation) at that instant.
	installation::Request h; h.kind = installation::Request::Kind::SetManualHold;
	const std::time_t now = nowEpoch();
	h.holdUntil = static_cast<long long>(skinSchedule_.nextChangeEpoch(now));
	installation_.submit(h);
	skinPeriod_ = skinSchedule_.periodAt(localMinuteNow());
	interactionPending_ = true;
	if (installation_.takeSettingsChanged()) saveInstallationSettings();
	setStatusAppearance("Applied " + label + ". Holds until " + HudSkinSchedule::formatClock(skinSchedule_.nextChangeMinute(localMinuteNow())) + ".", saveFailed_);
}

void ExperienceRuntime::resumeSchedule() {
	endManualHold();
	skinPeriod_ = skinSchedule_.periodAt(localMinuteNow());
	if (!minimalActive_) skinAuto_ = true;
	applyScheduledLook(*skinPeriod_, "Appearance: resume schedule");
	setStatusAppearance("Schedule resumed.", false);
}

void ExperienceRuntime::update(float dt) {
	// Interactive HUD region: available only while a port exists and the active scene advertises option axes.
	hudCompositorBridge_.setInteractiveOptionAxes(regionOptionSink_ ? sceneManager_.activeOptionAxisCount() : 0);
	tickUploadScreen();
	tickImportScreen();
	if (appearancePage_.isOpen()) refreshAppearanceContext();
	if (settingsPage_.isOpen()) refreshSettingsContext(false);
	else if (escapeQuitSuppressed_ && !catalog_.isOpen() && !hudCompositorBridge_.orbitEditorOpen()) { // restored one frame after closing: the closing ESC must not quit
		ofSetEscapeQuitsApp(true);
		escapeQuitSuppressed_ = false;
	}
	tickBrightness(dt);
	lastDt_ = dt; // reused by draw() (step 14) — see this member's own comment
	// Day/night skin schedule: checked about once a second (cheap; switches
	// only when the period changes, and only while following the schedule).
	skinCheckSeconds_ += dt;
	if (skinCheckSeconds_ >= 1.0f) {
		skinCheckSeconds_ = 0.0f;
		tickSkinSchedule(false);
	}
	// Sun/moon clock icon follows the real day/night state (the schedule's clock), not the theme.
	hudCompositorBridge_.setDayPeriod(skinSchedule_.periodAt(localMinuteNow()) == HudSkinSchedule::Period::Day);
	tickThemeFile(dt);
	tickInstallation(dt); // installation requests/automation, before the frame's scene work

	// Step 1 (resolve raw input) and step 2 (dispatch accepted
	// RuntimeCommand/SceneCommand values) already happened synchronously
	// in keyPressed(), which openFrameworks calls for any key event
	// before this frame's update() — adapting the task's single combined
	// per-frame pseudocode into OF's idiomatic separate event/update/draw
	// callbacks, same as the original ExperienceRuntime skeleton did.

	// Step 3 (RT-003): advance any scene transition by one frame. Performs
	// that frame's lifecycle calls (incoming setup()/activate(), capability
	// caching) and reports whether the active scene runs live this frame.
	bool live;
	{ live = sceneManager_.beginFrame(); }
	applyMediaCadence(live); // before the scene/video updates below read or advance media

	if (adaptive_) { // safe boundary: between frames, on the GL thread, before the scene updates or draws
		if (sceneManager_.activationSucceededThisFrame()) adaptiveActivationSerial_++;
		adaptive_->beginFrame(sceneManager_.status().activeSceneId, live, adaptiveActivationSerial_,
			installation_.settings().performanceProfile, RuntimeTelemetryCollector::monotonicSeconds());
	}

	if (live) {
		{ sceneManager_.updateActiveScene(dt); } // step 3
		if (adaptive_) adaptive_->afterSceneUpdate(RuntimeTelemetryCollector::monotonicSeconds()); // a mode change takes effect before the draw

		{ sceneManager_.captureSceneStatus(); }  // step 4 — hudStatus() pulled
		                                      // exactly once for this frame;
		                                      // nothing else may call it again
		                                      // until the next updateActiveScene().
	}
	// Transition-only static frames (FadingOut/Loading/Failed) neither update
	// any scene nor pull its status — SceneManager publishes the frozen
	// outgoing snapshot (FadingOut) or a neutral transition status instead.

	// step 5: SceneManager::activeCapabilities() is a cached getter, not
	// a poll — deliberately not called again here; it's read directly
	// during HudFrameData assembly in draw().

	lastSceneManagerStatus_ = sceneManager_.status(); // step 6

	{ runtimeServices_.update(dt); } // step 7 — also drives step 8's VideoPlaybackStatus

	if (adaptive_) { // decides only; any request is executed at the next frame's safe boundary
		const double now = RuntimeTelemetryCollector::monotonicSeconds();
		adaptive::Metrics metrics;
		if (adaptiveMetricsOverride_) {
			metrics = adaptiveMetricsOverride_(now);
		} else {
			// dt is the duration of the frame that just ended (ofGetLastFrameTime()), including any frame-limiter wait.
			metrics = adaptive::metricsFromVitals(runtimeServices_.systemVitals(), dt * 1000.0, now);
			if (adaptiveIgnoreTemperature_) metrics.tempC.reset();
		}
		adaptive_->endFrame(metrics, now);
	}

	{ sceneManager_.captureEffectActivityStatus(); } // step 9 — a separate pull from
	                                              // step 4; never derived from
	                                              // SceneHudStatus::activeEffects.
}

void ExperienceRuntime::reallocateSceneFboForActiveSceneIfNeeded() {
	glm::ivec2 size = sceneManager_.activeSceneNativeRenderSize();
	if (sceneFbo_.isAllocated() && static_cast<int>(sceneFbo_.getWidth()) == size.x
		&& static_cast<int>(sceneFbo_.getHeight()) == size.y) {
		return; // same native size: keep the existing allocation
	}
	// Drop the published reference before the texture behind it is
	// replaced; the new SceneFrame is built below only after the new FBO is
	// allocated and drawn.
	currentHudFrameData_.sceneFrame = SceneFrame{};
	sceneFbo_.allocate(size.x, size.y, GL_RGBA);
	presentationCounters_.sceneFboAllocations++;
	presentationCounters_.sceneFboSwitchReallocations++;
	ofLogNotice("ExperienceRuntime") << "scene FBO reallocated to " << size.x << "x" << size.y
									 << " for incoming scene \"" << lastSceneManagerStatus_.activeSceneId << "\"";
}

void ExperienceRuntime::draw() {

	// RT-003: the incoming scene's first active frame — make the runtime-owned
	// scene FBO match its native size before it draws.
	if (sceneManager_.activationSucceededThisFrame()) {
		reallocateSceneFboForActiveSceneIfNeeded();
	}
	// A new activation is a new scene generation. The startup scene is activated in setup(), not through
	// activationSucceededThisFrame(), so generation 1 begins lazily on the first frame with a scene identity.
	// first frame that has an active scene identity.
	if (sceneManager_.activationSucceededThisFrame()
		|| (sceneColorGeneration_ == 0 && !lastSceneManagerStatus_.activeSceneId.empty())) {
		sceneColorGeneration_++;
		sceneColorSceneId_ = lastSceneManagerStatus_.activeSceneId;
		sceneActivityProbe_.beginGeneration(sceneColorGeneration_, sceneColorSceneId_, steadySeconds()); // OC-004
		clipActivity_.beginGeneration(sceneColorGeneration_, sceneColorSceneId_); // OC-004 clip curves
	}

	if (sceneManager_.activeSceneLiveThisFrame()) {
		// Step 8: bind + clear the scene FBO, sized to the active scene's
		// nativeRenderSize().
		sceneFbo_.begin();
		ofClear(0, 0, 0, 0);

		// Steps 9-10: scene draws to whatever's currently bound (the
		// just-bound SceneFbo), wrapped by SceneRenderGuard so the approved
		// GL baseline (Scene-HUD-Contract-v1.md §5) is restored afterward
		// regardless of what the scene left behind. Drawing must not trigger
		// another status pull — drawActiveScene() only calls
		// drawToCurrentTarget(), never hudStatus().
		{
			SceneRenderGuard guard(sceneFbo_);
			{
				const auto& wc = hudCompositorBridge_.widgetColors();
				blobScene_.setThemeColors(wc.primary);
				crtPhosphorScene_.setThemeColors(wc.primary, wc.secondary);
				noveltyAtlasScene_.setThemeColors(wc.primary, wc.secondary, wc.accent);
				blueprintScene_.setThemeColors(wc.primary, wc.secondary, wc.accent);
				temporalSeismographScene_.setThemeColors(wc.primary, wc.secondary, wc.accent); // cheap; used only when it is the live scene
				morphogenicAtlasScene_.setThemeColors(wc.primary, wc.secondary, wc.accent, wc.surface); // Archive widgets / panels follow the current theme
			}
			sceneManager_.drawActiveScene();
		}

		// Step 11: unbind SceneFbo.
		sceneFbo_.end();
		presentationCounters_.liveSceneFrames++;
		sceneActivityProbe_.onLiveFrame(sceneFbo_.getTexture(), steadySeconds()); // OC-004, inert unless opted in
	} else {
		// RT-003 static-frame transition: no scene is asked to render. The
		// runtime-owned scene FBO still holds the outgoing scene's last live
		// frame (nothing has drawn into it since), which is exactly the
		// approved static outgoing content — retained in runtime-owned
		// state, never a pointer into a scene-owned texture/FBO, and never
		// a dual-live-scene render.
		presentationCounters_.staticSceneFrames++;
		sceneActivityProbe_.onStaticFrame(steadySeconds()); // OC-004
	}
	sceneActivityProbe_.poll(steadySeconds()); // OC-004
	sampleCpuRaw();
	frameNumber_++; // monotonically increasing, once per presented frame

	// Step 12: construct this frame's read-only SceneFrame.
	SceneFrame frame;
	frame.texture = &sceneFbo_.getTexture();
	frame.nativeSize = glm::ivec2(sceneFbo_.getWidth(), sceneFbo_.getHeight());
	frame.frameNumber = frameNumber_;

	// Step 13: assemble HudFrameData — ExperienceRuntime alone does this;
	// it is never assembled inside IEcopunkScene, SceneManager, or
	// RuntimeServices. All fields are value snapshots except
	// sceneFrame.texture (the one intentional non-owning render
	// reference, into sceneFbo_, which outlives this frame).
	currentHudFrameData_.schemaVersion = 1;
	currentHudFrameData_.sceneFrame = frame;
	currentHudFrameData_.scene = sceneManager_.currentSceneStatus(); // the frame-4-captured status
	currentHudFrameData_.sceneManager = lastSceneManagerStatus_;      // captured in update(), step 6
	currentHudFrameData_.capabilities = sceneManager_.activeCapabilities(); // cached, not re-polled
	currentHudFrameData_.runtime = runtimeServices_.telemetry();
	// System Telemetry v1: shared_ptr copy only (refcount bump) — the
	// immutable snapshot is rebuilt in RuntimeServices::update, never here.
	currentHudFrameData_.systemVitals = runtimeServices_.systemVitalsSnapshot();
	// Immutable CPU RAW snapshot; rebuilt only on a sample, gap, generation, state or media change.
	// HudFrameData::sceneColor (the retired SceneFBO series) stays null.
	currentHudFrameData_.sceneColorRaw = cpuRawPublisher_.publish(cpuRaw_.series(), steadySeconds(), cpuRawMediaId_, cpuRaw_.predominant());
	currentHudFrameData_.sceneColorRawPalette = cpuRaw_.publishPalette(); // rebuilt only on a new sample or gap
	currentHudFrameData_.sceneColorRawThumbnail = cpuRaw_.thumbnail(); // shared_ptr copy only
	// OC-004: scene visual activity (scene.visual.activity). Null unless EXPERIENCE_RUNTIME_SCENE_VISUAL_ACTIVITY=1
	// (production default OFF). Rebuilt only on a new observation / state / generation change.
	currentHudFrameData_.sceneVisualActivity = sceneActivityProbe_.publishing()
		? sceneVisualActivityPublisher_.publish(sceneActivityProbe_.tracker(), steadySeconds())
		: nullptr;
	{ // Verification only (EXPERIENCE_RUNTIME_SCENE_VISUAL_ACTIVITY_LOG=1): the published snapshot, ~4 Hz.
		static const bool logOn = [] { const char* v = std::getenv("EXPERIENCE_RUNTIME_SCENE_VISUAL_ACTIVITY_LOG"); return v && std::string(v) == "1"; }();
		static double nextLogAt = 0.0;
		const auto& vs = currentHudFrameData_.sceneVisualActivity;
		if (logOn && steadySeconds() >= nextLogAt) {
			nextLogAt = steadySeconds() + 0.25;
			static const char* names[] = {"unavailable", "valid", "stale", "transition"};
			ofLogNotice("VisualActivityPub") << "t=" << steadySeconds() << " " << (vs ? "snapshot" : "null")
				<< " scene=" << (vs ? vs->sceneId : std::string("-")) << " gen=" << (vs ? vs->generation : 0)
				<< " state=" << (vs ? names[static_cast<int>(vs->state)] : "none") << " raw=" << (vs ? vs->raw : 0.0f)
				<< " level=" << (vs ? vs->level : 0.0f) << " rev=" << (vs ? vs->revision : 0);
		}
	}
	{ // Verification only (EXPERIENCE_RUNTIME_RAW_PUBLISH_LOG=1, default OFF): what is actually PUBLISHED to the HUD, ~1 Hz. Read-only.
		static const bool logOn = [] { const char* v = std::getenv("EXPERIENCE_RUNTIME_RAW_PUBLISH_LOG"); return v && std::string(v) == "1"; }();
		static double nextLogAt = 0.0;
		if (logOn && steadySeconds() >= nextLogAt) {
			nextLogAt = steadySeconds() + 1.0;
			static const char* names[] = {"unavailable", "valid", "stale"};
			auto line = [&](const char* tag, const std::shared_ptr<const scenecolor::SceneColorSnapshot>& s) {
				auto os = ofLogNotice("RawPublish");
				os << tag << " source=cpu t=" << std::fixed << std::setprecision(3) << steadySeconds() << std::defaultfloat;
				if (!s) { os << " snapshot=null"; return; }
				os << " snapshot rev=" << s->revision << " gen=" << s->generation << " scene=" << s->sceneId << " state=" << names[static_cast<int>(s->state)]
				   << " count=" << s->count << " predominant=" << (s->predominantProvided ? 1 : 0);
				if (s->count > 0) {
					const auto& n = s->at(s->count - 1);
					os << std::fixed << std::setprecision(5) << " newest.t=" << n.t << " valid=" << (n.valid ? 1 : 0) << " rgb=" << n.r << "," << n.g << "," << n.b << " luma=" << n.luma
					   << " dom=" << (n.domValid ? 1 : 0) << ":" << n.domR << "," << n.domG << "," << n.domB << " vib=" << (n.vibValid ? 1 : 0) << ":" << n.vibR << "," << n.vibG << "," << n.vibB;
				}
			};
			line("RAW", currentHudFrameData_.sceneColorRaw);
		}
	}
	// Captured once here, from RuntimeServices' already-updated (step 7)
	// VideoPlaybackService — never polled again during the HUD draw call
	// below, matching this same rule for every other HudFrameData field
	// (see this class's own header comment, step 13).
	currentHudFrameData_.video = runtimeServices_.videoPlaybackStatus();
	// OC-004 clip curves: only when the live probe is not publishing. Null (not zeros) when no curves are loaded.
	if (clipActivityEnabled_ && !sceneActivityProbe_.publishing()) {
		const auto& v = currentHudFrameData_.video;
		const bool ready = v && v->health == VideoPlaybackHealth::Ready && v->displayFileName && v->positionSeconds;
		clipActivity_.update(steadySeconds(), sceneManager_.activeSceneLiveThisFrame(), ready ? *v->displayFileName : std::string(),
			ready ? std::optional<double>(*v->positionSeconds) : std::nullopt);
		currentHudFrameData_.sceneVisualActivity = clipActivity_.publish(steadySeconds());
		// Verification only (EXPERIENCE_RUNTIME_CLIP_ACTIVITY_LOG=1): the published clip snapshot, ~2 Hz.
		static const bool logOn = [] { const char* l = std::getenv("EXPERIENCE_RUNTIME_CLIP_ACTIVITY_LOG"); return l && std::string(l) == "1"; }();
		static double nextLogAt = 0.0;
		if (logOn && steadySeconds() >= nextLogAt) {
			nextLogAt = steadySeconds() + 0.5;
			const auto& vs = currentHudFrameData_.sceneVisualActivity;
			static const char* names[] = {"unavailable", "valid", "stale", "transition"};
			ofLogNotice("ClipActivity") << "t=" << steadySeconds() << " clip=" << (ready ? *v->displayFileName : std::string("-"))
				<< " pos=" << (ready ? *v->positionSeconds : -1.0f) << " scene=" << vs->sceneId << " state=" << names[static_cast<int>(vs->state)]
				<< " raw=" << vs->raw << " level=" << vs->level;
		}
	}
	// Captured in update() (step 9) — the authoritative Shared Effects
	// snapshot, transported unchanged. std::nullopt here means "no
	// snapshot available," not "zero effects" — see HudFrameData.h.
	currentHudFrameData_.effects = sceneManager_.currentEffectActivityStatus();
	// HUD Clock v0.1: runtime-owned OS wall clock — one coherent local-time
	// conversion per distinct second (see WallClockSampler.h), never a scene's.
	currentHudFrameData_.wallClock = wallClockSampler_.sample(std::chrono::system_clock::now());
	if (installationLoaded_) currentHudFrameData_.installation = buildInstallationStatus();
	if (logCapture_) currentHudFrameData_.activityLog = logCapture_->recent();
	presentationCounters_.hudFrameDataAssemblies++;

	// Step 16: hand the ONE assembled HudFrameData to the compositor
	// bridge, by const& — it never receives the FBO, and never polls
	// SceneManager/scenes/RuntimeServices itself. Engineering Session 2:
	// this is now the real, shared hudpresent::HudWireframeRenderer (via
	// HudCompositorBridge, not HudCompositorStub's plain unclipped
	// rectangle + debug text) — canonical 1280x720 layout, MediaViewportMesh,
	// widgets, drawn at the canvas origin (no destRect: see
	// HudCompositorBridge's header comment for why none is needed).
	// RT-007: the final presentation transform for THIS frame, from the
	// actual framebuffer size (ofGetWidth/Height are framebuffer pixels under
	// GLFW) — read every frame, so fullscreen toggles, WM/external resizes
	// and late X11 mode changes are picked up without any resize callback,
	// and never inferred from a fullscreen request having been made.
	{
		const PresentationTransform next = PresentationTransform::contain(ofGetWidth(), ofGetHeight());
		static int lastLoggedWindowMode = -1; // fullscreen can settle a few frames after the size does
		const int windowMode = static_cast<int>(ofGetWindowMode());
		if (next != presentation_ || frameNumber_ == 1 || windowMode != lastLoggedWindowMode) {
			lastLoggedWindowMode = windowMode;
			ofLogNotice("Presentation") << "framebuffer " << next.framebufferWidth << "x" << next.framebufferHeight
				<< " (" << (ofGetWindowMode() == OF_FULLSCREEN ? "fullscreen" : "windowed") << ") -> "
				<< (next.isIdentity() ? std::string("direct 1280x720") : "canonical 1280x720 composition scaled "
					+ ofToString(next.scale, 4) + " at (" + ofToString(next.offsetX, 1) + ", " + ofToString(next.offsetY, 1) + ")");
		}
		presentation_ = next;
	}
	// Architecture-Closure Session: HUD-only allocation isolation — see
	// this class's own header comment (lastHudOnlyNewCount()/
	// lastHudOnlyDeleteCount()). Reads alloccounter's global counters
	// immediately around ONLY these two calls; zero added cost when
	// alloccounter::g_enabled is false (the atomic loads are cheap, and
	// nothing else changes).
	long long hudAllocBefore = alloccounter::newCount();
	long long hudDeallocBefore = alloccounter::deleteCount();
	hudCompositorBridge_.update(lastDt_, currentHudFrameData_);
	if (immersive_) {
		// IMMERSIVE (HUD & Scene Experience v0.3): the HUD keeps updating
		// (focus/status stay current) but is not drawn; the runtime-owned
		// scene FBO fills the CURRENT framebuffer instead — aspect-
		// preserving cover scale, centred crop. No window/fullscreen
		// change, no per-scene rendering. Independent of RT-007's
		// contain transform (scene-only presentation, by design).
		drawImmersiveScene();
	} else if (presentation_.isIdentity()) {
		// 1280x720 framebuffer: draw the canonical composition directly,
		// exactly as before RT-007 (no extra target, no extra pass).
		ofBackground(canvasBackground_);
		drawComposition();
		presentationCounters_.directPresentationFrames++;
	} else {
		// Any other framebuffer: compose once at the canonical 1280x720
		// (shell, widgets, native-size bitmap text and the beveled
		// MediaViewportMesh all keep their 1:1 pixel layout), then scale
		// the finished image once. A plain ofScale() around the HUD is NOT
		// equivalent: OF's default bitmap-string mode billboards only the
		// translation and draws glyphs at native size, so text would
		// shrink relative to the shell.
		if (!presentationFbo_.isAllocated()) {
			presentationFbo_.allocate(static_cast<int>(PresentationTransform::kCanvasWidth),
				static_cast<int>(PresentationTransform::kCanvasHeight), GL_RGBA);
			presentationFbo_.getTexture().setTextureMinMagFilter(GL_LINEAR, GL_LINEAR);
			presentationCounters_.presentationFboAllocations++;
			ofLogNotice("Presentation") << "canonical composition FBO allocated 1280x720 RGBA (once)";
		}
		presentationFbo_.begin();
		ofClear(canvasBackground_.r, canvasBackground_.g, canvasBackground_.b, 255);
		drawComposition();
		presentationFbo_.end();
		presentComposedFrame();
		presentationCounters_.composedPresentationFrames++;
	}
	lastHudOnlyNewCount_ = alloccounter::newCount() - hudAllocBefore;
	lastHudOnlyDeleteCount_ = alloccounter::deleteCount() - hudDeallocBefore;

	// Final global brightness attenuation: AFTER the scene, shell, widgets, emission and every ordinary admin/overlay
	// screen has drawn, on all three presentation branches (immersive, direct, composed). Metrics and Orbit histories
	// were sampled upstream (CPU RAW grid, scene FBO) and never read the screen, so they are unattenuated.
	drawBrightnessOverlay();

	// Step 15: present — openFrameworks swaps buffers after draw() returns.
}

// -- Global software brightness --------------------------------------------------------------------------------
void ExperienceRuntime::tickBrightness(float dt) {
	const float target = installation_.settings().brightness;
	if (brightnessApplied_ < 0.0f) brightnessApplied_ = target; // first frame / settings load: no flash
	else brightnessApplied_ = brightness::easeToward(brightnessApplied_, target, dt);
	if (installation_.takeBrightnessChanged()) {
		interactionPending_ = true;
		brightnessSaveDueAt_ = steadySeconds() + 0.6; // coalesce held input / admin steps into one write after a quiet moment
	}
	if (brightnessSaveDueAt_ >= 0.0 && steadySeconds() >= brightnessSaveDueAt_) {
		brightnessSaveDueAt_ = -1.0;
		saveInstallationSettings();
	}
}

bool ExperienceRuntime::stepBrightness(int dir) {
	installation::Request r;
	r.kind = installation::Request::Kind::StepBrightness;
	r.steps = dir;
	const bool ok = installation_.submit(r).accepted;
	ofLogNotice("Brightness") << "step " << (dir > 0 ? "+" : "-") << " -> " << brightness::percent(installation_.settings().brightness)
		<< "% (" << brightness::levelFor(installation_.settings().brightness) << "/" << brightness::kDetentCount << ")";
	return ok;
}

void ExperienceRuntime::drawBrightnessOverlay() const {
	const float alpha = brightness::overlayAlpha(brightnessApplied_ < 0.0f ? 1.0f : brightnessApplied_);
	if (alpha <= 0.0f) return; // 100 %: skipped entirely, output identical to baseline
	const int w = ofGetWidth(), h = ofGetHeight(); // actual framebuffer extent (GLFW: framebuffer pixels), not the 1280x720 canvas
	const GLboolean depthWas = glIsEnabled(GL_DEPTH_TEST);
	ofPushStyle();
	ofPushView();
	ofViewport(0, 0, w, h, false);
	ofSetupScreenOrtho(w, h, -1.0f, 1.0f);
	if (depthWas) glDisable(GL_DEPTH_TEST);
	ofEnableBlendMode(OF_BLENDMODE_ALPHA);
	ofFill();
	ofSetColor(0, 0, 0, static_cast<unsigned char>(std::lround(alpha * 255.0f)));
	ofDrawRectangle(0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h));
	if (depthWas) glEnable(GL_DEPTH_TEST);
	ofPopView();
	ofPopStyle();
}

// CPU RAW sampling. Consumes VideoPlaybackService::currentPixels() -- the decoder's CPU-resident frame -- on the main thread in
// the same frame as the decoder update, reduces it to the 160x90 linear-light grid (cpuraw::reduceToGrid) and derives
// AVG/DOM/VIB. Pixels are only requested when a sample is due (on macOS ofAVFoundationPlayer::getPixels converts lazily).
void ExperienceRuntime::sampleCpuRaw() {
	const double now = steadySeconds();
	const VideoPlaybackService& video = runtimeServices_.video();
	const auto status = runtimeServices_.videoPlaybackStatus();
	const ofTexture* tex = video.currentTexture(); // eligibility only; pixels are read below
	const glm::ivec2 src = video.sourceSize();

	rawvideo::Observation o;
	o.healthReady = status && status->health == VideoPlaybackHealth::Ready;
	o.hasMediaId = status && status->mediaId.has_value();
	o.textureAllocated = tex != nullptr && tex->isAllocated();
	if (o.textureAllocated) { o.texW = static_cast<int>(tex->getWidth()); o.texH = static_cast<int>(tex->getHeight()); }
	o.srcW = src.x;
	o.srcH = src.y;
	o.frameNew = video.isFrameNew();
	o.activationCount = video.activationCount();
	o.sceneGeneration = sceneColorGeneration_;
	o.nowSeconds = now;

	const rawvideo::Decision d = cpuRawGate_.observe(o);
	if (d.newGeneration) {
		// First sample half a period after the generation begins.
		cpuRawMediaId_ = (status && status->mediaId) ? *status->mediaId : std::string(); // published snapshot's media identity
		cpuRaw_.beginGeneration(d.rawGeneration, now + scenecolorsampling::kPeriodSeconds * 0.5);
		if (cpuRawStats_) ofLogNotice("CpuRaw") << "generation " << d.rawGeneration << " begins: media=" << (status && status->mediaId ? *status->mediaId : std::string("-"))
			<< " activation=" << o.activationCount << " scene_gen=" << o.sceneGeneration << " verdict=" << static_cast<int>(d.verdict);
	}
	if (d.verdict == rawvideo::Verdict::Eligible && cpuRaw_.due(now)) {
		const double a0 = cpuraw::wallMs(), ac0 = cpuraw::threadCpuMs();
		const ofPixels* px = video.currentPixels();
		const double accessWall = cpuraw::wallMs() - a0;
		const double ac1 = cpuraw::threadCpuMs();
		const double accessCpu = (ac0 >= 0 && ac1 >= 0) ? ac1 - ac0 : -1.0;
		cpuraw::PixelView v;
		if (px) {
			v.data = px->getData();
			v.w = static_cast<int>(px->getWidth());
			v.h = static_cast<int>(px->getHeight());
			const auto fmt = px->getPixelFormat();
			// Only packed 8-bit RGB / RGBA are accepted; anything else (BGR, planar, 16-bit) is refused and counted, never reinterpreted.
			v.channels = (px->getBytesPerChannel() == 1 && (fmt == OF_PIXELS_RGB || fmt == OF_PIXELS_RGBA)) ? static_cast<int>(px->getNumChannels()) : 0;
			v.rowBytes = static_cast<std::size_t>(v.w) * static_cast<std::size_t>(px->getNumChannels());
		}
		cpuRaw_.onFrame(v, src.x, src.y, now, accessWall, accessCpu);
	} else if (d.verdict == rawvideo::Verdict::Gap) {
		cpuRaw_.recordGap(now);
	}

	if (cpuRawStats_ && now - cpuRawLastLogAt_ >= 10.0) {
		cpuRawLastLogAt_ = now;
		const cpuraw::Stats& st = cpuRaw_.stats();
		auto tri = [](const cpuraw::Dist& x) { std::ostringstream os; os << x.pct(0.5) << "/" << x.pct(0.95) << "/" << x.max(); return os.str(); };
		ofLogNotice("CpuRaw") << "stream=CPURAW mono=" << std::fixed << std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count() << std::defaultfloat
			<< " gen=" << d.rawGeneration << " gate=" << static_cast<int>(d.verdict) << " due=" << st.due << " samples=" << st.samples << " gaps=" << st.gaps
			<< " noPixels=" << st.noPixels << " badFormat=" << st.badFormat << " dimMismatch=" << st.dimMismatch << " droppedGen=" << st.droppedGeneration
			<< " domValid=" << st.domValid << " vibValid=" << st.vibValid << " vibInvalid=" << st.vibInvalid
			<< " accessWallMs[p50/p95/max]=" << tri(st.accessWall) << " accessCpuMs[p50/p95/max]=" << tri(st.accessCpu)
			<< " reduceWallMs[p50/p95/max]=" << tri(st.reduceWall) << " reduceCpuMs[p50/p95/max]=" << tri(st.reduceCpu)
			<< " analyzeWallMs[p50/p95/max]=" << tri(st.analyzeWall) << " analyzeCpuMs[p50/p95/max]=" << tri(st.analyzeCpu)
			<< " totalWallMs[p50/p95/max]=" << tri(st.totalWall) << " totalCpuMs[p50/p95/max]=" << tri(st.totalCpu);
	}
}

void ExperienceRuntime::drawComposition() {
	hudCompositorBridge_.draw();
	if (catalog_.isOpen() && hudCompositorBridge_.isVisible()) { // over the media viewport; the scene keeps rendering beneath
		thumbnails_.beginFrame();
		hudpresent::drawCatalogOverlay(catalog_, hudCompositorBridge_.mediaViewportBounds(), hudCompositorBridge_.widgetColors(),
			thumbnails_, ofGetElapsedTimef());
	}
	if (typography_) typography_->drawOverlay(); // dev-only info panel, above the HUD
	if (settingsPage_.isOpen()) drawExperienceSettingsPage(settingsPage_); // topmost: Experience Settings
	if (appearancePage_.isOpen()) drawAppearancePage(appearancePage_);      // above Settings: Admin > Appearance
	if (importScreen_.isOpen()) drawMediaImportScreen(importScreen_, importStatus_, importSvc_.running(), importEverStarted_, false);
	if (uploadScreen_.isOpen()) drawMediaUploadScreen(uploadScreen_, portal_.status().valid ? portal_.status() : portalStartFailure_, portal_.running(), portalEverStarted_);
	presentationCounters_.hudDraws++;
}

void ExperienceRuntime::presentComposedFrame() {
	ofBackground(0); // letterbox bars (none at 16:9 framebuffers such as 1600x900)
	ofPushStyle();
	// Copy RGB only: translucent HUD elements lowered the composition's
	// alpha inside the FBO; blending it over black would darken them.
	ofDisableAlphaBlending();
	ofSetColor(255);
	presentationFbo_.draw(presentation_.offsetX, presentation_.offsetY, presentation_.drawWidth(), presentation_.drawHeight());
	ofPopStyle();
}

void ExperienceRuntime::exit() {
	if (brightnessSaveDueAt_ >= 0.0) { brightnessSaveDueAt_ = -1.0; saveInstallationSettings(); } // flush a debounced brightness write
	importSvc_.stop(); // same for the import service (and any copy it is running)
	removableWatch_.stop();
	portal_.stop(); // never leave the upload portal (listener, worker, ffprobe) running after the runtime
	hudCompositorBridge_.shutdownSkins(); // release skin textures while the GL context is alive
	if (adaptive_) adaptive_->shutdown(); // drop any queued request before scenes release resources
	sceneManager_.deactivateScene();
	sceneManager_.shutdown(); // every registered scene that was ever set up
	runtimeServices_.shutdown();
}

void ExperienceRuntime::handleFocusInput(const HudFocusInput& input) {
	interactionPending_ = true; // encoder/D-pad input
	// ENERGY adjustment borrows the same device-neutral encoder input: steps
	// change ENERGY instead of focus, the click exits. Focus is untouched.
	if (installation_.energyAdjusting()) {
		installation::Request r;
		if (input.kind == HudFocusInput::Kind::Step) {
			r.kind = installation::Request::Kind::StepEnergy;
			r.steps = input.delta;
		} else {
			r.kind = installation::Request::Kind::EndEnergyAdjust;
		}
		installation_.submit(r);
		ofLogNotice("Installation") << "ENERGY target " << ofToString(installation_.settings().energyTarget, 2)
			<< (installation_.energyAdjusting() ? " (adjusting)" : " (adjustment closed)");
		return;
	}
	// OC-005: while an Orbit observation editor is open it is the sole consumer of the device-neutral focus
	// input (step = move the cursor, activate = select / DONE). HUD focus stays on the edited observation, so
	// closing returns to it.
	if (hudCompositorBridge_.orbitEditorOpen()) {
		if (input.kind == HudFocusInput::Kind::Step) {
			hudCompositorBridge_.orbitEditorStep(input.delta);
			return;
		}
		const double now = steadySeconds();
		if (lastOkInputAt_ >= 0.0 && now - lastOkInputAt_ < 0.25) return; // debounce activate auto-repeat
		lastOkInputAt_ = now;
		const hudpresent::OrbitObs editedObs = hudCompositorBridge_.orbitUi().target();
		const bool closed = hudCompositorBridge_.orbitEditorActivate();
		if (closed) {
			orbitEditorClosedAt_ = now;
			commitOrbitObservation(editedObs); // Done = commit + persist (only the edited observation)
		}
		const auto& oc = hudCompositorBridge_.orbitUi().config();
		ofLogNotice("OrbitEditor") << (closed ? "done (committed)" : "selected") << ": A=" << hudpresent::orbitMetricText(oc.a.metric) << " B=" << hudpresent::orbitMetricText(oc.b.metric) << " (RAW)";
		return;
	}
	if (input.kind == HudFocusInput::Kind::Step) {
		hudCompositorBridge_.stepFocus(input.delta);
		const auto& f = hudCompositorBridge_.focus().focused();
		ofLogNotice("HudFocus") << "focus -> " << (f ? *f : std::string("none (no visible controls)"));
		return;
	}

	// The Enter that closed Settings (or its key-repeat) must not re-activate
	// the MENU control the HUD focus returned to.
	if (settingsClosedAt_ >= 0.0 && steadySeconds() - settingsClosedAt_ < 0.6) return;
	// The Enter (or its key-repeat) that closed the Orbit editor must not re-open it.
	if (orbitEditorClosedAt_ >= 0.0 && steadySeconds() - orbitEditorClosedAt_ < 0.6) return;
	// The Enter that closed the catalog must not re-open it.
	if (catalogClosedAt_ >= 0.0 && steadySeconds() - catalogClosedAt_ < 0.6) return;
	// HUD-007: selectors apply immediately on Left/Right; Enter opens that selector's visual catalog.
	hudpresent::HudSelectorKind selectorKind;
	if (const auto& f = hudCompositorBridge_.focus().focused(); f && hudpresent::selectorKindForRegion(*f, selectorKind)) {
		hudCompositorBridge_.confirmFocus();
		FocusActivationRecord opened;
		opened.serial = lastFocusActivation_.serial + 1;
		opened.region = *f;
		opened.command = "HudCatalog::Open";
		opened.accepted = openCatalog(selectorKind);
		opened.refused = !opened.accepted;
		hudCompositorBridge_.reportActivation(opened.accepted);
		lastFocusActivation_ = opened;
		return;
	}
	// Parameter rows likewise apply on Left/Right.
	if (const auto& f = hudCompositorBridge_.focus().focused(); f && HudCompositorBridge::isInteractiveFocusId(*f)) {
		hudCompositorBridge_.confirmFocus();
		return;
	}
	// Activate: only an ENABLED focused control dispatches, and only through
	// the existing command paths — the same calls the 'n'/'p'/'['/']' keys use.
	FocusActivationRecord rec;
	rec.serial = lastFocusActivation_.serial + 1;
	const auto& focused = hudCompositorBridge_.focus().focused();
	rec.region = focused ? *focused : std::string();
	// Activating whatever holds focus (even a fallback, even if refused) is
	// deliberate: it becomes the intended control, ending any restoration.
	if (focused) hudCompositorBridge_.confirmFocus();
	const std::optional<std::string> target = hudCompositorBridge_.focusActivationTarget();
	if (!target) {
		rec.refused = focused.has_value(); // focused but disabled; no focus = nothing to do
		if (rec.refused) hudCompositorBridge_.reportActivation(false);
		ofLogNotice("HudFocus") << (rec.refused ? "refused: '" + rec.region + "' is not currently available"
		                                        : std::string("activate ignored: nothing focused"));
		lastFocusActivation_ = rec;
		return;
	}

	// The brightness gauge is adjusted with Left/Right only; Enter on it does nothing (no refusal flash).
	if (*target == hudpresent::HudWireframeRenderer::kBrightnessFocus) return;

	// Control region -> existing command. Same meanings the HUD's availability
	// sources use (HudRealFrameResolver control.* sources).
	if (HudCompositorBridge::isOrbitFocusId(*target)) {
		// OC-005: an Orbit observation opens its editor. HUD presentation state only: no scene/media/runtime command.
		lastOkInputAt_ = steadySeconds();
		const bool opened = hudCompositorBridge_.openOrbitEditorForFocus();
		if (opened) {
			ofSetEscapeQuitsApp(false); // ESC cancels the editor, never quits
			escapeQuitSuppressed_ = true;
		}
		rec.command = "HudOrbit::OpenEditor";
		rec.accepted = opened;
		ofLogNotice("OrbitEditor") << (opened ? "open: editing " : "refused: ") << *target;
	} else if (*target == "controls.fullscreen") {
		// FULLSCREEN = IMMERSIVE: the scene fills the OF window viewport (HUD
		// hidden; any key/press exits). It never changes the window mode —
		// native fullscreen is key 'f' / Installation Controls.
		enterImmersive();
		rec.command = "Runtime::EnterImmersive";
		rec.accepted = true;
	} else if (*target == "controls.menu") {
		// MENU: the one established Settings entry point (same as F1 / ','); no
		// scene/media/mode command. HUD focus stays on MENU, so closing the page
		// returns to it. Key-repeat from this Enter must not hit the page's first row.
		openSettingsPage();
		rec.command = "Runtime::OpenSettings";
		rec.accepted = settingsPage_.isOpen();
	} else {
		rec.refused = true; // unknown control: never guess a command
	}
	hudCompositorBridge_.reportActivation(rec.accepted && !rec.refused);
	ofLogNotice("HudFocus") << "activate '" << rec.region << "' -> " << (rec.command.empty() ? "(none)" : rec.command)
		<< ", accepted=" << (rec.accepted && !rec.refused);
	lastFocusActivation_ = rec;
}

// HUD-007: previous/next on the focused selector. Each direction goes down the existing command
// path and the OWNER decides: SceneManager (scene switch), the active scene (mode, media ->
// Shared Video). Nothing is displayed optimistically — the label follows the next published status.
bool ExperienceRuntime::handleSelectorInput(DpadInput input) {
	if (input != DpadInput::Left && input != DpadInput::Right) return false;
	// Modal consumers of the arrows keep precedence (Settings/upload/import are consumed earlier).
	if (installation_.energyAdjusting() || hudCompositorBridge_.orbitEditorOpen()) return false;
	// A focused parameter row steps its value directly; the scene wraps or clamps.
	if (const std::optional<int> axis = hudCompositorBridge_.focusedParameterAxis()) {
		FocusActivationRecord rec;
		rec.serial = lastFocusActivation_.serial + 1;
		rec.region = *hudCompositorBridge_.focus().focused();
		rec.command = "HudInteractive::Step";
		hudCompositorBridge_.confirmFocus();
		rec.accepted = stepInteractiveOption(*axis, input == DpadInput::Left ? -1 : +1);
		lastFocusActivation_ = rec;
		return true;
	}
	const auto& focused = hudCompositorBridge_.focus().focused();
	// Brightness gauge: Left/Right change the ONE runtime-owned value immediately (no wrap, no confirmation); it is the
	// only consumer, and only while the gauge holds focus - an unfocused Left/Right never reaches here.
	if (focused && *focused == hudpresent::HudWireframeRenderer::kBrightnessFocus) {
		FocusActivationRecord rec;
		rec.serial = lastFocusActivation_.serial + 1;
		rec.region = *focused;
		rec.command = "Runtime::StepBrightness";
		hudCompositorBridge_.confirmFocus();
		rec.accepted = stepBrightness(input == DpadInput::Left ? -1 : +1);
		lastFocusActivation_ = rec;
		return true;
	}
	hudpresent::HudSelectorKind kind;
	if (!focused || !hudpresent::selectorKindForRegion(*focused, kind)) return false;

	const int delta = input == DpadInput::Left ? -1 : +1;
	FocusActivationRecord rec;
	rec.serial = lastFocusActivation_.serial + 1;
	rec.region = *focused;
	hudCompositorBridge_.confirmFocus(); // using a selector makes it the intended focus

	if (hudCompositorBridge_.selectorState(kind).toward(delta) == hudpresent::HudChevron::None) {
		rec.refused = true; // unsupported here (one item, or no command for this direction)
	} else {
		switch (kind) {
			case hudpresent::HudSelectorKind::Scene: {
				const RuntimeCommand cmd = delta < 0 ? RuntimeCommand::PreviousScene : RuntimeCommand::NextScene;
				rec.command = delta < 0 ? "RuntimeCommand::PreviousScene" : "RuntimeCommand::NextScene";
				// The same call handleRuntimeCommand() makes, taken directly for its accept/reject result.
				rec.accepted = sceneManager_.handleSceneSwitchCommand(cmd) == sceneswitch::RequestResult::Accepted;
				break;
			}
			case hudpresent::HudSelectorKind::Mode:
				rec.command = delta < 0 ? "SceneCommand::PreviousMode" : "SceneCommand::NextMode";
				rec.accepted = sceneManager_.dispatchSceneCommand(delta < 0 ? SceneCommand::PreviousMode : SceneCommand::NextMode);
				break;
			case hudpresent::HudSelectorKind::Media:
				rec.command = delta < 0 ? "SceneCommand::PreviousMedia" : "SceneCommand::NextMedia";
				rec.accepted = sceneManager_.dispatchSceneCommand(delta < 0 ? SceneCommand::PreviousMedia : SceneCommand::NextMedia);
				break;
		}
	}
	hudCompositorBridge_.reportActivation(rec.accepted);
	ofLogNotice("HudSelector") << rec.region << (delta < 0 ? " left" : " right") << " -> "
		<< (rec.command.empty() ? "(unsupported)" : rec.command) << ", accepted=" << rec.accepted;
	lastFocusActivation_ = rec;
	return true;
}

std::vector<hudpresent::HudCatalogItem> ExperienceRuntime::catalogItemsFor(hudpresent::HudSelectorKind kind) const {
	std::vector<hudpresent::HudCatalogItem> items;
	const SceneManagerStatus manager = sceneManager_.status();
	const bool takesCommands = manager.transitionPhase == SceneTransitionPhase::Idle
		|| manager.transitionPhase == SceneTransitionPhase::FadingIn;
	switch (kind) {
		case hudpresent::HudSelectorKind::Scene:
			for (const auto& s : sceneManager_.sceneCatalog()) {
				items.push_back({s.sceneId, s.displayName, hudpresent::sceneThumbnailKey(s.sceneId), s.selectable, s.active});
			}
			break;
		case hudpresent::HudSelectorKind::Mode: {
			const std::optional<SceneModeStatus>& mode = sceneManager_.currentSceneStatus().mode;
			for (const auto& m : sceneManager_.activeModeCatalog()) {
				items.push_back({m.modeId, m.displayName, hudpresent::modeThumbnailKey(manager.activeSceneId, m.modeId),
					m.available && takesCommands, mode && mode->modeId == m.modeId});
			}
			break;
		}
		case hudpresent::HudSelectorKind::Media: {
			// A scene that takes no media commands lists the catalog with every other item unavailable.
			const auto& commands = sceneManager_.activeCapabilities().commands;
			const bool consumes = takesCommands && std::any_of(commands.begin(), commands.end(),
				[](const SceneCommandDescriptor& d) { return d.command == SceneCommand::NextMedia; });
			for (const auto& m : runtimeServices_.video().catalogItems()) {
				items.push_back({m.mediaId, m.title, hudpresent::mediaThumbnailKey(m.mediaId), m.selectable && consumes, m.active});
			}
			break;
		}
	}
	return items;
}

bool ExperienceRuntime::openCatalog(hudpresent::HudSelectorKind kind) {
	if (!hudCompositorBridge_.isVisible() || immersive_ || settingsPage_.isOpen()) return false;
	const ofRectangle viewport = hudCompositorBridge_.mediaViewportBounds();
	const auto layout = hudpresent::HudCatalogLayout::forViewport(viewport.width, viewport.height);
	catalog_.setGrid(layout.columns, layout.rows);
	if (!catalog_.open(kind, catalogItemsFor(kind))) {
		ofLogNotice("HudCatalog") << "not opened: the owner lists no items";
		return false;
	}
	thumbnails_.forgetMissing();
	catalogSceneId_ = sceneManager_.status().activeSceneId;
	catalogOpenedAt_ = catalogInputAt_ = steadySeconds();
	ofSetEscapeQuitsApp(false); // ESC closes the catalog, never quits
	escapeQuitSuppressed_ = true;
	ofLogNotice("HudCatalog") << "open kind=" << hudpresent::selectorIndex(kind) << " items=" << catalog_.items().size();
	return true;
}

void ExperienceRuntime::closeCatalog(const char* why) {
	if (!catalog_.isOpen()) return;
	catalog_.close();
	catalogClosedAt_ = steadySeconds();
	ofLogNotice("HudCatalog") << "closed (" << why << ")";
}

bool ExperienceRuntime::handleCatalogKey(int key) {
	if (!catalog_.isOpen()) return false;
	catalogInputAt_ = steadySeconds();
	const auto input = inputRouter_.translateToDpad(key);
	if (!input) return true; // every other key is swallowed: no shortcut acts underneath
	switch (*input) {
		case DpadInput::Left:  catalog_.moveHorizontal(-1); break;
		case DpadInput::Right: catalog_.moveHorizontal(+1); break;
		case DpadInput::Up:    catalog_.moveVertical(-1); break;
		case DpadInput::Down:  catalog_.moveVertical(+1); break;
		case DpadInput::Back:  closeCatalog("cancelled"); break;
		default:
			if (key == OF_KEY_RETURN && steadySeconds() - catalogOpenedAt_ >= 0.3) activateCatalogItem();
			break;
	}
	return true;
}

// One direct request to the owner of the highlighted item. Success is shown only when the owner's
// refreshed list reports it as current (tickCatalog).
void ExperienceRuntime::activateCatalogItem() {
	const hudpresent::HudSelectorKind kind = catalog_.kind();
	catalog_.refresh(catalogItemsFor(kind));
	if (!catalog_.isOpen()) return;
	std::string id;
	const auto activation = catalog_.activate(id);
	if (activation == hudpresent::HudCatalogModel::Activation::Close) { closeCatalog("already selected"); return; }
	if (activation == hudpresent::HudCatalogModel::Activation::None) return;
	FocusActivationRecord rec;
	rec.serial = lastFocusActivation_.serial + 1;
	rec.region = "hud.catalog";
	if (activation == hudpresent::HudCatalogModel::Activation::Unavailable) {
		rec.refused = true;
	} else {
		switch (kind) {
			case hudpresent::HudSelectorKind::Scene:
				rec.command = "SceneManager::SelectScene " + id;
				rec.accepted = sceneManager_.requestSceneById(id) == sceneswitch::RequestResult::Accepted;
				break;
			case hudpresent::HudSelectorKind::Mode:
				rec.command = "Scene::selectMode " + id;
				rec.accepted = sceneManager_.dispatchSceneMode(id);
				break;
			case hudpresent::HudSelectorKind::Media:
				rec.command = "Scene::selectMedia " + id; // the PrevMedia/NextMedia path: SceneManager -> scene -> Shared Video
				rec.accepted = sceneManager_.dispatchSceneMedia(id);
				break;
		}
		if (rec.accepted) catalog_.accepted(id, steadySeconds());
		else catalog_.rejected();
	}
	hudCompositorBridge_.reportActivation(rec.accepted);
	ofLogNotice("HudCatalog") << (rec.command.empty() ? std::string("unavailable item") : rec.command) << ", accepted=" << rec.accepted;
	lastFocusActivation_ = rec;
}

void ExperienceRuntime::tickCatalog() {
	if (!catalog_.isOpen()) return;
	constexpr double kIdleCloseSeconds = 60.0; // an unattended catalog must not hold automation paused
	const double now = steadySeconds();
	if (!hudCompositorBridge_.isVisible() || immersive_ || settingsPage_.isOpen() || uploadScreen_.isOpen() || importScreen_.isOpen()) {
		closeCatalog("covered or HUD hidden");
		return;
	}
	if (now - catalogInputAt_ > kIdleCloseSeconds) { closeCatalog("idle"); return; }
	const std::string scene = sceneManager_.status().activeSceneId;
	if (catalog_.kind() == hudpresent::HudSelectorKind::Mode && scene != catalogSceneId_) { closeCatalog("scene changed"); return; }
	catalog_.tick(now);
	auto items = catalogItemsFor(catalog_.kind());
	if (items.empty()) { closeCatalog("list empty"); return; }
	if (catalog_.refresh(std::move(items))) {
		catalogClosedAt_ = now;
		ofLogNotice("HudCatalog") << "closed (owner confirmed the selection)";
	}
}

bool ExperienceRuntime::stepInteractiveOption(int axis, int delta) {
	const bool applied = regionOptionSink_ ? regionOptionSink_(axis, delta) : false;
	ofLogNotice("HudInteractive") << "axis " << axis << " step " << delta << (applied ? " applied" : " refused");
	return applied;
}

void ExperienceRuntime::enterImmersive() {
	hudCompositorBridge_.orbitEditorBack(); // OC-005: the HUD is hidden while immersive; an open Orbit editor is cancelled
	immersive_ = true;
	ofLogNotice("ExperienceRuntime") << "immersive: on (any key/press exits)";
}

bool ExperienceRuntime::exitImmersiveOnInput() {
	if (!immersive_) return false;
	immersive_ = false; // the exit input is consumed — it navigates nothing
	ofLogNotice("ExperienceRuntime") << "immersive: off";
	return true;
}

void ExperienceRuntime::pointerPressed(float x, float y) {
	interactionPending_ = true;
	if (settingsPage_.isOpen() || appearancePage_.isOpen() || uploadScreen_.isOpen() || importScreen_.isOpen()) return; // the page is keyboard/D-pad only; a press must not leak underneath
	// RT-007: framebuffer -> canonical canvas through the inverse of the
	// final presentation transform (no pointer-driven HUD control exists
	// yet; the press itself only exits IMMERSIVE).
	if (x >= 0.0f && y >= 0.0f) {
		lastPointerCanvas_ = {presentation_.toCanvasX(x), presentation_.toCanvasY(y)};
	}
	exitImmersiveOnInput();
}

void ExperienceRuntime::drawImmersiveScene() const {
	ofBackground(0);
	const ofTexture& tex = sceneFbo_.getTexture();
	if (!tex.isAllocated()) return;
	const float winW = static_cast<float>(ofGetWidth());
	const float winH = static_cast<float>(ofGetHeight());
	const float scale = std::max(winW / tex.getWidth(), winH / tex.getHeight()); // cover
	const float drawW = tex.getWidth() * scale;
	const float drawH = tex.getHeight() * scale;
	ofPushStyle();
	ofSetColor(255);
	tex.draw((winW - drawW) * 0.5f, (winH - drawH) * 0.5f, drawW, drawH);
	ofPopStyle();
}

void ExperienceRuntime::keyPressed(int key) {
	interactionPending_ = true; // any key is an interaction: restart the autoplay periods
	// IMMERSIVE: any key only exits (and is consumed).
	if (exitImmersiveOnInput()) return;

	// Upload Media screen sits above the Settings page and consumes every key while open.
	if (handleAppearanceKey(key)) return;
	if (handleImportKey(key)) return;
	if (handleUploadKey(key)) return;

	// Experience Settings page: F1 / ',' open it; while open it consumes every key.
	if (handleSettingsKey(key)) return;

	// HUD-007: the open catalog takes every key (Settings/upload/import above keep precedence).
	if (handleCatalogKey(key)) return;

	// IMMERSIVE: keyboard 'i' or the FULLSCREEN control — distinct from
	// native window fullscreen, which is 'f'.
	if (key == 'i' || key == 'I') {
		enterImmersive();
		return;
	}

	// HUD skins: 'v' cycles every scheduled skin (manual — the schedule
	// pauses), 'V' (Shift+v) resumes the day/night schedule.
	if ((key == 'v' || key == 'V') && skinSchedule_.valid()) {
		if (key == 'v') {
			skinAuto_ = false;
			applySkin(skinSchedule_.nextSkin(currentSkin_), "manual ('v')");
		} else {
			endManualHold();
			skinAuto_ = true;
			skinPeriod_.reset();
			tickSkinSchedule(true);
		}
		return;
	}

	// Development-only typography playground: consumes only its own keys
	// (all unbound elsewhere); absent in production.
	if (typography_ && typography_->handleKey(key)) return;

	// Global brightness: '+' ('=' is the unshifted key) / '-' ('_') step to the next higher/lower detent from anywhere,
	// whatever holds HUD focus (Settings/upload/catalog above keep precedence and consume their own keys).
	if (key == '+' || key == '=' || key == '-' || key == '_') {
		stepBrightness((key == '+' || key == '=') ? +1 : -1);
		return;
	}

	// OC-005: Escape/back cancels an open Orbit editor (restoring the prior configuration) and is consumed;
	// it never reaches the runtime exit binding while the editor is open.
	if (hudCompositorBridge_.orbitEditorOpen()) {
		if (auto d = inputRouter_.translateToDpad(key); d && *d == DpadInput::Back) {
			hudCompositorBridge_.orbitEditorBack();
			orbitEditorClosedAt_ = steadySeconds();
			ofLogNotice("OrbitEditor") << "cancelled (prior configuration restored)";
			return;
		}
	}

	// HUD-007: Left/Right belong to a focused selector or parameter row; Up/Down (and every key on any
	// other focus stop) fall through to focus navigation below.
	if (auto d = inputRouter_.translateToDpad(key); d && handleSelectorInput(*d)) return;

	// -- Playable HUD Menu v0.1: focus navigation (arrows / Enter) -------
	if (auto focusInput = inputRouter_.translateToFocusInput(key, ofGetKeyPressed(OF_KEY_SHIFT))) {
		handleFocusInput(*focusInput);
		return;
	}
	if (inputRouter_.isEnergyAdjustToggle(key)) {
		installation::Request r;
		r.kind = installation_.energyAdjusting() ? installation::Request::Kind::EndEnergyAdjust
		                                         : installation::Request::Kind::BeginEnergyAdjust;
		installation_.submit(r);
		ofLogNotice("Installation") << (installation_.energyAdjusting() ? "ENERGY adjustment open" : "ENERGY adjustment closed")
			<< " (target " << ofToString(installation_.settings().energyTarget, 2) << ")";
		return;
	}

	// -- Contract-shaped command routing: two separate paths -----------
	if (auto sceneCommand = inputRouter_.translateToSceneCommand(key)) {
		bool accepted = sceneManager_.dispatchSceneCommand(*sceneCommand);
		ofLogNotice("ExperienceRuntime") << "SceneCommand dispatched, accepted=" << accepted;
		return;
	}
	if (auto runtimeCommand = inputRouter_.translateToRuntimeCommand(key)) {
		handleRuntimeCommand(*runtimeCommand);
		return;
	}

}

void ExperienceRuntime::handleRuntimeCommand(RuntimeCommand command) {
	switch (command) {
		case RuntimeCommand::NextScene:
		case RuntimeCommand::PreviousScene:
			// Scene-switch commands: per the contract's draw-order note,
			// SceneManager "handles any pending RuntimeCommands itself"
			// — read here as specifically the scene-selection subset.
			// RT-003: accepted only while Idle; the outgoing scene's last
			// rendered frame is already retained in sceneFbo_ (this runs
			// between frames, after that frame's draw), and SceneManager
			// deactivates the outgoing scene as part of acceptance.
			sceneManager_.handleSceneSwitchCommand(command);
			break;
		case RuntimeCommand::ToggleHud:
			hudCompositorBridge_.setVisible(!hudCompositorBridge_.isVisible());
			break;
		case RuntimeCommand::ToggleFullscreen: {
			// Through the one installation-control authority (applied at the
			// start of the next frame); the persistent launch preference is
			// separate and unchanged.
			installation::Request r;
			r.kind = installation::Request::Kind::ToggleFullscreen;
			installation_.submit(r);
			break;
		}
		case RuntimeCommand::Exit:
			// Development-only binding (ESC).
			ofExit();
			break;
	}
}
