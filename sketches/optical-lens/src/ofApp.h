#pragma once
#include "ofMain.h"
#include "ofxGui.h"
#include "OpticalLensRenderer.h"
#include "LensDirector.h"

// optical-lens (experimental, standalone). Not registered with SceneManager.
// Prerecorded video (shared media library) seen through up to 4 floating glass lenses.
// Keys: N next composition  1-7 direct  , . dial0 -/+  ; ' dial1 -/+  R reseed  F freeze  A auto-cycle  G gui
//       D debug view (off/mask/normal/owner)  B base-video-only (perf baseline)
//       O rotate lens 0 by 90deg (SDF orientation check)  L lenses on/off
//       [ ] prev/next video  S screenshot  P print perf
class ofApp : public ofBaseApp {
public:
	void setup() override;
	void update() override;
	void draw() override;
	void keyPressed(int key) override;
	void exit() override;

private:
	void openVideo(int index);
	void applyGui();
	void savePng(const std::string& path);

	optlens::OpticalLensRenderer renderer;
	optlens::OpticalLensParams P;
	LensDirector director;

	ofVideoPlayer video;
	std::vector<std::string> clips;
	int clipIndex = -1;
	bool awaitingFrame = false;

	// dev gui
	ofxPanel gui;
	ofParameter<float> gRefr{"refraction", 1.0f, 0.f, 3.f}, gMag{"magnification", 1.0f, 0.f, 2.f},
		gDisp{"dispersion", 0.45f, 0.f, 2.f}, gRimW{"rim width px", 14.f, 1.f, 60.f}, gRimI{"rim intensity", 0.55f, 0.f, 2.f},
		gWob{"liquid wobble", 0.5f, 0.f, 3.f}, gTint{"tint", 0.25f, 0.f, 1.f}, gSmear{"capsule smear", 1.0f, 0.f, 1.f},
		gSpec{"specular", 0.35f, 0.f, 1.5f}, gSpeed{"motion speed", 1.0f, 0.f, 4.f};
	ofParameter<int> gDebug{"debug view", 0, 0, 3};
	ofParameter<bool> gFreeze{"freeze", false};
	bool showGui = true, lensesOn = true, baseOnly = false, autoCycle = true, rot90 = false;

	std::array<float, 4> phases{{0, 0, 0, 0}};
	float simDt = 0.f, fixedDt = 0.f;
	uint32_t seed = 1;

	// automation / perf
	std::string shotPath; int shotFrames = 90; int frameNo = 0;
	int perfFrames = 0; double perfSum = 0; int perfN = 0; double lastT = 0;
	double msAvg = 0;
	float pausePos = -1.f;
};
