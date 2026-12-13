#pragma once
// SpatialFragmentationRenderer - one fullscreen quad + one UV-displacement fragment shader. No FBOs, no readback, no history.
// Draws into the CURRENT target (window or the runtime's scene FBO). GL state touched: shader bind + geometry; blending disabled
// for the pass and restored.
#include "ofMain.h"
#include "PhosphorContoursShaders.h" // phc::kNoise (hash21 / vnoise)
#include "SpatialFragmentationParams.h"
#include "SpatialFragmentationShaders.h"

#include <cmath>

namespace spatfrag {

struct RenderParams {
	Dials dials;
	float time = 0.f;
	float seedA = 0.f, seedB = 0.f;
	float waveAngle = 0.7853982f; // traveling-wave propagation (0 horizontal, pi/2 vertical, pi/4 diagonal)
};

class SpatialFragmentationRenderer {
public:
	bool setup() {
		shader_.unload();
		const std::string head = kHeader;
		ready_ = shader_.setupShaderFromSource(GL_VERTEX_SHADER, head + kVert)
			&& shader_.setupShaderFromSource(GL_FRAGMENT_SHADER, head + phc::kNoise + kFrag)
			&& shader_.linkProgram();
		if (!ready_) ofLogError("spatfrag") << "shader failed to compile/link";
		return ready_;
	}
	void exit() { shader_.unload(); ready_ = false; }
	bool isReady() const { return ready_; }
	const GridGeometry& lastGrid() const { return grid_; }

	// src: GL_TEXTURE_2D video texture (ofDisableArbTex). Cover-fit to canvasW x canvasH.
	void draw(const ofTexture& src, const RenderParams& P, float canvasW, float canvasH) {
		if (!ready_ || !src.isAllocated()) return;
		const float s = std::max(canvasW / src.getWidth(), canvasH / src.getHeight());
		grid_ = computeGrid(int(canvasW), int(canvasH), tileFraction(P.dials.tile));
		const float cell = float(grid_.cellPx);
		const int pat = std::clamp(P.dials.pattern, 0, kPatterns - 1);
		GLboolean blend = glIsEnabled(GL_BLEND);
		glDisable(GL_BLEND);
		shader_.begin();
		shader_.setUniformTexture("tex0", src, 0);
		shader_.setUniform2f("uRes", canvasW, canvasH);
		shader_.setUniform2f("uVidScale", canvasW / (s * src.getWidth()), canvasH / (s * src.getHeight()));
		shader_.setUniform1f("uCell", cell);
		shader_.setUniform2f("uGrid", canvasW / cell, canvasH / cell);
		shader_.setUniform1f("uTime", P.time);
		shader_.setUniform2f("uSeed", P.seedA, P.seedB);
		shader_.setUniform1i("uPattern", pat);
		shader_.setUniform1i("uBoundary", std::clamp(P.dials.boundary, 0, kBoundaries - 1));
		shader_.setUniform1i("uTone", std::clamp(P.dials.tone, 0, kTones - 1));
		shader_.setUniform1f("uStrength", strengthCells(P.dials.strength));
		shader_.setUniform1f("uFreq", frequency(P.dials.coherence));
		shader_.setUniform1f("uRate", rate(P.dials.speed));
		shader_.setUniform2f("uDir", std::cos(P.waveAngle), std::sin(P.waveAngle));
		ofDrawRectangle(0, 0, canvasW, canvasH);
		shader_.end();
		if (blend) glEnable(GL_BLEND);
	}

private:
	ofShader shader_;
	GridGeometry grid_;
	bool ready_ = false;
};

} // namespace spatfrag
