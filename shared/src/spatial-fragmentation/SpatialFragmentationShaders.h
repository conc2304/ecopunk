#pragma once
// Embedded GLSL for SpatialFragmentationRenderer. GLSL 1.20 (desktop GL 2.1), same text under GLES2 via the precision header
// (UNTESTED on Pi). sampler2D with ofDisableArbTex(), cover-fit UV exactly as OpticalLensRenderer. Noise: reuses phc::kNoise
// (hash21 / vnoise from PhosphorContoursShaders.h), the repo's existing GLSL noise chunk.
//
// Per fragment: cellId = floor(p / cellPx) (p = canvas px, origin top-left); the displacement vector is a pure function of
// (cellId, time, uniforms), so it is identical for every pixel of a cell. Displacement is in CELLS, converted to px, then to the
// cover-fit source UV. At zero strength the output is exactly texture2D(tex0, baseUV), the plain cover-fit video.
namespace spatfrag {

static const char* kHeader =
	"#version 120\n"
	"#ifdef GL_ES\n"
	"#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#else\nprecision mediump float;\n#endif\n"
	"#endif\n";

static const char* kVert = R"GLSL(
varying vec2 vPos;
void main() {
	vPos = gl_Vertex.xy;
	gl_Position = gl_ModelViewProjectionMatrix * gl_Vertex;
}
)GLSL";

static const char* kFrag = R"GLSL(
uniform sampler2D tex0;
varying vec2 vPos;
uniform vec2  uRes;       // canvas px
uniform vec2  uVidScale;  // cover-fit: uv = (p/uRes-0.5)*uVidScale+0.5
uniform float uCell;      // square cell edge, px
uniform vec2  uGrid;      // uRes / uCell (cells, fractional at the edges)
uniform float uTime;      // s
uniform vec2  uSeed;      // deterministic per-seed offsets
uniform int   uPattern;   // 0 unstructured, 1 coherent, 2 traveling wave, 3 cross waves, 4 radial, 5 row slip, 6 column slip, 7 spiral, 8 checker, 9 stepped
uniform int   uBoundary;  // 0 black, 1 clamp, 2 wrap, 3 mirror
uniform int   uTone;      // 0 colour, 1 mono, 2 mono by displacement, 3 negative by displacement
uniform float uStrength;  // cells
uniform float uFreq;      // spatial frequency per cell
uniform float uRate;      // temporal rate
uniform vec2  uDir;       // unit propagation direction (traveling wave)

const float TAU = 6.2831853;

// Smooth temporal value noise on a per-cell hash: continuous in t, so no frame-to-frame flicker.
float tnoise(vec2 key, float t) {
	float i = floor(t), f = fract(t);
	f = f * f * (3.0 - 2.0 * f);
	return mix(hash21(key + vec2(i, 0.0)), hash21(key + vec2(i + 1.0, 0.0)), f);
}

vec2 displacement(vec2 cell, float t) {
	vec2 cc = cell + 0.5;
	if (uPattern == 0) {
		vec2 k = cell * 0.731 + uSeed;
		return vec2(tnoise(k, t * uRate * 2.0), tnoise(k + vec2(17.3, 91.7), t * uRate * 2.0)) * 2.0 - 1.0;
	}
	if (uPattern == 1) {
		vec2 q = cc * uFreq + uSeed;
		vec2 dr = vec2(0.37, 0.23) * t * uRate * 2.0;
		float ax = 0.65 * vnoise(q + dr) + 0.35 * vnoise(q * 1.9 + 31.4 - dr.yx);
		float ay = 0.65 * vnoise(q + 57.2 - dr.yx) + 0.35 * vnoise(q * 1.9 + 8.9 + dr);
		return (vec2(ax, ay) - 0.5) * 3.0;
	}
	if (uPattern == 2) {
		return uDir * sin(TAU * (uFreq * dot(cc, uDir) - uRate * t));
	}
	if (uPattern == 3) {
		float a = TAU * (uFreq * cc.y - uRate * t);
		float b = TAU * (uFreq * 1.31 * cc.x - uRate * 0.77 * t) + uSeed.x;
		return vec2(sin(a + 1.2 * sin(b)), sin(b + 1.2 * sin(a)));
	}
	vec2 d = cc - uGrid * 0.5;
	float r = length(d);
	vec2 dir = r > 1e-4 ? d / r : vec2(0.0);
	if (uPattern == 4) return dir * sin(TAU * (uFreq * r - uRate * t));
	if (uPattern == 5) { // whole rows slip sideways together; neighbouring rows are correlated
		return vec2((vnoise(vec2(cell.y * uFreq * 2.5 + uSeed.x, t * uRate * 2.0)) * 2.0 - 1.0) * 1.7, 0.0);
	}
	if (uPattern == 6) { // whole columns slip vertically
		return vec2(0.0, (vnoise(vec2(cell.x * uFreq * 2.5 + uSeed.y, t * uRate * 2.0 + 41.0)) * 2.0 - 1.0) * 1.7);
	}
	if (uPattern == 7) { // swirl: tangential displacement, ripples outward in r
		vec2 tang = vec2(-dir.y, dir.x);
		return tang * sin(TAU * (uFreq * r - uRate * t));
	}
	if (uPattern == 8) { // checker: neighbours push in opposite directions, the push direction rotates slowly
		float par = mod(cell.x + cell.y, 2.0) * 2.0 - 1.0;
		float a = TAU * uRate * t * 0.5 + uSeed.x;
		return par * vec2(cos(a), sin(a)) * (0.6 + 0.4 * sin(TAU * uFreq * 0.5 * (cc.x + cc.y)));
	}
	// 9 stepped: coherent noise that holds, then snaps to a new field; offsets are quantised to half cells (aligned jumps)
	float ts = t * uRate * 1.5, ti = floor(ts);
	float snap = smoothstep(0.82, 1.0, fract(ts));
	vec2 q = cc * uFreq + uSeed;
	vec2 a0 = vec2(vnoise(q + ti * vec2(3.1, 1.7)), vnoise(q + 57.2 + ti * vec2(2.3, 4.1)));
	vec2 a1 = vec2(vnoise(q + (ti + 1.0) * vec2(3.1, 1.7)), vnoise(q + 57.2 + (ti + 1.0) * vec2(2.3, 4.1)));
	vec2 f = (mix(a0, a1, snap) - 0.5) * 3.0;
	return floor(f * 2.0 + 0.5) * 0.5;
}

void main() {
	vec2 baseUV = (vPos / uRes - 0.5) * uVidScale + 0.5;
	vec2 cell = floor(vPos / uCell);
	vec2 shiftPx = displacement(cell, uTime) * uStrength * uCell;     // same vector for every pixel in the cell
	vec2 uv = baseUV + shiftPx / uRes * uVidScale;                     // translation only: the crop is never scaled or warped
	float vis = 1.0;
	if (uBoundary == 0) {
		const float e = 1e-4;
		vis = (uv.x >= -e && uv.y >= -e && uv.x <= 1.0 + e && uv.y <= 1.0 + e) ? 1.0 : 0.0;
		uv = clamp(uv, 0.0, 1.0);
	} else if (uBoundary == 1) {
		uv = clamp(uv, 0.0, 1.0);
	} else if (uBoundary == 2) {
		uv = uv - floor(uv);
	} else {
		uv = 1.0 - abs(1.0 - mod(uv, 2.0));
	}
	vec3 col = texture2D(tex0, uv).rgb;
	if (uTone != 0) {
		// Tone follows the cell's displacement magnitude (smooth in time): mono = luma, negative = 1 - colour.
		float mag = smoothstep(0.12, 1.1, length(shiftPx / uCell));
		float l = dot(col, vec3(0.2126, 0.7152, 0.0722));
		if (uTone == 1) col = vec3(l);
		else if (uTone == 2) col = mix(col, vec3(l), mag);
		else col = mix(col, vec3(1.0) - col, mag);
	}
	gl_FragColor = vec4(col * vis, 1.0);
}
)GLSL";

} // namespace spatfrag
