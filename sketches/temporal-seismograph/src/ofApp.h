#pragma once
#include "ofMain.h"
#include "SeismographEngine.h"

// temporal-seismograph (standalone). Uses its own ofVideoPlayer over the shared media root (like the other
// standalone sketches); the production scene uses the canonical VideoPlaybackService instead. Same tseis::Engine.
// Keys: N/P next/prev clip, V next mode, S screenshot, R reset history
// Env: TS_VIDEO=<substring> TS_SHOT=<png> TS_SHOT_FRAMES=<n> TS_PERF=<frames> TS_MODE=<0..4> TS_SAMPLE=<steps> TS_TIME=<steps>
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
	tseis::Engine engine_;
	std::string key_;
	int activations_ = 0, frameNo_ = 0, shotFrames_ = 300, perf_ = 0;
	std::string shot_;
	double perfSum_ = 0, lastT_ = 0; int perfN_ = 0;
};
