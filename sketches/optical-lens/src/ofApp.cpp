#include "ofApp.h"
#include "../../../shared/src/video-playback/SharedMediaRoot.h"
#include <cstdlib>

static const float kTwoPi = 6.2831853f;

void ofApp::setup() {
	ofSetFrameRate(60);
	ofSetVerticalSync(!std::getenv("OL_NOVSYNC"));
	ofDisableArbTex(); // GL_TEXTURE_2D, normalized UVs (matches sampler2D in the lens shader)
	ofBackground(0);
	ofLogNotice("optlens") << "GL " << glGetString(GL_VERSION) << " / GLSL " << glGetString(GL_SHADING_LANGUAGE_VERSION)
						   << " / " << glGetString(GL_RENDERER);

	ofDirectory local(ofToDataPath("media", true));
	std::string dir = (local.exists() && local.listDir() > 0) ? ofToDataPath("media", true) : ecopunk::sharedMediaRoot();
	ofDirectory d(dir);
	d.allowExt("mp4"); d.allowExt("mov"); d.allowExt("m4v");
	if (d.exists()) { d.listDir(); d.sort(); for (auto& f : d.getFiles()) clips.push_back(f.getAbsolutePath()); }
	ofLogNotice("optlens") << clips.size() << " clips in " << dir;

	int start = 0;
	if (const char* n = std::getenv("OL_VIDEO"))
		for (size_t i = 0; i < clips.size(); i++) if (clips[i].find(n) != std::string::npos) { start = (int)i; break; }
	openVideo(start);

	renderer.setup();
	renderer.setForceFullFrame(std::getenv("OL_FULLFRAME") != nullptr); // original single full-frame pass (A/B against the lens-region path)

	seed = std::getenv("OL_SEED") ? (uint32_t)std::atoi(std::getenv("OL_SEED")) : 1u;
	int comp = std::getenv("OL_COMP") ? std::atoi(std::getenv("OL_COMP")) : 0;
	director.setAspect(float(ofGetWidth()) / float(ofGetHeight()));
	director.init(seed, comp);
	if (const char* e = std::getenv("OL_FIXED_DT")) fixedDt = (float)std::atof(e);
	if (const char* e = std::getenv("OL_SHOT")) shotPath = e;
	if (const char* e = std::getenv("OL_SHOT_FRAMES")) shotFrames = std::atoi(e);
	if (const char* e = std::getenv("OL_PAUSE")) pausePos = (float)std::atof(e);
	if (const char* e = std::getenv("OL_PERF")) perfFrames = std::atoi(e);
	if (std::getenv("OL_BASE")) baseOnly = true;
	if (std::getenv("OL_NOCYCLE") || !shotPath.empty()) autoCycle = false;
	if (std::getenv("OL_NOGUI") || !shotPath.empty()) showGui = false;
	if (const char* e = std::getenv("OL_DEBUG")) gDebug = std::atoi(e);
	if (const char* e = std::getenv("OL_ROT90")) rot90 = std::atoi(e) != 0;
	if (const char* e = std::getenv("OL_EMPTY")) lensesOn = std::atoi(e) == 0;
	if (const char* e = std::getenv("OL_REFR")) gRefr = (float)std::atof(e);
	if (const char* e = std::getenv("OL_TINT")) gTint = (float)std::atof(e);
	director.setAutoCycle(autoCycle);

	gui.setup("optical-lens (dev)");
	gui.add(gRefr); gui.add(gMag); gui.add(gDisp); gui.add(gRimW); gui.add(gRimI);
	gui.add(gWob); gui.add(gTint); gui.add(gSmear); gui.add(gSpec); gui.add(gSpeed);
	gui.add(gDebug); gui.add(gFreeze);
	gui.setPosition(10, 10);
	lastT = ofGetElapsedTimeMillis() / 1000.0;
}

void ofApp::openVideo(int index) {
	if (clips.empty()) return;
	clipIndex = (index % (int)clips.size() + (int)clips.size()) % (int)clips.size();
	video.close(); // releases previous texture/decoder
	if (video.load(clips[clipIndex])) {
		video.setLoopState(OF_LOOP_NORMAL);
		video.setVolume(0);
		video.play();
		awaitingFrame = true; // never draw the previous clip's imagery
		ofLogNotice("optlens") << "video: " << clips[clipIndex];
	} else ofLogError("optlens") << "video load failed: " << clips[clipIndex];
}

void ofApp::applyGui() {
	P.refraction = gRefr; P.magnification = gMag; P.dispersion = gDisp; P.rimWidth = gRimW; P.rimIntensity = gRimI;
	P.wobble = gWob; P.tint = gTint; P.smear = gSmear; P.specular = gSpec; P.debugView = gDebug;
}

void ofApp::update() {
	video.update();
	if (awaitingFrame && video.isFrameNew()) {
		awaitingFrame = false;
		if (pausePos >= 0.f) { video.setPosition(pausePos); video.setPaused(true); } // deterministic frame for checks
	}
	float dt = fixedDt > 0.f ? fixedDt : (float)ofGetLastFrameTime();
	director.setAspect(float(ofGetWidth()) / float(ofGetHeight()));
	if (!gFreeze) {
		director.setMotionSpeed(gSpeed);
		director.setRotationOffset(rot90 ? 1.5707963f : 0.f);
		director.setAutoCycle(autoCycle);
		director.update(dt);
		const float rates[4] = {0.35f, 0.27f, 0.05f, 0.11f};
		for (int i = 0; i < 4; i++) { phases[i] = std::fmod(phases[i] + rates[i] * dt * gSpeed, kTwoPi); }
	} else {
		director.update(0.f);
	}
	applyGui();
}

void ofApp::draw() {
	ofBackground(0);
	double t0 = ofGetElapsedTimeMicros();
	float W = ofGetWidth(), H = ofGetHeight();
	if (!awaitingFrame && video.isLoaded() && video.getTexture().isAllocated()) {
		const ofTexture& tex = video.getTexture();
		if (baseOnly) {
			float s = std::max(W / tex.getWidth(), H / tex.getHeight());
			float w = tex.getWidth() * s, h = tex.getHeight() * s;
			ofSetColor(255);
			tex.draw((W - w) * 0.5f, (H - h) * 0.5f, w, h);
		} else {
			P.merge = director.merge(); P.mergeBlend = director.mergeBlend(); P.mergeDepth = director.mergeDepth();
			renderer.draw(tex, director.lenses(), lensesOn ? director.count() : 0, P, W, H, phases);
		}
	}
	if (showGui) {
		gui.draw();
		ofSetColor(255);
		ofDrawBitmapStringHighlight(std::string("comp: ") + LensDirector::compositionName(director.composition()) + "  [" + LensDirector::dialLabel(director.composition(), 0) + " " + ofToString(LensDirector::dialPhysical(director.composition(), 0, director.dial(director.composition(), 0)), 1) + LensDirector::dialUnit(director.composition(), 0) + " | " + LensDirector::dialLabel(director.composition(), 1) + " " + ofToString(LensDirector::dialPhysical(director.composition(), 1, director.dial(director.composition(), 1)), 1) + LensDirector::dialUnit(director.composition(), 1) + "]" + "  seed " + ofToString(seed)
			+ "  lenses " + ofToString(lensesOn ? director.activeCount() : 0) + "  " + ofToString(ofGetFrameRate(), 1) + " fps"
			+ (baseOnly ? "  [BASE ONLY]" : ""), 10, H - 14);
	}
	frameNo++;
	if (perfFrames > 0 && frameNo > 30) { // skip warmup
		double now = ofGetElapsedTimeMillis() / 1000.0;
		perfSum += (now - lastT); perfN++;
		if (perfN >= perfFrames) {
			ofLogNotice("optlens") << "PERF " << (baseOnly ? "base-only" : "lens") << " avg frame ms " << (perfSum / perfN * 1000.0)
								   << " over " << perfN << " frames, viewport " << ofGetViewportWidth() << "x" << ofGetViewportHeight();
			ofExit(0);
		}
	}
	lastT = ofGetElapsedTimeMillis() / 1000.0;
	if (!shotPath.empty() && frameNo == shotFrames) { savePng(shotPath); ofExit(0); }
	(void)t0;
}

void ofApp::savePng(const std::string& path) {
	ofImage img;
	img.grabScreen(0, 0, ofGetViewportWidth(), ofGetViewportHeight());
	img.save(path);
	for (int i = 0; i < director.count(); i++) { const auto& L = director.lenses()[i];
		if (L.presence > 0.003f) ofLogNotice("optlens") << "lens" << i << " c=(" << L.cx << "," << L.cy << ") r=" << L.radius << " hl=" << L.halfLength
			<< " rot=" << L.rotation << " pres=" << L.presence << " mag=" << L.magnification; }
	ofLogNotice("optlens") << "saved " << path << " (" << img.getWidth() << "x" << img.getHeight() << ")";
}

void ofApp::keyPressed(int key) {
	switch (key) {
	case 'n': case 'N': director.next(); break;
	case '1': director.setComposition(0, false); break;
	case '2': director.setComposition(1, false); break;
	case '3': director.setComposition(2, false); break;
	case '4': director.setComposition(3, false); break;
	case '5': director.setComposition(4, false); break;
	case '6': director.setComposition(5, false); break;
	case '7': director.setComposition(6, false); break;
	case ',': director.setDial(director.composition(), 0, director.dial(director.composition(), 0) - 0.1f); break;
	case '.': director.setDial(director.composition(), 0, director.dial(director.composition(), 0) + 0.1f); break;
	case ';': director.setDial(director.composition(), 1, director.dial(director.composition(), 1) - 0.1f); break;
	case '\'': director.setDial(director.composition(), 1, director.dial(director.composition(), 1) + 0.1f); break;
	case 'r': case 'R': seed = ofRandomuf() * 1e6f + 1; director.reseed(seed); ofLogNotice("optlens") << "seed " << seed; break;
	case 'f': case 'F': gFreeze = !gFreeze; break;
	case 'a': case 'A': autoCycle = !autoCycle; break;
	case 'g': case 'G': showGui = !showGui; break;
	case 'd': case 'D': gDebug = (gDebug + 1) % 4; break;
	case 'b': case 'B': baseOnly = !baseOnly; break;
	case 'o': case 'O': rot90 = !rot90; break;
	case 'l': case 'L': lensesOn = !lensesOn; break;
	case '[': openVideo(clipIndex - 1); break;
	case ']': openVideo(clipIndex + 1); break;
	case 's': case 'S': savePng(ofToDataPath("optical-lens-" + ofGetTimestampString() + ".png", true)); break;
	}
}

void ofApp::exit() {
	video.close();
	renderer.exit();
}
