#pragma once
// OpticalLensRenderer - draws a source texture with up to kMaxLenses refractive glass regions. Owns only its
// shaders and a small scratch mesh. No playlist/video selection, no HUD, no FBOs, no readbacks. GL state touched by
// draw(): shader bind + geometry; blending is disabled for the pass and restored.
//
// Rendering structure (production default; numerically close to, NOT bit-identical with, the original single full-frame pass):
//   1. BASE pass  - one cheap full-frame draw of the graded video (kBaseFrag). This is exactly what the lens shader outputs where no lens covers a pixel.
//   2. LENS pass  - the expensive lens shader (kLensFrag) runs ONLY inside each visible lens's oriented bounding rectangle, padded past the antialiasing edge.
//                   Outside the lens's signed-distance edge band the lens contributes exactly 0 coverage, so those pixels already hold the base colour.
//                   Each rectangle is drawn with ONLY the lenses whose rectangles intersect it (in their original order): no other lens can cover a pixel
//                   there, so the result is unchanged while the per-pixel loop shrinks from every lens to usually one.
//   Merge (metaball) mode: after the base pass, a dedicated shader runs only on the screen tiles the merged shape can reach (CPU test of the same
//   smooth-min field at each tile centre; the field changes at most 1 px per px, so a skipped tile has zero coverage everywhere).
//   The old behaviour (one full-frame lens-shader pass) remains for: debug views, the forced override, a merge frame the dedicated shader cannot
//   take, and frames where the estimated lens-pass work is not clearly below one full-frame pass (heavy overlap). No visible lens is base only.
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
	enum class Path { None, FullFrame, BaseOnly, Regions, MergeTiles };
	// regionAreaFraction: on-screen rectangle area / canvas (overlaps counted twice). workRatio: estimated lens-pass work / full-frame work.
	// maxLensesPerRegion: longest per-pixel loop in the lens pass.
	struct Stats { Path path = Path::None; int lenses = 0; float regionAreaFraction = 0.f; float workRatio = 0.f; int maxLensesPerRegion = 0; };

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
		mergeShader.unload();
		mergeOk = baseOk
			&& mergeShader.setupShaderFromSource(GL_VERTEX_SHADER, std::string(kLensHeader) + kLensVert)
			&& mergeShader.setupShaderFromSource(GL_FRAGMENT_SHADER, std::string(kLensHeader) + "#define MERGE_ONLY\n#define MAXL "
				+ std::to_string(kMaxMergeLenses) + "\n" + kLensFrag)
			&& mergeShader.linkProgram();
		if (!mergeOk) ofLogWarning("optlens") << "metaball shader unavailable: merge mode uses the full-frame pass";
		ready = ok;
		return ok;
	}
	void exit() { shader.unload(); baseShader.unload(); mergeShader.unload(); ready = false; regionsOk = false; mergeOk = false; }
	bool isReady() const { return ready; }
	const Stats& lastStats() const { return stats_; }
	// Legacy comparison/diagnostic override (default false = region rendering): force the original single full-frame pass (runtime: EXPERIENCE_RUNTIME_OPTICAL_FULLFRAME=1;
	// standalone sketch: OL_FULLFRAME set). Region rendering is the production default; this exists for A/B comparison and rollback.
	void setForceFullFrame(bool on) { forceFull = on; }
	// Optimization (default false here, enabled by OpticalLensScene): do not submit a lens whose padded rectangle lies wholly outside
	// the canvas. Such a lens covers no pixel, but dropping it shortens the shader's per-pixel loop. Not applied in merge or debug
	// views, where every lens can influence on-screen pixels.
	void setCullOffscreen(bool on) { cullOffscreen = on; }

	// Comparison override (default true): false draws every rectangle with every submitted lens, as before the per-rectangle lists.
	void setLocalLensLists(bool on) { localLists = on; }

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

		// Region path only where the result is the same and estimated to be cheaper.
		bool regions = regionsOk && !forceFull && !P.merge && P.debugView == 0;
		float areaFrac = 0.f, workRatio = 0.f;
		int maxNear = 0;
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
			}
			// Which lenses can touch each rectangle, how much of it is on screen, and the work that implies.
			float work = 0.f;
			for (int i = 0; i < n; i++) {
				int k = 0;
				for (int j = 0; j < n; j++) {
					if (!localLists || i == j || rectsOverlap(&rects[size_t(i) * 4], &rects[size_t(j) * 4])) nearby[i][k++] = j;
				}
				nearCount[i] = k;
				onScreen[i] = clippedArea(&rects[size_t(i) * 4], canvasW, canvasH);
				if (onScreen[i] <= 0.f) continue;
				area += onScreen[i];
				work += onScreen[i] * (kFixedPixelCost + float(k));
				maxNear = std::max(maxNear, k);
			}
			areaFrac = area / (canvasW * canvasH);
			workRatio = work / (canvasW * canvasH * (kFixedPixelCost + float(n)));
			if (workRatio > kMaxRegionWorkRatio) regions = false; // heavy overlap: one pass is cheaper
		}
		stats_.lenses = n;
		stats_.regionAreaFraction = areaFrac;
		stats_.workRatio = workRatio;
		stats_.maxLensesPerRegion = regions ? maxNear : n;

		const bool tiles = mergeOk && !forceFull && P.merge && P.debugView == 0 && n <= kMaxMergeLenses;
		if (tiles) {
			areaFrac = buildMergeTiles(la, lb, n, P, canvasW, canvasH);
			stats_.regionAreaFraction = areaFrac;
		}

		GLboolean blend = glIsEnabled(GL_BLEND);
		glDisable(GL_BLEND);
		if (tiles) {
			drawBase(src, canvasW, canvasH, vidSx, vidSy);
			stats_.path = Path::BaseOnly;
			if (mesh.getNumVertices() > 0) {
				beginLensShader(mergeShader, src, P, canvasW, canvasH, vidSx, vidSy, phases);
				setLensArrays(mergeShader, la, lb, lc, n);
				mesh.draw();
				mergeShader.end();
				stats_.path = Path::MergeTiles;
			}
		} else if (regions) {
			// ---- pass 1: base video, whole frame (cheap shader)
			drawBase(src, canvasW, canvasH, vidSx, vidSy);
			stats_.path = Path::BaseOnly;
			if (n > 0) {
				// ---- pass 2: lens shader inside each lens rectangle only (vPos is the vertex coordinate, so pixel positions equal the full-frame pass),
				// one draw per rectangle with the lenses that can reach it. Pixels shared by two rectangles are computed twice with the same result.
				beginLensShader(shader, src, P, canvasW, canvasH, vidSx, vidSy, phases);
				float na[kMaxLenses * 4], nb[kMaxLenses * 4], nc[kMaxLenses * 4];
				for (int i = 0; i < n; i++) {
					if (onScreen[i] <= 0.f) continue;
					for (int k = 0; k < nearCount[i]; k++) {
						const int j = nearby[i][k];
						std::copy(la + j * 4, la + j * 4 + 4, na + k * 4);
						std::copy(lb + j * 4, lb + j * 4 + 4, nb + k * 4);
						std::copy(lc + j * 4, lc + j * 4 + 4, nc + k * 4);
					}
					setLensArrays(shader, na, nb, nc, nearCount[i]);
					mesh.clear();
					mesh.setMode(OF_PRIMITIVE_TRIANGLE_FAN);
					for (int v = 0; v < 4; v++) mesh.addVertex(glm::vec3(rects[size_t(i) * 4 + v], 0.f));
					mesh.draw();
				}
				shader.end();
				stats_.path = Path::Regions;
			}
		} else {
			beginLensShader(shader, src, P, canvasW, canvasH, vidSx, vidSy, phases);
			setLensArrays(shader, la, lb, lc, n);
			ofDrawRectangle(0, 0, canvasW, canvasH);
			shader.end();
			stats_.path = Path::FullFrame;
		}
		if (blend) glEnable(GL_BLEND);
	}

private:
	// Path choice. A pixel costs about kFixedPixelCost + (lenses looped over), in units of one lens test; the lens pass is used
	// while its estimate stays below this share of a full-frame pass. Rough values (fitted loosely to ROCK Pi 4B frame times).
	static constexpr float kFixedPixelCost = 2.0f;
	static constexpr float kMaxRegionWorkRatio = 0.80f;
	static constexpr int kMaxMergeLenses = 8;   // Metaballs uses 7
	static constexpr float kMergeTile = 16.f;   // px

	void drawBase(const ofTexture& src, float canvasW, float canvasH, float vidSx, float vidSy) {
		baseShader.begin();
		baseShader.setUniformTexture("tex0", src, 0);
		baseShader.setUniform2f("uRes", canvasW, canvasH);
		baseShader.setUniform2f("uVidScale", vidSx, vidSy);
		ofDrawRectangle(0, 0, canvasW, canvasH);
		baseShader.end();
	}

	// Fills `mesh` with the tiles the merged shape can reach (one quad per horizontal run) and returns their share
	// of the canvas. Same field as the shader. It is 1-Lipschitz, so if its value at a tile centre exceeds the half
	// diagonal plus the antialiasing pad, every pixel of that tile has zero coverage.
	float buildMergeTiles(const float* la, const float* lb, int n, const OpticalLensParams& P, float canvasW, float canvasH) {
		mesh.clear();
		mesh.setMode(OF_PRIMITIVE_TRIANGLES);
		const float k = std::max(P.mergeBlend, 0.002f) * canvasH;
		const float reach = kMergeTile * 0.70711f + regionPad(P);
		float area = 0.f;
		for (float y0 = 0.f; y0 < canvasH; y0 += kMergeTile) {
			const float y1 = std::min(y0 + kMergeTile, canvasH), cy = y0 + kMergeTile * 0.5f;
			float runStart = -1.f;
			for (float x0 = 0.f; x0 < canvasW + kMergeTile; x0 += kMergeTile) {
				bool hit = false;
				if (x0 < canvasW) {
					const float cx = x0 + kMergeTile * 0.5f;
					float d[kMaxMergeLenses], nearest = 1e30f;
					int used = 0;
					for (int i = 0; i < n; i++) {
						if (lb[i*4+2] < 0.003f) continue;
						d[used] = std::hypot(cx - la[i*4+0], cy - la[i*4+1]) - la[i*4+3] * lb[i*4+2];
						nearest = std::min(nearest, d[used]);
						++used;
					}
					if (used > 0) {
						float sum = 0.f;
						for (int i = 0; i < used; i++) sum += std::exp(-(d[i] - nearest) / k);
						hit = nearest - k * std::log(sum) <= reach;
					}
				}
				if (runStart >= 0.f && !hit) { // the run ends at the first unreached tile, or past the right edge
					const float x1 = std::min(x0, canvasW);
					const glm::vec3 a(runStart, y0, 0.f), b(x1, y0, 0.f), c(x1, y1, 0.f), e(runStart, y1, 0.f);
					mesh.addVertex(a); mesh.addVertex(b); mesh.addVertex(c);
					mesh.addVertex(a); mesh.addVertex(c); mesh.addVertex(e);
					area += (x1 - runStart) * (y1 - y0);
					runStart = -1.f;
				}
				if (hit && runStart < 0.f) runStart = x0;
			}
		}
		return area / (canvasW * canvasH);
	}

	// Separating-axis test for two rectangles given as 4 corners in order.
	static bool rectsOverlap(const glm::vec2* a, const glm::vec2* b) {
		const glm::vec2 axes[4] = {a[1] - a[0], a[3] - a[0], b[1] - b[0], b[3] - b[0]};
		for (const glm::vec2& axis : axes) {
			float aMin = 1e30f, aMax = -1e30f, bMin = 1e30f, bMax = -1e30f;
			for (int v = 0; v < 4; v++) {
				const float pa = glm::dot(a[v], axis), pb = glm::dot(b[v], axis);
				aMin = std::min(aMin, pa); aMax = std::max(aMax, pa);
				bMin = std::min(bMin, pb); bMax = std::max(bMax, pb);
			}
			if (aMax < bMin || bMax < aMin) return false;
		}
		return true;
	}

	// Area of a rectangle (4 corners in order) that lies on the canvas: Sutherland-Hodgman clip, then the shoelace formula.
	static float clippedArea(const glm::vec2* rect, float w, float h) {
		glm::vec2 poly[12], next[12];
		int count = 4;
		for (int v = 0; v < 4; v++) poly[v] = rect[v];
		for (int edge = 0; edge < 4 && count > 0; edge++) {
			auto inside = [&](const glm::vec2& p) { return edge == 0 ? p.x : edge == 1 ? w - p.x : edge == 2 ? p.y : h - p.y; };
			int out = 0;
			for (int v = 0; v < count; v++) {
				const glm::vec2 p = poly[v], q = poly[(v + 1) % count];
				const float dp = inside(p), dq = inside(q);
				if (dp >= 0.f) next[out++] = p;
				if ((dp >= 0.f) != (dq >= 0.f)) next[out++] = p + (q - p) * (dp / (dp - dq));
			}
			count = out;
			for (int v = 0; v < count; v++) poly[v] = next[v];
		}
		float twice = 0.f;
		for (int v = 0; v < count; v++) {
			const glm::vec2 p = poly[v], q = poly[(v + 1) % count];
			twice += p.x * q.y - q.x * p.y;
		}
		return std::fabs(twice) * 0.5f;
	}

	static float regionPad(const OpticalLensParams& P) { return std::max(0.5f * P.edgeSoftness, 1.5f) + 1.0f; }

	void setLensArrays(ofShader& shader, const float* la, const float* lb, const float* lc, int n) {
		shader.setUniform1i("uCount", n);
		const int up = std::max(n, 1); // upload only the packed slots; the shader never reads past uCount
		shader.setUniform4fv("uLA", la, up);
		shader.setUniform4fv("uLB", lb, up);
		shader.setUniform4fv("uLC", lc, up);
	}

	// Binds the lens shader and sets everything that does not depend on which lenses are being drawn.
	void beginLensShader(ofShader& shader, const ofTexture& src, const OpticalLensParams& P, float canvasW, float canvasH, float vidSx, float vidSy,
						 const std::array<float, 4>& phases) {
		shader.begin();
		shader.setUniformTexture("tex0", src, 0);
		shader.setUniform2f("uRes", canvasW, canvasH);
		shader.setUniform2f("uVidScale", vidSx, vidSy);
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

	ofShader shader, baseShader, mergeShader;
	ofMesh mesh;
	std::vector<glm::vec2> rects;
	int nearby[kMaxLenses][kMaxLenses] = {};
	int nearCount[kMaxLenses] = {};
	float onScreen[kMaxLenses] = {};
	Stats stats_;
	bool ready = false, regionsOk = false, mergeOk = false, forceFull = false, cullOffscreen = false, localLists = true;
};

} // namespace optlens
