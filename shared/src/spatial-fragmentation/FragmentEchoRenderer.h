#pragma once
// FragmentEchoRenderer - draws the base image and every fragment region as ONE batched triangle mesh with one shader and one
// draw call. All regions sample the same live video texture (cover-fit UVs computed on the CPU from the normalised-frame source
// rects); per-region attributes ride in the vertex colour: r = opacity, g = inversion strength. No FBOs, no per-fragment
// textures, no readback. Mesh storage is reused frame to frame. GLSL 1.20 (desktop GL 2.1); GLES2/Pi UNTESTED.
#include "FragmentEcho.h"
#include "ofMain.h"

#include <vector>

namespace fragecho {

static const char* kEchoHeader =
	"#version 120\n"
	"#ifdef GL_ES\n"
	"#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#else\nprecision mediump float;\n#endif\n"
	"#endif\n";
static const char* kEchoVert = R"GLSL(
varying vec2 vUV;
varying vec3 vAttr;
void main() {
	vUV = gl_MultiTexCoord0.xy;
	vAttr = gl_Color.rgb;
	gl_Position = gl_ModelViewProjectionMatrix * gl_Vertex;
}
)GLSL";
// Selective regional inversion: mix(c, 1-c, inversionStrength). Alpha = region opacity (source alpha contract: video is opaque).
static const char* kEchoFrag = R"GLSL(
uniform sampler2D tex0;
uniform float uMonoContrast;
varying vec2 vUV;
varying vec3 vAttr;   // x = opacity, y = inversion (interpolated across the region), z = mono mix
void main() {
	vec3 c = texture2D(tex0, vUV).rgb;
	if (vAttr.z > 0.0) {
		float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
		l = mix(l, smoothstep(0.3, 0.5, l), uMonoContrast);   // 0 = plain luma, 1 = hard black/white
		c = mix(c, vec3(l), vAttr.z);
	}
	c = mix(c, vec3(1.0) - c, clamp(vAttr.y, 0.0, 1.0));
	gl_FragColor = vec4(c, vAttr.x);
}
)GLSL";

class FragmentEchoRenderer {
public:
	bool setup() {
		shader_.unload();
		const std::string h = kEchoHeader;
		ready_ = shader_.setupShaderFromSource(GL_VERTEX_SHADER, h + kEchoVert) && shader_.setupShaderFromSource(GL_FRAGMENT_SHADER, h + kEchoFrag) && shader_.linkProgram();
		if (!ready_) ofLogError("fragecho") << "shader failed to compile/link";
		mesh_.setMode(OF_PRIMITIVE_TRIANGLES);
		return ready_;
	}
	void exit() { shader_.unload(); ready_ = false; }
	bool isReady() const { return ready_; }
	int lastTriangles() const { return triangles_; }

	// A texture regions sample from. video: the live video texture, cover-fit UVs. frame: a canvas-space texture the scene rendered
	// (an FBO, e.g. the video after a shared effect): UV = normalised frame position, not flipped: the scene FBO is rendered with the oF top-left origin, so t=0 is the top row (measured: flipping it showed the content upside down).
	struct Source { const ofTexture* tex = nullptr; bool frame = false; };

	// Base regions (layer 0) sample `base`, clones (layers 1, 2) sample `clones` - normally the same live texture; the FX modes pass the
	// effected frame for one of them. Two batched draws at most, never one per region.
	void draw(const Source& base, const Source& clones, const std::vector<RenderRegion>& regions, float W, float H, float monoContrast = 0.3f) {
		if (!ready_ || !base.tex || !clones.tex || !base.tex->isAllocated() || !clones.tex->isAllocated()) return;
		ofSetColor(0); ofDrawRectangle(0, 0, W, H); ofSetColor(255); // black behind: base opacity < 1 fades toward black, never toward stale content
		ofEnableAlphaBlending();
		shader_.begin();
		shader_.setUniform1f("uMonoContrast", monoContrast);
		triangles_ = 0;
		const bool same = base.tex == clones.tex && base.frame == clones.frame;
		if (same) { fill(base, regions, 0, 2, W, H); drawMesh(base); }
		else {
			fill(base, regions, 0, 0, W, H); drawMesh(base);
			fill(clones, regions, 1, 2, W, H); drawMesh(clones);
		}
		shader_.end();
		ofDisableAlphaBlending();
	}
	// Plain video path (modes without shared effects).
	void draw(const ofTexture& src, const std::vector<RenderRegion>& regions, float W, float H, float monoContrast = 0.3f) {
		const Source s{&src, false};
		draw(s, s, regions, W, H, monoContrast);
	}

private:
	void fill(const Source& src, const std::vector<RenderRegion>& regions, int layerLo, int layerHi, float W, float H) {
		mesh_.clear();
		float vsx = 1.f, vsy = 1.f;
		if (!src.frame) {
			const float s = std::max(W / src.tex->getWidth(), H / src.tex->getHeight()); // cover-fit, as every other scene
			vsx = W / (s * src.tex->getWidth()); vsy = H / (s * src.tex->getHeight());
		}
		auto uv = [&](float x, float y) { return src.frame ? glm::vec2(x, y) : glm::vec2((x - 0.5f) * vsx + 0.5f, (y - 0.5f) * vsy + 0.5f); };
		for (const RenderRegion& r : regions) {
			if (r.layer < layerLo || r.layer > layerHi) continue;
			const float x0 = r.dst.x * W, y0 = r.dst.y * H, x1 = (r.dst.x + r.dst.w) * W, y1 = (r.dst.y + r.dst.h) * H;
			const glm::vec2 a = uv(r.src.x, r.src.y), b = uv(r.src.x + r.src.w, r.src.y), c = uv(r.src.x + r.src.w, r.src.y + r.src.h), d = uv(r.src.x, r.src.y + r.src.h);
			const glm::vec3 p0(x0, y0, 0), p1(x1, y0, 0), p2(x1, y1, 0), p3(x0, y1, 0);
			const glm::vec3 pv[6] = {p0, p1, p2, p0, p2, p3};
			const glm::vec2 tv[6] = {a, b, c, a, c, d};
			static const int corner[6] = {0, 1, 2, 0, 2, 3}; // vertex -> region corner (tl, tr, br, bl) for the per-corner inversion
			for (int i = 0; i < 6; ++i) { mesh_.addVertex(pv[i]); mesh_.addTexCoord(tv[i]); mesh_.addColor(ofFloatColor(r.opacity, r.inv[corner[i]], r.mono, 1.f)); }
			triangles_ += 2;
		}
	}
	void drawMesh(const Source& src) {
		if (mesh_.getNumVertices() == 0) return;
		shader_.setUniformTexture("tex0", *src.tex, 0);
		mesh_.draw();
	}

	ofShader shader_;
	ofMesh mesh_;
	int triangles_ = 0;
	bool ready_ = false;
};

} // namespace fragecho
