#include "ofApp.h"
#include "../../../shared/src/video-playback/SharedMediaRoot.h"
#include <cstdlib>

void ofApp::setup() {
	ofSetFrameRate(60);
	ofBackground(0);
	ofDirectory d(ecopunk::sharedMediaRoot());
	d.allowExt("mp4"); d.allowExt("mov"); d.allowExt("m4v");
	if (d.exists()) { d.listDir(); d.sort(); for (auto& f : d.getFiles()) clips_.push_back(f.getAbsolutePath()); }
	int start = 0;
	if (const char* n = std::getenv("TS_VIDEO")) for (size_t i = 0; i < clips_.size(); i++) if (clips_[i].find(n) != std::string::npos) { start = (int)i; break; }
	if (const char* e = std::getenv("TS_SHOT")) shot_ = e;
	if (const char* e = std::getenv("TS_SHOT_FRAMES")) shotFrames_ = std::atoi(e);
	if (const char* e = std::getenv("TS_PERF")) perf_ = std::atoi(e);
	engine_.setup(1280, 720);
	if (const char* e = std::getenv("TS_MODE")) engine_.setMode(std::atoi(e));
	if (const char* e = std::getenv("TS_SAMPLE")) engine_.stepSample(std::atoi(e));
	if (const char* e = std::getenv("TS_TIME")) engine_.stepTime(std::atoi(e));
	engine_.setFont(ofToDataPath("fonts/MadawaskaRiver.otf", true), 30);
	openVideo(start);
	lastT_ = ofGetElapsedTimeMillis() / 1000.0;
}

void ofApp::openVideo(int i) {
	if (clips_.empty()) return;
	clip_ = (i % (int)clips_.size() + (int)clips_.size()) % (int)clips_.size();
	video_.close();
	if (video_.load(clips_[clip_])) { video_.setLoopState(OF_LOOP_NORMAL); video_.setVolume(0); video_.play(); activations_++; }
	ofLogNotice("temporal-seismograph") << "video: " << clips_[clip_];
}

void ofApp::update() {
	video_.update();
	tseis::MediaIn in;
	if (video_.isLoaded() && video_.getTexture().isAllocated()) {
		in.tex = &video_.getTexture();
		in.pix = &video_.getPixels();
		in.frameNew = video_.isFrameNew();
		in.positionSeconds = video_.getPosition() * video_.getDuration();
	}
	in.key = std::to_string(clip_) + "#" + std::to_string(activations_);
	engine_.update((float)ofGetLastFrameTime(), in);
}

void ofApp::draw() {
	ofBackground(0);
	const ofTexture* t = (video_.isLoaded() && video_.getTexture().isAllocated()) ? &video_.getTexture() : nullptr;
	engine_.draw(t, ofGetWidth(), ofGetHeight());
	frameNo_++;
	if (perf_ > 0 && frameNo_ > 60) {
		double now = ofGetElapsedTimeMillis() / 1000.0; perfSum_ += now - lastT_; perfN_++;
		if (perfN_ >= perf_) { ofLogNotice("temporal-seismograph") << "PERF avg frame ms " << perfSum_ / perfN_ * 1000.0 << " update us " << engine_.updateCostUs() << " draw us " << engine_.drawCostUs(); ofExit(0); }
	}
	lastT_ = ofGetElapsedTimeMillis() / 1000.0;
	if (!shot_.empty() && frameNo_ == shotFrames_) { ofImage img; img.grabScreen(0, 0, ofGetViewportWidth(), ofGetViewportHeight()); img.save(shot_); ofExit(0); }
}

void ofApp::keyPressed(int key) {
	if (key == 'n') openVideo(clip_ + 1);
	else if (key == 'p') openVideo(clip_ - 1);
	else if (key == 'v') engine_.nextMode();
	else if (key == 'r') engine_.resetHistory();
	else if (key == 's') { ofImage img; img.grabScreen(0, 0, ofGetViewportWidth(), ofGetViewportHeight()); img.save("temporal-seismograph.png"); }
}

void ofApp::exit() { engine_.release(); video_.close(); }
