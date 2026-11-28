#pragma once
// OpticalLensRenderer - draws a source texture with up to kMaxLenses refractive glass regions. Owns only its
// shaders and a small scratch mesh. No playlist/video selection, no HUD, no FBOs, no readbacks. GL state touched by
// draw(): shader bind + geometry; blending is disabled for the pass and restored.
//
// Rendering structure (production default; numerically close to, NOT bit-identical with, the original single full-frame pass):
//   1. BASE pass  - one cheap full-frame draw of the graded video (kBaseFrag). This is exactly what the lens shader outputs where no lens covers a pixel.
//   2. LENS pass  - the expensive lens shader (kLensFrag) runs ONLY inside each visible lens's oriented bounding rectangle, padded past the antialiasing edge.
//                   Outside the lens's signed-distance edge band the lens contributes exactly 0 coverage, so those pixels already hold the base colour.
//   The old behaviour (one full-frame lens-shader pass) remains for: merge (metaball) mode, debug views, no visible lens handled as base only, and frames where the
//   lens rectangles would cover most of the frame anyway (two passes would then cost more than one).
// Lenses whose presence is 0 contribute nothing and are not passed to the shader (order-preserving compaction; the "strongest coverage wins, ties to the lower index" rule is unchanged).
#include "ofMain.h"
#include "OpticalLens.h"
#include "OpticalLensShaders.h"
#include <cmath>
#include <vector>

namespace optlens {

class OpticalLensRenderer {
public:
	// Which path the last draw() took (for scene-local diagnostics/tests; never affects output).
	enum class Path { None, FullFrame, BaseOnly, Regions };
	struct Stats { Path path = Path::None; int lenses = 0; float regionAreaFraction = 0.f; };

	bool setup() {
		shader.unload();
		baseShader.unload();
		bool ok = shader.setupShaderFromSource(GL_VERTEX_SHADER, std::string(kLensHeader) + kLensVert)
			&& shader.setupShaderFromSource(GL_FRAGMENT_SHADER, std::string(kLensHeader) + "#define MAXL " + std::to_string(kMaxLenses) + "\n" + kLensFrag)
			&& shader.linkProgram();
		if (!ok) ofLogError("optlens") << "shader failed to compile/link";
		bool baseOk = baseShader.setupShaderFromSource(GL_VERTEX_SHADER, std::string(kLensHeader) + kLensVert)
			&& baseShader.setupShaderFromSource(GL_FRAGMENT_SHADER, std::string(kLensHeader) + kBaseFrag)
			&& baseShader.linkProgram();
		if (!baseOk) ofLogWarning("optlens") << "base shader failed to compile/link: lens regions disabled, using the full-frame pass";
		regionsOk = baseOk;
		ready = ok;
		return ok;
	}
	void exit() { shader.unload(); baseShader.unload(); ready = false; regionsOk = false; }
	bool isReady() const { return ready; }
	const Stats& lastStats() const { return stats_; }
	// Legacy comparison/diagnostic override (default false = region rendering): force the original single full-frame pass (runtime: EXPERIENCE_RUNTIME_OPTICAL_FULLFRAME=1;
	// standalone sketch: OL_FULLFRAME set). Region rendering is the production default; this exists for A/B comparison and rollback.
	void setForceFullFrame(bool on) { forceFull = on; }
	// Reduced-quality option (default false): do not submit a lens whose padded rectangle lies wholly outside the canvas. Such a lens
	// covers no pixel, but dropping it shortens the shader's per-pixel loop and the area estimate that chooses the path. Not applied
	// in merge or debug views, where every lens can influence on-screen pixels.
	void setCullOffscreen(bool on) { cullOffscreen = on; }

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

		// Pack the visible lenses (order-preserving). Debug view 3 colours by slot index, so it keeps every slot.
		const bool keepAll = P.debugView == 3;
		float la[kMaxLenses * 4] = {}, lb[kMaxLenses * 4] = {}, lc[kMaxLenses * 4] = {};
		int n = 0;
		rects.clear();
		for (int i = 0; i < count; i++) {
			const OpticalLens& L = lenses[i];
			const float presence = ofClamp(L.presence, 0.f, 1.f);
			if (presence <= 0.f && !keepAll) continue; // exactly zero coverage everywhere: cannot win a pixel (cov > bestCov(0) is false)
			float hl = (L.shape == Shape::Capsule) ? L.halfLength : 0.f;
			if (cullOffscreen && !P.merge && P.debugView == 0) {
				const float pad = regionPad(P);
				const float r = std::max(L.radius * canvasH, 1.f);
				const float ex = hl * canvasH + r + pad, ey = r + pad;
				const float cs = std::fabs(std::cos(L.rotation)), sn = std::fabs(std::sin(L.rotation));
				const float bx = cs * ex + sn * ey, by = sn * ex + cs * ey;
				const float px = L.cx * canvasW, py = L.cy * canvasH;
				if (px + bx < 0.f || px - bx > canvasW || py + by < 0.f || py - by > canvasH) continue;
			}
			la[n*4+0] = L.cx * canvasW; la[n*4+1] = L.cy * canvasH;
			la[n*4+2] = hl * canvasH;   la[n*4+3] = std::max(L.radius * canvasH, 1.f);
			lb[n*4+0] = std::cos(L.rotation); lb[n*4+1] = std::sin(L.rotation);
			lb[n*4+2] = presence; lb[n*4+3] = std::max(L.magnification, 1.f);
			lc[n*4+0] = L.refraction; lc[n*4+1] = ofClamp(L.smear, 0.f, 1.f);
			lc[n*4+2] = L.hue; lc[n*4+3] = L.phase;
			n++;
		}

		// Region path only where the result is provably identical and cheaper.
		bool regions = regionsOk && !forceFull && !P.merge && P.debugView == 0;
		float areaFrac = 0.f;
		if (regions && n > 0) {
			// Coverage is exactly 0 beyond the lens's signed-distance edge band: d >= aa, aa = max(0.5*uAA, 0.75*fwidth(d)), fwidth(d) <= 2 for a 1-Lipschitz field
			// => aa <= max(0.5*uAA, 1.5). Pad by that plus one pixel.
			const float pad = regionPad(P);
			float area = 0.f;
			for (int i = 0; i < n; i++) {
				const float cx = la[i*4+0], cy = la[i*4+1], hl = la[i*4+2], r = la[i*4+3];
				const float cs = lb[i*4+0], sn = lb[i*4+1];
				const float ex = hl + r + pad, ey = r + pad;       // half extents along the lens axis (cos,sin) and across it (-sin,cos)
				const glm::vec2 ax(cs * ex, sn * ex), ay(-sn * ey, cs * ey), c(cx, cy);
				rects.push_back(c - ax - ay); rects.push_back(c + ax - ay); rects.push_back(c + ax + ay); rects.push_back(c - ax + ay);
				area += 4.f * ex * ey;
			}
			areaFrac = area / (canvasW * canvasH);
			if (areaFrac > kMaxRegionAreaFraction) regions = false; // lenses cover most of the frame: one pass is cheaper
		}
		stats_.lenses = n;
		stats_.regionAreaFraction = areaFrac;

		GLboolean blend = glIsEnabled(GL_BLEND);
		glDisable(GL_BLEND);
		if (regions) {
			// ---- pass 1: base video, whole frame (cheap shader)
			baseShader.begin();
			baseShader.setUniformTexture("tex0", src, 0);
			baseShader.setUniform2f("uRes", canvasW, canvasH);
			baseShader.setUniform2f("uVidScale", vidSx, vidSy);
			ofDrawRectangle(0, 0, canvasW, canvasH);
			baseShader.end();
			stats_.path = Path::BaseOnly;
			if (n > 0) {
				// ---- pass 2: lens shader inside each lens rectangle only (vPos is the vertex coordinate, so pixel positions equal the full-frame pass)
				mesh.clear();
				mesh.setMode(OF_PRIMITIVE_TRIANGLES);
				for (size_t i = 0; i < rects.size(); i++) mesh.addVertex(glm::vec3(rects[i].x, rects[i].y, 0.f));
				for (int i = 0; i < n; i++) {
					const ofIndexType b = ofIndexType(i * 4);
					mesh.addIndex(b); mesh.addIndex(b + 1); mesh.addIndex(b + 2);
					mesh.addIndex(b); mesh.addIndex(b + 2); mesh.addIndex(b + 3);
				}
				setLensUniforms(src, la, lb, lc, n, P, canvasW, canvasH, vidSx, vidSy, phases);
				mesh.draw();
				shader.end();
				stats_.path = Path::Regions;
			}
		} else {
			setLensUniforms(src, la, lb, lc, n, P, canvasW, canvasH, vidSx, vidSy, phases);
			ofDrawRectangle(0, 0, canvasW, canvasH);
			shader.end();
			stats_.path = Path::FullFrame;
		}
		if (blend) glEnable(GL_BLEND);
	}

private:
	// Lens rectangles covering more than this share of the frame are not worth a second pass.
	static constexpr float kMaxRegionAreaFraction = 0.80f;

	static float regionPad(const OpticalLensParams& P) { return std::max(0.5f * P.edgeSoftness, 1.5f) + 1.0f; }

	void setLensUniforms(const ofTexture& src, const float* la, const float* lb, const float* lc, int n, const OpticalLensParams& P,
						 float canvasW, float canvasH, float vidSx, float vidSy, const std::array<float, 4>& phases) {
		shader.begin();
		shader.setUniformTexture("tex0", src, 0);
		shader.setUniform2f("uRes", canvasW, canvasH);
		shader.setUniform2f("uVidScale", vidSx, vidSy);
		shader.setUniform1i("uCount", n);
		const int up = std::max(n, 1); // upload only the packed slots; the shader never reads past uCount
		shader.setUniform4fv("uLA", la, up);
		shader.setUniform4fv("uLB", lb, up);
		shader.setUniform4fv("uLC", lc, up);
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
		// OC-004: functions of the animation phases only, evaluated once per draw instead of once per lens pixel (same constants as the shader used: 2.094 rad rim offsets).
		const double pz = phases[2], pw = phases[3], off = 2.094;
		shader.setUniform2f("uLight", (float)std::cos(pz), (float)std::sin(pz));
		shader.setUniform3f("uRimC", (float)std::cos(pz), (float)std::cos(pz - off), (float)std::cos(pz + off));
		shader.setUniform3f("uRimS", (float)std::sin(pz), (float)std::sin(pz - off), (float)std::sin(pz + off));
		glm::vec3 H(0.45 * std::cos(pw), 0.40 * std::sin(pw) - 0.30, 1.0);
		H = glm::normalize(H);
		shader.setUniform3f("uSpecH", H.x, H.y, H.z);
	}

	ofShader shader, baseShader;
	ofMesh mesh;
	std::vector<glm::vec2> rects;
	Stats stats_;
	bool ready = false, regionsOk = false, forceFull = false, cullOffscreen = false;
};

} // namespace optlens
