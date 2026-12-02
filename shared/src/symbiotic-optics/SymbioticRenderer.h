#pragma once
// SymbioticRenderer - draws one symbio::Frame into the current target: the frame's whole triangle list in ONE
// draw call, one video sample per fragment. Owns one shader and one scratch mesh. No FBOs, no readback, no
// frame history, no video selection, no HUD. Blend state is set for the pass and restored.
//
// Target GLSL 1.20 (desktop GL 2.1), sampler2D with ofDisableArbTex() - the project's convention. GLES2: UNTESTED.
#include "ofMain.h"
#include "SymbioticFrame.h"

namespace symbio {

class Renderer {
public:
	struct Stats {
		int passes = 0, drawCalls = 0, vertices = 0, regions = 0;
		float overdraw = 0.f; // submitted triangle area / canvas area
		float buildMicros = 0.f, submitMicros = 0.f; // CPU only
	};

	bool setup() {
		shader_.unload();
		static const char* header = "#version 120\n#ifdef GL_ES\nprecision mediump float;\n#endif\n";
		static const char* vert = R"GLSL(
varying vec2 vSource;
varying vec4 vColour;
varying vec2 vStyle;
void main() {
	vSource = gl_MultiTexCoord0.xy;
	vColour = gl_Color;
	vStyle = gl_Normal.xy;
	gl_Position = gl_ModelViewProjectionMatrix * gl_Vertex;
}
)GLSL";
		static const char* frag = R"GLSL(
uniform sampler2D tex0;
uniform vec2 uCover; // canvas-normalised -> texture, cover fit
varying vec2 vSource;
varying vec4 vColour;
varying vec2 vStyle; // solid, brightness
void main() {
	// Fold into the canvas (mirrored repeat), then cover-fit: never samples outside the video.
	vec2 n = 1.0 - abs(1.0 - mod(vSource, 2.0));
	vec3 c = texture2D(tex0, (n - 0.5) * uCover + 0.5).rgb;
	gl_FragColor = vec4(mix(c * vStyle.y, vColour.rgb, vStyle.x), vColour.a);
}
)GLSL";
		ready_ = shader_.setupShaderFromSource(GL_VERTEX_SHADER, std::string(header) + vert)
			&& shader_.setupShaderFromSource(GL_FRAGMENT_SHADER, std::string(header) + frag)
			&& shader_.linkProgram();
		if (!ready_) ofLogError("symbiotic-optics") << "optical shader failed to compile/link";
		mesh_.setMode(OF_PRIMITIVE_TRIANGLES);
		mesh_.setUsage(GL_STREAM_DRAW);
		mesh_.getVertices().reserve(Frame::kMaxVertices);
		mesh_.getTexCoords().reserve(Frame::kMaxVertices);
		mesh_.getColors().reserve(Frame::kMaxVertices);
		mesh_.getNormals().reserve(Frame::kMaxVertices);
		return ready_;
	}

	void exit() {
		shader_.unload();
		mesh_.clear();
		ready_ = false;
	}
	bool isReady() const { return ready_; }
	const Stats& lastStats() const { return stats_; }

	void draw(const ofTexture& video, const Frame& frame, float canvasW, float canvasH) {
		stats_ = Stats{};
		const auto& v = frame.vertices();
		if (!ready_ || !video.isAllocated() || video.getWidth() <= 0 || video.getHeight() <= 0 || v.empty()) return;
		const uint64_t start = ofGetElapsedTimeMicros();
		auto& pos = mesh_.getVertices();
		auto& uv = mesh_.getTexCoords();
		auto& col = mesh_.getColors();
		auto& style = mesh_.getNormals();
		pos.resize(v.size());
		uv.resize(v.size());
		col.resize(v.size());
		style.resize(v.size());
		for (size_t i = 0; i < v.size(); ++i) {
			const Vertex& p = v[i];
			pos[i] = {p.x * canvasH, p.y * canvasH, 0.f}; // canvas width = kAspect x height
			uv[i] = {p.sx / kAspect, p.sy};               // canvas-normalised source
			col[i] = ofFloatColor(p.r, p.g, p.b, p.a);
			style[i] = {p.solid, p.brightness, 0.f};
		}
		const uint64_t built = ofGetElapsedTimeMicros();
		const float vw = video.getWidth(), vh = video.getHeight();
		const float cover = std::max(canvasW / vw, canvasH / vh);

		// "over" blending that keeps an opaque target opaque (colour and alpha blended separately).
		GLboolean depth = glIsEnabled(GL_DEPTH_TEST), cull = glIsEnabled(GL_CULL_FACE);
		glDisable(GL_DEPTH_TEST);
		glDisable(GL_CULL_FACE);
		ofPushStyle();
		ofEnableAlphaBlending();
		glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
		shader_.begin();
		shader_.setUniformTexture("tex0", video, 0);
		shader_.setUniform2f("uCover", canvasW / (cover * vw), canvasH / (cover * vh));
		mesh_.draw();
		shader_.end();
		ofPopStyle();
		if (depth) glEnable(GL_DEPTH_TEST);
		if (cull) glEnable(GL_CULL_FACE);

		stats_.passes = 1;
		stats_.drawCalls = 1;
		stats_.vertices = int(v.size());
		stats_.regions = frame.regions();
		stats_.overdraw = frame.overdraw();
		stats_.buildMicros = float(built - start);
		stats_.submitMicros = float(ofGetElapsedTimeMicros() - built);
	}

private:
	ofShader shader_;
	ofVboMesh mesh_;
	Stats stats_;
	bool ready_ = false;
};

} // namespace symbio
