#pragma once

#include "ofMain.h"
#include "ofApp.h"

#include <memory>
#include <string>

// SplashApp — a deliberately tiny gate in front of the full experience.
//
// Why it exists: on the Pi, ofApp::setup() (scenes, decoders, shaders) is heavy enough that ssh tunnels can
// hang while it runs, which makes deployment awkward. SplashApp is the process's top-level ofBaseApp; it draws
// a cheap procedural animation (polylines and text only: no shaders, video or ExperienceRuntime) and does NOT
// construct ofApp until a key or pointer press arrives, or kDwellSeconds pass. The dwell gives a developer time
// to quit or stop the app, while an unattended installation still starts by itself. After that it forwards the
// openFrameworks callback surface to the real ofApp, unchanged. Every non-maintenance launch goes through it.
class SplashApp : public ofBaseApp {
public:
	void setup() override {
		ofSetFrameRate(30);          // static-ish; leave CPU/GPU to whatever else the Pi is doing
		ofSetVerticalSync(true);
		ofSetCircleResolution(24);
		ofBackground(0);
		// Madawaska River, same font file Blueprint Emergence uses (deployed to bin/data/fonts by the asset sync).
		// Sized for the current framebuffer; if the file is missing, fall back to the scaled bitmap font.
		const float s = static_cast<float>(ofGetHeight()) / 720.0f;
		fontOk_ = titleFont_.load(kFontPath, std::max(8, static_cast<int>(48 * s)), true)
			&& promptFont_.load(kFontPath, std::max(8, static_cast<int>(17 * s)), true);
		if (!fontOk_) {
			ofLogWarning("Splash") << kFontPath << " not found; using the bitmap font";
			renderText(titleFbo_, kTitle);
			renderText(promptFbo_, kPrompt);
		}
		startTime_ = ofGetElapsedTimef(); // last, so the dwell counts from when the splash is ready
	}

	void update() override {
		if (app_) { app_->update(); return; }
		if (startRequested_ || secondsLeft() <= 0.0f) launch();
	}

	void draw() override {
		if (app_) { app_->draw(); return; }
		drawSplash();
	}

	void keyPressed(int key) override {
		if (app_) { app_->keyPressed(key); return; }
		if (key == OF_KEY_ESC) return;   // ESC keeps its stock behaviour here (quit) and is not "continue"
		if (isModifierKey(key)) return;  // a lone Shift/Ctrl/Alt/Super is not a deliberate "continue"
		startRequested_ = true;          // launch from update(), after this frame has been presented
	}

	void mousePressed(int x, int y, int button) override {
		if (app_) { app_->mousePressed(x, y, button); return; }
		startRequested_ = true;
	}

	void exit() override {
		if (app_) app_->exit();
	}

private:
	static bool isModifierKey(int key) {
		return key == OF_KEY_SHIFT || key == OF_KEY_CONTROL || key == OF_KEY_ALT || key == OF_KEY_SUPER
			|| key == OF_KEY_LEFT_SHIFT || key == OF_KEY_RIGHT_SHIFT || key == OF_KEY_LEFT_CONTROL
			|| key == OF_KEY_RIGHT_CONTROL || key == OF_KEY_LEFT_ALT || key == OF_KEY_RIGHT_ALT
			|| key == OF_KEY_LEFT_SUPER || key == OF_KEY_RIGHT_SUPER;
	}

	float secondsLeft() const {
		return kDwellSeconds - (static_cast<float>(ofGetElapsedTimef()) - startTime_);
	}

	void launch() {
		ofLogNotice("Splash") << (startRequested_ ? "key pressed" : "dwell time elapsed") << "; starting the full experience";
		// One frame of "starting" feedback is not possible without drawing here, so just hand over: the splash
		// stays on screen (last presented frame) until ofApp::setup() finishes and its first draw swaps in.
		app_ = std::make_unique<ofApp>();
		app_->setup();
		startRequested_ = false;
	}

	// ---- drawing (composition is 1280x720, scaled to the framebuffer; see PresentationTransform.h) ----
	void drawSplash() {
		const float t = static_cast<float>(ofGetElapsedTimef());
		const float W = static_cast<float>(ofGetWidth()), H = static_cast<float>(ofGetHeight());
		const float s = H / 720.0f;
		const float cx = W * 0.5f;

		ofBackground(4, 7, 6);
		drawTerrain(t, W, H, s);

		// Soft dark band behind the title so it reads over the lines.
		ofSetColor(4, 7, 6, 170);
		ofDrawRectangle(0, H * 0.5f - 90 * s, W, 170 * s);

		// Title: bitmap font via a tiny cached FBO (no font file to ship or load on the Pi).
		const float scale = 3.0f * s;
		const float tw = fontOk_ ? titleFont_.stringWidth(kTitle) : 8.0f * static_cast<float>(std::string(kTitle).size()) * scale;
		const float breathe = 0.82f + 0.18f * std::sin(t * 1.3f);
		ofSetColor(120, 255, 190, static_cast<int>(255 * breathe));
		if (fontOk_) titleFont_.drawString(kTitle, cx - tw * 0.5f, H * 0.5f);
		else drawText(titleFbo_, cx - tw * 0.5f, H * 0.5f, scale);

		// Thin rule under the title, exactly as wide as the title.
		ofSetColor(120, 255, 190, 90);
		ofSetLineWidth(1.0f);
		ofDrawLine(cx - tw * 0.5f, H * 0.5f + 16 * s, cx + tw * 0.5f, H * 0.5f + 16 * s);

		// Prompt, blinking slowly.
		const float pscale = 1.25f * s;
		const float pw = fontOk_ ? promptFont_.stringWidth(kPrompt) : 8.0f * static_cast<float>(std::string(kPrompt).size()) * pscale;
		const float blink = 0.5f + 0.5f * std::sin(t * 2.6f);
		ofSetColor(200, 255, 225, static_cast<int>(60 + 195 * blink));
		if (fontOk_) promptFont_.drawString(kPrompt, cx - pw * 0.5f, H * 0.5f + 52 * s);
		else drawText(promptFbo_, cx - pw * 0.5f, H * 0.5f + 48 * s, pscale);

		// Countdown to the automatic start, steady (not blinking) under the prompt.
		const std::string countdown = "starting automatically in "
			+ ofToString(std::max(0, static_cast<int>(std::ceil(secondsLeft())))) + " s";
		const float dw = fontOk_ ? promptFont_.stringWidth(countdown) : 8.0f * static_cast<float>(countdown.size());
		ofSetColor(200, 255, 225, 150);
		if (fontOk_) promptFont_.drawString(countdown, cx - dw * 0.5f, H * 0.5f + 76 * s);
		else ofDrawBitmapString(countdown, cx - dw * 0.5f, H * 0.5f + 76 * s);
		ofSetColor(255);
	}

	// Bitmap text is rendered ONCE at 1x into a tiny FBO (white on transparent), then drawn scaled up with nearest
	// filtering and tinted by the current colour. (ofDrawBitmapString itself ignores ofScale.)
	static void renderText(ofFbo& fbo, const char* text) {
		const int w = 8 * static_cast<int>(std::string(text).size()), h = 14;
		fbo.allocate(w, h, GL_RGBA);
		fbo.getTexture().setTextureMinMagFilter(GL_NEAREST, GL_NEAREST);
		fbo.begin();
		ofClear(255, 255, 255, 0);
		ofSetColor(255);
		ofDrawBitmapString(text, 0, 11);
		fbo.end();
	}

	static void drawText(ofFbo& fbo, float x, float y, float scale) {
		fbo.draw(x, y - 11.0f * scale, fbo.getWidth() * scale, fbo.getHeight() * scale);
	}

	// Stacked ridge lines (a "signal / terrain" look): each row is a polyline whose height is a sum of drifting
	// sines. ~26 rows x 64 points — a few thousand vertices per frame, no allocation beyond the polyline buffer.
	void drawTerrain(float t, float W, float H, float s) {
		constexpr int kRows = 26;
		constexpr int kCols = 64;
		ofSetLineWidth(1.0f);
		for (int r = 0; r < kRows; ++r) {
			const float fr = static_cast<float>(r) / (kRows - 1);      // 0 (far/top) .. 1 (near/bottom)
			const float baseY = H * (0.18f + 0.78f * fr);
			const float amp = (10.0f + 46.0f * fr) * s;
			line_.clear();
			for (int c = 0; c < kCols; ++c) {
				const float fc = static_cast<float>(c) / (kCols - 1);
				const float x = fc * W;
				const float n = std::sin(fc * 6.0f + t * 0.35f + fr * 3.1f)
					+ 0.6f * std::sin(fc * 13.0f - t * 0.55f + r * 0.7f)
					+ 0.3f * std::sin(fc * 27.0f + t * 0.9f - fr * 5.0f);
				const float edge = std::sin(fc * PI);                   // pin the ends so lines taper at the sides
				line_.addVertex(x, baseY - n * amp * edge);
			}
			ofSetColor(40, 200 - static_cast<int>(70 * (1.0f - fr)), 140, static_cast<int>(35 + 110 * fr));
			line_.draw();
		}
	}

	std::unique_ptr<ofApp> app_;
	bool startRequested_ = false;
	float startTime_ = 0.0f;
	static constexpr float kDwellSeconds = 60.0f;
	ofPolyline line_;
	ofFbo titleFbo_, promptFbo_;      // bitmap fallback only
	ofTrueTypeFont titleFont_, promptFont_;
	bool fontOk_ = false;
	static constexpr const char* kFontPath = "fonts/MadawaskaRiver.otf";
	static constexpr const char* kTitle = "CLYZBY Fieldworks";
	static constexpr const char* kPrompt = "press any key to continue";
};
