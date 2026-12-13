#include "ofApp.h"

#include <cstdlib>
#include <string>

void ofApp::setup() {
	// Production roster. An environment variable may choose the scene to start in; otherwise Blob. Only one
	// production scene is installed as the startup scene, and it must be installed before runtime.setup().
	const auto wants = [](const char* name) { return std::getenv(name) != nullptr; };
	using Roster = ExperienceRuntime::ProductionRoster;
	if (wants("EXPERIENCE_RUNTIME_TEMPORAL_SCENE")) runtime.installTemporalProductionScene(Roster::Production);
	else if (wants("EXPERIENCE_RUNTIME_BLUEPRINT_SCENE")) runtime.installBlueprintProductionScene(Roster::Production);
	else if (wants("EXPERIENCE_RUNTIME_FRAGMENT_SCENE")) runtime.installFragmentProductionScene();
	else if (wants("EXPERIENCE_RUNTIME_QUADRANT_SCENE")) runtime.installQuadrantProductionScene();
	else if (wants("EXPERIENCE_RUNTIME_FX_SCENE")) runtime.installSharedEffectsGalleryProductionScene();
	else if (wants("EXPERIENCE_RUNTIME_PHOSPHOR_CONTOURS_SCENE")) runtime.installPhosphorContoursProductionScene();
	else if (wants("EXPERIENCE_RUNTIME_MOSAIC_SCENE")) runtime.installMosaicAssemblyProductionScene();
	else if (wants("EXPERIENCE_RUNTIME_MORPHO_SCENE")) runtime.installMorphogenicAtlasProductionScene();
	else if (wants("EXPERIENCE_RUNTIME_SHRED_SCENE")) runtime.installShredReconstructionProductionScene();
	else if (wants("EXPERIENCE_RUNTIME_RAW_VIDEO_SCENE")) runtime.installRawVideoProductionScene();
	else if (wants("EXPERIENCE_RUNTIME_CRT_SCENE")) runtime.installCrtPhosphorProductionScene();
	else if (wants("EXPERIENCE_RUNTIME_ATLAS_SCENE")) runtime.installNoveltyAtlasProductionScene();
	else if (wants("EXPERIENCE_RUNTIME_SEISMOGRAPH_SCENE")) runtime.installTemporalSeismographProductionScene();
	else if (wants("EXPERIENCE_RUNTIME_OPTICAL_SCENE")) runtime.installOpticalLensProductionScene();
	else if (wants("EXPERIENCE_RUNTIME_SPATFRAG_SCENE")) runtime.installSpatialFragmentationProductionScene();
	else if (wants("EXPERIENCE_RUNTIME_SYMBIOTIC_SCENE")) runtime.installSymbioticOpticsProductionScene();
	else runtime.installBlobProductionScene(Roster::Production);

	// An explicit settings path wins over the installation's own file.
	const char* settingsPath = std::getenv("EXPERIENCE_RUNTIME_INSTALLATION_SETTINGS");
	runtime.setInstallationSettingsPath(settingsPath ? std::string(settingsPath) : ofToDataPath("installation-settings.json", true));
	runtime.setSkinScheduleEnabled(true);
	runtime.setTypographyPresetEnabled(true);
	runtime.setup();
}

void ofApp::update() {
	runtime.update(ofGetLastFrameTime());
}

void ofApp::draw() {
	runtime.draw();
}

void ofApp::exit() {
	runtime.exit();
}

void ofApp::mousePressed(int x, int y, int) {
	// Framebuffer pixels; the runtime maps them to canvas pixels (RT-007).
	runtime.pointerPressed(static_cast<float>(x), static_cast<float>(y)); // device input: exits IMMERSIVE (only effect today)
}

void ofApp::keyPressed(int key) {
	runtime.keyPressed(key);
}
