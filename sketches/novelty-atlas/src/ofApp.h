#pragma once
#include "ofMain.h"
#include "AtlasEffects.h"

// novelty-atlas (standalone). Uses its own ofVideoPlayer over the shared media root (like the other standalone
// sketches); the production scene uses the canonical VideoPlaybackService instead. Same natlas::Engine.
// Keys: N/P next/prev clip, C next composition (NEXT MODE), V next variant (RECONFIGURE), S screenshot, R reset
// Env: NA_FILE=<absolute clip path> NA_VIDEO=<substring> NA_SHOT=<png> NA_SHOT_FRAMES=<n> NA_PERF=<frames> NA_VARIANT=<0..2> NA_COMP=<0..5>
//      NA_SHOT_WHEN=<inspecting|any> (screenshot waits for an inspection with a captured specimen when "inspecting")
class ofApp : public ofBaseApp {
public:
	void setup() override;
	void update() override;
	void draw() override;
	void keyPressed(int key) override;
	void exit() override;
private:
	void openVideo(int i);
	ofVideoPlayer video_;
	std::vector<std::string> clips_;
	int clip_ = -1;
	natlas::Engine engine_;
	natlas::EffectBridge fx_;
	int activations_ = 0, frameNo_ = 0, shotFrames_ = 300, perf_ = 0;
	std::string shot_, shotWhen_;
	bool baseline_ = false;
	// dev-only evidence hooks: NA_SCRIPT="comp:seconds,..." switches modes on a timeline, NA_REC=<dir> dumps timed frames, NA_NOTRAYS=1 skips tray drawing
	std::vector<std::pair<int, float>> script_; size_t scriptIdx_ = 0; float scriptT_ = 0.f; std::string recDir_; double recLast_ = 0; int recN_ = 0;
	double perfSum_ = 0, lastT_ = 0, perfMax_ = 0; int perfN_ = 0;
};
