#include "ofApp.h"
#include "../../../shared/src/video-playback/SharedMediaRoot.h"
#include <cstdlib>

void ofApp::setup() {
	ofSetFrameRate(60);
	ofBackground(0);
	ofDirectory d(ecopunk::sharedMediaRoot());
	d.allowExt("mp4"); d.allowExt("mov"); d.allowExt("m4v");
	if (d.exists()) { d.listDir(); d.sort(); for (auto& f : d.getFiles()) clips_.push_back(f.getAbsolutePath()); }
	if (const char* f = std::getenv("NA_FILE")) { clips_.clear(); clips_.push_back(f); } // absolute path override (synthetic test clips)
	int start = 0;
	if (const char* n = std::getenv("NA_VIDEO")) for (size_t i = 0; i < clips_.size(); i++) if (clips_[i].find(n) != std::string::npos) { start = (int)i; break; }
	if (const char* e = std::getenv("NA_SHOT")) shot_ = e;
	if (const char* e = std::getenv("NA_SHOT_FRAMES")) shotFrames_ = std::atoi(e);
	if (const char* e = std::getenv("NA_SHOT_WHEN")) shotWhen_ = e;
	if (const char* e = std::getenv("NA_PERF")) perf_ = std::atoi(e);
	baseline_ = std::getenv("NA_BASELINE") != nullptr;
	engine_.setFont(ofToDataPath("fonts/MadawaskaRiver.otf", true), 13);
	engine_.setup(1280, 720);
	fx_.setup(engine_);
	if (const char* e = std::getenv("NA_VARIANT")) engine_.setVariant(std::atoi(e));
	if (const char* e = std::getenv("NA_COMP")) engine_.setComposition(std::atoi(e));
	if (std::getenv("NA_NOTRAYS")) engine_.setTrayDraw(false);
	if (const char* e = std::getenv("NA_REC")) recDir_ = e;
	if (const char* e = std::getenv("NA_SCRIPT")) { // "5:6,0:6,5:6" = composition 5 for 6 s, composition 0 for 6 s, ...
		std::string sc = e; size_t pos = 0;
		while (pos < sc.size()) { size_t cm = sc.find(',', pos); if (cm == std::string::npos) cm = sc.size(); const std::string tok = sc.substr(pos, cm - pos); const size_t co = tok.find(':'); if (co != std::string::npos) script_.push_back({std::atoi(tok.c_str()), (float)std::atof(tok.c_str() + co + 1)}); pos = cm + 1; }
		if (!script_.empty()) { engine_.setComposition(script_[0].first); }
	}
	openVideo(start);
	lastT_ = ofGetElapsedTimeMillis() / 1000.0;
}

void ofApp::openVideo(int i) {
	if (clips_.empty()) return;
	clip_ = (i % (int)clips_.size() + (int)clips_.size()) % (int)clips_.size();
	video_.close();
	if (video_.load(clips_[clip_])) { video_.setLoopState(OF_LOOP_NORMAL); video_.setVolume(0); video_.play(); activations_++; }
	ofLogNotice("novelty-atlas") << "video: " << clips_[clip_];
}

void ofApp::update() {
	video_.update();
	natlas::MediaIn in;
	if (video_.isLoaded() && video_.getTexture().isAllocated()) {
		in.tex = &video_.getTexture();
		in.pix = &video_.getPixels();
		in.frameNew = video_.isFrameNew();
		in.positionSeconds = video_.getPosition() * video_.getDuration();
	}
	in.key = std::to_string(clip_) + "#" + std::to_string(activations_);
	fx_.tick((float)ofGetLastFrameTime());
	if (!baseline_) engine_.update((float)ofGetLastFrameTime(), in);
}

void ofApp::draw() {
	ofBackground(0);
	const ofTexture* t = (video_.isLoaded() && video_.getTexture().isAllocated()) ? &video_.getTexture() : nullptr;
	if (baseline_ && t) { ofSetColor(255); t->draw(0, 0, ofGetWidth(), ofGetHeight()); } // NA_BASELINE=1: plain video draw for timing comparison
	else engine_.draw(t, ofGetWidth(), ofGetHeight());
	frameNo_++;
	if (perf_ > 0 && frameNo_ > 60) {
		double now = ofGetElapsedTimeMillis() / 1000.0; const double dt = now - lastT_; perfSum_ += dt; perfMax_ = std::max(perfMax_, dt); perfN_++;
		if (perfN_ >= perf_) {
			ofLogNotice("novelty-atlas") << "PERF avg frame ms " << perfSum_ / perfN_ * 1000.0 << " max frame ms " << perfMax_ * 1000.0
				<< " update us " << engine_.updateCostUs() << " draw us " << engine_.drawCostUs()
				<< " detector us " << engine_.detectorCostUs() << " detector max us " << engine_.detectorMaxUs()
				<< " events " << engine_.core().eventsTotal();
			ofExit(0);
		}
	}
	lastT_ = ofGetElapsedTimeMillis() / 1000.0;
	if (!script_.empty()) {
		scriptT_ += (float)ofGetLastFrameTime();
		if (!recDir_.empty() && frameNo_ > 30 && lastT_ - recLast_ >= 1.0 / 12.0) { // timed frame dump (name = ms) for an ffmpeg concat recording
			ofImage img; img.grabScreen(0, 0, ofGetViewportWidth(), ofGetViewportHeight());
			char nm[64]; std::snprintf(nm, sizeof nm, "/f%07d.jpg", int(lastT_ * 1000.0)); img.save(recDir_ + nm, OF_IMAGE_QUALITY_HIGH); recLast_ = lastT_; recN_++;
		}
		if (scriptT_ >= script_[scriptIdx_].second) {
			scriptT_ = 0.f; scriptIdx_++;
			if (scriptIdx_ >= script_.size()) { ofLogNotice("novelty-atlas") << "SCRIPT done, frames recorded " << recN_; ofExit(0); }
			else {
				engine_.setComposition(script_[scriptIdx_].first);
				ofLogNotice("novelty-atlas") << "SWITCH comp=" << engine_.composition() << " clip=" << clip_ << " pos=" << video_.getPosition() * video_.getDuration() << " playing=" << video_.isPlaying()
					<< " trays=" << engine_.color().trayCount() << " noveltyEvents=" << engine_.core().eventsTotal() << " retained=" << engine_.core().retainedEvents();
			}
		}
	}
	if (!shot_.empty() && frameNo_ >= shotFrames_) {
		bool ok = true;
		if (shotWhen_ == "inspecting") { // wait until a specimen exists AND an inspection is on screen (with a hard cap)
			int sp[natlas::kMaxDisplaySpecimens]; ok = engine_.core().inspecting() && (engine_.core().maxSpecimens() == 0 || engine_.core().specimens(sp) >= 1) && engine_.core().primaryAlpha() >= 1.f && engine_.core().inspectProgress() * engine_.core().tuning().inspect >= 1.3f;
			if (!ok && frameNo_ < shotFrames_ + 6000) return;
		} else if (shotWhen_ == "first") {
			ok = engine_.core().inspecting() && engine_.core().primaryAlpha() >= 1.f;
			if (!ok && frameNo_ < shotFrames_ + 6000) return;
		}
		ofImage img; img.grabScreen(0, 0, ofGetViewportWidth(), ofGetViewportHeight()); img.save(shot_);
		ofLogNotice("novelty-atlas") << "SHOT frame " << frameNo_ << " state " << int(engine_.core().state()) << " events " << engine_.core().eventsTotal();
		ofExit(0);
	}
}

void ofApp::keyPressed(int key) {
	if (key == 'n') openVideo(clip_ + 1);
	else if (key == 'p') openVideo(clip_ - 1);
	else if (key == 'v') engine_.nextVariant();
	else if (key == 'c') engine_.nextComposition();
	else if (key == 'r') engine_.resetAll();
	else if (key == 's') { ofImage img; img.grabScreen(0, 0, ofGetViewportWidth(), ofGetViewportHeight()); img.save("novelty-atlas.png"); }
}

void ofApp::exit() { engine_.release(); video_.close(); }
