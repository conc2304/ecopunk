#pragma once
// OpticalLensRenderer - single full-frame post pass that draws a source texture
// with up to kMaxLenses refractive glass regions. Owns only its shader. No
// playlist/video selection, no HUD, no FBOs, no readbacks. GL state touched by
// draw(): shader bind + quad; blending is disabled for the pass and restored.
#include "ofMain.h"
#include "OpticalLens.h"
#include "OpticalLensShaders.h"
#include <cmath>

namespace optlens {

class OpticalLensRenderer {
public:
	bool setup() {
		shader.unload();
		bool ok = shader.setupShaderFromSource(GL_VERTEX_SHADER, std::string(kLensHeader) + kLensVert)
			&& shader.setupShaderFromSource(GL_FRAGMENT_SHADER, std::string(kLensHeader) + "#define MAXL " + std::to_string(kMaxLenses) + "\n" + kLensFrag)
			&& shader.linkProgram();
		ready = ok;
		if (!ok) ofLogError("optlens") << "shader failed to compile/link";
		return ok;
	}
	void exit() { shader.unload(); ready = false; }
	bool isReady() const { return ready; }

	// src: video texture (GL_TEXTURE_2D, i.e. ofDisableArbTex()). Drawn cover-fit to
	// canvasW x canvasH (logical px). phases: wrapped [0,2pi) animation phases.
	// count==0 (or all presence 0) reproduces the undistorted base video.
	void draw(const ofTexture& src, const LensArray& lenses, int count, const OpticalLensParams& P,
			  float canvasW, float canvasH, const std::array<float, 4>& phases) {
		if (!ready || !src.isAllocated()) return;
		count = std::max(0, std::min(count, kMaxLenses));
		float vw = src.getWidth(), vh = src.getHeight();
		float s = std::max(canvasW / vw, canvasH / vh); // cover
		float vidSx = canvasW / (s * vw), vidSy = canvasH / (s * vh);

		float la[kMaxLenses * 4] = {}, lb[kMaxLenses * 4] = {}, lc[kMaxLenses * 4] = {};
		for (int i = 0; i < count; i++) {
			const OpticalLens& L = lenses[i];
			float hl = (L.shape == Shape::Capsule) ? L.halfLength : 0.f;
			la[i*4+0] = L.cx * canvasW; la[i*4+1] = L.cy * canvasH;
			la[i*4+2] = hl * canvasH;   la[i*4+3] = std::max(L.radius * canvasH, 1.f);
			lb[i*4+0] = std::cos(L.rotation); lb[i*4+1] = std::sin(L.rotation);
			lb[i*4+2] = ofClamp(L.presence, 0.f, 1.f); lb[i*4+3] = std::max(L.magnification, 1.f);
			lc[i*4+0] = L.refraction; lc[i*4+1] = ofClamp(L.smear, 0.f, 1.f);
			lc[i*4+2] = L.hue; lc[i*4+3] = L.phase;
		}
		GLboolean blend = glIsEnabled(GL_BLEND);
		glDisable(GL_BLEND);
		shader.begin();
		shader.setUniformTexture("tex0", src, 0);
		shader.setUniform2f("uRes", canvasW, canvasH);
		shader.setUniform2f("uVidScale", vidSx, vidSy);
		shader.setUniform1i("uCount", count);
		shader.setUniform4fv("uLA", la, kMaxLenses);
		shader.setUniform4fv("uLB", lb, kMaxLenses);
		shader.setUniform4fv("uLC", lc, kMaxLenses);
		shader.setUniform1f("uRefr", P.refraction);
		shader.setUniform1f("uMag", P.magnification);
		shader.setUniform1f("uDisp", P.dispersion);
		shader.setUniform1f("uRimW", P.rimWidth);
		shader.setUniform1f("uRimI", P.rimIntensity);
		shader.setUniform1f("uWob", P.wobble);
		shader.setUniform1f("uTint", P.tint);
		shader.setUniform1f("uSmear", P.smear);
		shader.setUniform1f("uSpec", P.specular);
		shader.setUniform1f("uAA", P.edgeSoftness);
		shader.setUniform1f("uScale", canvasH / 720.f);
		shader.setUniform1i("uDebug", P.debugView);
		shader.setUniform1i("uMerge", P.merge ? 1 : 0);
		shader.setUniform1f("uMergeK", std::max(P.mergeBlend, 0.002f) * canvasH);
		shader.setUniform1f("uMergeDepth", std::max(P.mergeDepth, 0.01f) * canvasH);
		shader.setUniform4f("uPh", phases[0], phases[1], phases[2], phases[3]);
		ofDrawRectangle(0, 0, canvasW, canvasH);
		shader.end();
		if (blend) glEnable(GL_BLEND);
	}

private:
	ofShader shader;
	bool ready = false;
};

} // namespace optlens
