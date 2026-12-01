#pragma once
// Embedded GLSL for OpticalLensRenderer. Target: GLSL 1.20 (desktop GL 2.1 compat,
// same convention as the other sketches), sampler2D with ofDisableArbTex().
// Desktop only has been run. GLES2/Pi: UNTESTED. Portability risks: loop over 4
// lenses with `break`, dynamic uniform-array indexing is avoided by copying inside
// the loop, fwidth() needs GL_OES_standard_derivatives on GLES2, ~24 ALU-heavy
// lines + up to 3 texture fetches per lensed pixel (1 fetch elsewhere).
namespace optlens {

static const char* kLensHeader =
	"#version 120\n"
	"#ifdef GL_ES\n"
	"#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#else\nprecision mediump float;\n#endif\n"
	"#endif\n";

// vPos = the quad's own vertex coordinates (canvas px, origin top-left, as drawn by ofDrawRectangle(0,0,W,H)).
// Using it instead of gl_FragCoord keeps the image upright whether the target is the window or a (y-flipped) ofFbo.
static const char* kLensVert = R"GLSL(
varying vec2 vPos;
void main() {
	vPos = gl_Vertex.xy;
	gl_Position = gl_ModelViewProjectionMatrix * gl_Vertex;
}
)GLSL";

// Lens pass (MAXL lenses; prepended #define). Merge mode (uMerge=1, or the MERGE_ONLY variant) fuses lenses as metaballs. Overlap policy: per pixel the lens with the STRONGEST
// antialiased coverage*presence wins (ties -> lower index); only the winner is
// shaded, so overlaps are deterministic and flicker-free (no blending of lenses).
// All lens math is in canvas pixels, origin top-left (p = fragCoord mapped via
// uRes/uFbRes, so retina framebuffers behave like the logical window).
static const char* kLensFrag = R"GLSL(
uniform sampler2D tex0;
varying vec2 vPos;
uniform vec2  uRes;       // logical canvas size (px)
uniform vec2  uVidScale;  // cover-fit: uv = (p/uRes-0.5)*uVidScale+0.5
uniform int   uCount;
uniform vec4  uLA[MAXL];     // cx, cy (px), halfLength (px), radius (px)
uniform vec4  uLB[MAXL];     // cos, sin, presence, magnification
uniform vec4  uLC[MAXL];     // per-lens refraction, smear, hue(0..1), phase  (shape is CPU-side; v1 shaders treat circle as capsule with halfLength 0)
uniform float uRefr, uMag, uDisp, uRimW, uRimI, uWob, uTint, uSmear, uSpec, uAA;
uniform float uScale;     // canvasHeight/720
uniform int   uDebug;
uniform int   uMerge;        // 1 = metaball smooth-union of all lenses
uniform float uMergeK, uMergeDepth;  // px
uniform vec4  uPh;        // continuous wrapped phases (x,y: wobble; z: light angle; w: specular drift)
uniform vec2  uLight;     // (cos, sin) of uPh.z                              [OC-004: hoisted out of the per-pixel path]
uniform vec3  uRimC, uRimS; // cos / sin of uPh.z, uPh.z-2.094, uPh.z+2.094  [OC-004]
uniform vec3  uSpecH;     // normalize(0.45cos(uPh.w), 0.40sin(uPh.w)-0.30, 1) [OC-004]

vec2 mirrorUV(vec2 u) { return 1.0 - abs(1.0 - mod(u, 2.0)); }

vec3 samp(vec2 srcPx) {
	vec2 uv = (srcPx / uRes - 0.5) * uVidScale + 0.5;
	return texture2D(tex0, mirrorUV(uv)).rgb;
}

// Saturation grade: content outside the glass is muted, content seen through it is boosted.
const float kOutsideSat = 0.5;  // -50% saturation outside the lenses
const float kInsideSat  = 1.1;  // +10% saturation inside the lenses
vec3 setSat(vec3 c, float s) { return mix(vec3(dot(c, vec3(0.2126, 0.7152, 0.0722))), c, s); }

void main() {
	vec2 p = vPos;
	vec2 baseUV = (p / uRes - 0.5) * uVidScale + 0.5;

	float bestCov = 0.0; int bestI = -1;
	vec4 bA = vec4(0.0), bB = vec4(0.0), bC = vec4(0.0);
	vec2 bQ = vec2(0.0), bV = vec2(0.0); float bD = 1e5;
	vec2 mDir = vec2(0.0); float mRho = 0.0;
#ifdef MERGE_ONLY
	// Dedicated Metaballs variant: the same exponential smooth-min in one loop, with unnormalised weights
	// (their common factor cancels in the blend). Used on tiles the merged shape can reach.
	const bool merged = true;
	{
		float sum = 0.0; vec2 cW = vec2(0.0), dirAcc = vec2(0.0); float magW = 0.0, refW = 0.0, hueW = 0.0, phW = 0.0;
		for (int i = 0; i < MAXL; i++) {
			if (i >= uCount) break;
			vec4 A = uLA[i]; vec4 B = uLB[i];
			if (B.z < 0.003) continue;
			vec2 dl = p - A.xy; float dist = length(dl);
			float w = exp(-(dist - A.w * B.z) / uMergeK);
			sum += w;
			cW += w * A.xy; dirAcc += w * (dist > 1e-3 ? dl / dist : vec2(0.0));
			magW += w * B.w; vec4 C = uLC[i]; refW += w * C.x; hueW += w * C.z; phW += w * C.w;
		}
		// The floor keeps the distance finite and continuous where every weight underflows (far outside).
		bD = -uMergeK * log(max(sum, 1e-30));
		float aa = max(0.5 * uAA, 0.75 * fwidth(bD));
		if (sum > 1e-30) bestCov = 1.0 - smoothstep(-aa, aa, bD);
		if (bestCov > 0.0) {
			float inv = 1.0 / sum;
			bestI = 0;
			cW *= inv;
			bA = vec4(cW, 0.0, uMergeDepth); bB = vec4(1.0, 0.0, 1.0, magW * inv);
			bC = vec4(refW * inv, 0.0, hueW * inv, phW * inv);
			bQ = p - cW; bV = bQ;
			mDir = dirAcc * inv; // NOT normalised: |dir|<1 and ->0 at the neck where opposing balls cancel (no cusp)
			mRho = 1.0 - clamp(-bD / uMergeDepth, 0.0, 1.0);
		}
	}
#else
	bool merged = (uMerge == 1);
	if (!merged) {
		for (int i = 0; i < MAXL; i++) {
			if (i >= uCount) break;
			vec4 A = uLA[i]; vec4 B = uLB[i];
			vec2 dl = p - A.xy;
			vec2 q = vec2(B.x * dl.x + B.y * dl.y, -B.y * dl.x + B.x * dl.y);   // local frame
			float cxl = clamp(q.x, -A.z, A.z);
			vec2 v = q - vec2(cxl, 0.0);                                         // from nearest centerline point
			float d = length(v) - A.w;                                           // signed distance (px)
			float aa = max(0.5 * uAA, 0.75 * fwidth(d));
			float cov = (1.0 - smoothstep(-aa, aa, d)) * B.z;
			if (cov > bestCov) { bestCov = cov; bestI = i; bA = A; bB = B; bC = uLC[i]; bQ = q; bV = v; bD = d; }
		}
	} else {
		// Metaballs: exponential smooth-min over all lenses (presence shrinks a lens), weights drive the blended attributes.
		float mn = 1e5;
		for (int i = 0; i < MAXL; i++) {
			if (i >= uCount) break;
			vec4 A = uLA[i]; vec4 B = uLB[i];
			if (B.z < 0.003) continue;
			float d = length(p - A.xy) - A.w * B.z;
			mn = min(mn, d);
		}
		float sum = 0.0, wsum = 0.0; vec2 cW = vec2(0.0), dirAcc = vec2(0.0); float magW = 0.0, refW = 0.0, hueW = 0.0, phW = 0.0;
		for (int i = 0; i < MAXL; i++) {
			if (i >= uCount) break;
			vec4 A = uLA[i]; vec4 B = uLB[i];
			if (B.z < 0.003) continue;
			vec2 dl = p - A.xy; float dist = length(dl);
			float d = dist - A.w * B.z;
			float w = exp(-(d - mn) / uMergeK);
			sum += w;
			cW += w * A.xy; dirAcc += w * (dist > 1e-3 ? dl / dist : vec2(0.0));
			magW += w * B.w; vec4 C = uLC[i]; refW += w * C.x; hueW += w * C.z; phW += w * C.w;
		}
		if (sum > 0.0) {
			float inv = 1.0 / sum;
			bD = mn - uMergeK * log(sum);
			float aa = max(0.5 * uAA, 0.75 * fwidth(bD));
			bestCov = 1.0 - smoothstep(-aa, aa, bD);
			if (bestCov > 0.0) {
				bestI = 0;
				cW *= inv;
				bA = vec4(cW, 0.0, uMergeDepth); bB = vec4(1.0, 0.0, 1.0, magW * inv);
				bC = vec4(refW * inv, 0.0, hueW * inv, phW * inv);
				bQ = p - cW; bV = bQ;
				mDir = dirAcc * inv; // NOT normalised: |dir|<1 and ->0 at the neck where opposing balls cancel (no cusp)
				mRho = 1.0 - clamp(-bD / uMergeDepth, 0.0, 1.0);
			}
		}
	}
#endif

	// The outside-the-glass colour is only needed where the lens does not fully cover the pixel (outside, on the AA edge, or in a debug view): one fetch fewer for interior pixels.
	vec3 base = vec3(0.0);
	if (bestI < 0 || bestCov < 1.0 || uDebug != 0) base = setSat(texture2D(tex0, baseUV).rgb, kOutsideSat);

	if (bestI < 0) {
		gl_FragColor = vec4(base, 1.0);
		if (uDebug == 1) gl_FragColor = vec4(base * 0.4, 1.0);
		return;
	}

	float hl = bA.z, r = bA.w, cs = bB.x, sn = bB.y;
	float dist = length(bV);
	float rho = merged ? mRho : clamp(dist / r, 0.0, 1.0);
	vec2 dir = merged ? mDir : (dist > 1e-3 ? bV / dist : vec2(0.0));
	float capsule = smoothstep(0.0, 0.10 * uRes.y, hl);
	vec2 qn = bQ / uRes.y * 720.0;  // resolution independent noise coordinates
	float ph = bC.w;

	// softened sphere slope (finite at the rim: max 5), spherical normal
	float slope = rho / sqrt(1.0 - 0.96 * rho * rho);
	float nz = sqrt(max(1.0 - 0.96 * rho * rho, 0.04));
	vec3 n3 = normalize(vec3(dir * rho, nz));

	// local source point: magnification (isotropic about the nearest centerline point across, softer along)
	float m = 1.0 + (bB.w - 1.0) * uMag;
	float xm = mix(m, 1.0 + (m - 1.0) * 0.5, capsule);
	vec2 src = vec2(bQ.x / xm, bV.y / m);
	// refraction (sampling from further out toward the rim; capped by softened slope)
	// small lenses get a stronger push (relative to their size) so tiny bubbles still visibly distort
	float small = clamp(90.0 * uScale / max(r, 1.0), 1.0, 2.2);
	src += dir * slope * uRefr * bC.x * 16.0 * uScale * small;
	// liquid wobble: very low frequency, phases enter with coefficient 1 only (seamless wrap)
	vec2 wob = vec2(sin(qn.y * 0.011 + uPh.x + ph) + sin(qn.x * 0.007 - uPh.y + ph * 1.7),
	                cos(qn.x * 0.009 + uPh.y + ph * 0.6) + cos(qn.y * 0.013 - uPh.x + ph));
	src += wob * uWob * 5.0 * uScale * (0.35 + 0.65 * rho);
	// capsule horizontal smear: collapse columns toward a slowly drifting anchor
	float endFade = 1.0 - smoothstep(hl * 0.7, hl + r * 0.7, abs(bQ.x));
	float sm = clamp(bC.y * uSmear * capsule * pow(max(1.0 - rho * rho, 0.0), 0.7) * endFade, 0.0, 1.0);
	float anchor = sin(uPh.x + ph) * hl * 0.25 + bQ.x * 0.05;
	src.x = mix(src.x, anchor, sm * 0.92) + bV.y * 0.35 * sm;

	// back to canvas px
	vec2 srcW = bA.xy + vec2(cs * src.x - sn * src.y, sn * src.x + cs * src.y);
	vec2 dirW = vec2(cs * dir.x - sn * dir.y, sn * dir.x + cs * dir.y);

	// chromatic dispersion: rim-weighted, only inside the lens
	float amt = uDisp * (0.2 + 1.3 * rho * rho) * 8.0 * uScale;
	vec3 col = vec3(samp(srcW + dirW * amt).r, samp(srcW).g, samp(srcW - dirW * amt).b);
	col = setSat(col, kInsideSat);

	// hue palette: cyan / magenta / amber
	vec3 cC = vec3(0.35, 0.90, 1.00), cM = vec3(1.00, 0.45, 0.88), cA = vec3(1.00, 0.76, 0.40);
	float h3 = fract(bC.z) * 3.0;
	vec3 hueCol = h3 < 1.0 ? mix(cC, cM, h3) : (h3 < 2.0 ? mix(cM, cA, h3 - 1.0) : mix(cA, cC, h3 - 2.0));
	// glass body tint
	col = mix(col, col * mix(vec3(1.0), hueCol, 0.85), uTint * 0.8) + hueCol * uTint * 0.05 * rho * rho;

	// rim: separate signal from the inclusion mask
	float inner = max(-bD, 0.0);
	float rw = max(uRimW * uScale, 0.5);
	float rimMask = pow(1.0 - smoothstep(0.0, rw, inner), 1.6);
	// cos(ang + phi) = cos(ang)cos(phi) - sin(ang)sin(phi), with (cos ang, sin ang) = dirW / |dirW| (atan(0,0) is taken as angle 0, as before): no atan, no per-pixel cos.
	float dl2 = dot(dirW, dirW);
	vec2 uDir = dl2 > 1e-12 ? dirW * inversesqrt(dl2) : vec2(1.0, 0.0);
	vec3 wRim = 0.5 + 0.5 * (uDir.x * uRimC - uDir.y * uRimS);
	vec3 rimCol = (wRim.x * cC + wRim.y * cM + wRim.z * cA) / (wRim.x + wRim.y + wRim.z);
	float facing = 0.5 + 0.5 * dot(dirW, uLight);
	col *= 1.0 - 0.14 * rimMask * uRimI;
	col += rimCol * rimMask * (0.30 + 0.70 * facing) * uRimI * 0.55;
	// weak fresnel (grazing) + thin outer thickness line
	col += vec3(0.80, 0.90, 1.00) * (rho * rho * rho) * 0.10 * uRimI;
	col *= 1.0 - 0.16 * (1.0 - smoothstep(0.0, 2.0 * uScale, inner)) * min(uRimI, 1.0);

	// soft moving specular blob (no solid ring)
	float sx = max(dot(n3, uSpecH), 0.0);
	float sx2 = sx * sx, sx4 = sx2 * sx2, sx8 = sx4 * sx4, sx16 = sx8 * sx8;
	float spec = (sx16 * sx16 * sx8) * uSpec;   // sx^40

	col += vec3(1.0, 0.97, 0.92) * spec * 0.55;

	vec3 outC = mix(base, col, bestCov);
	if (uDebug == 1) outC = vec3(bestCov, clamp(inner / r, 0.0, 1.0), 0.5 + 0.5 * sin(bD * 0.2));
	else if (uDebug == 2) outC = n3 * 0.5 + 0.5;
	else if (uDebug == 3) outC = mix(base * 0.3, vec3(float(bestI == 0), float(bestI == 1), float(bestI >= 2) * (bestI == 2 ? 1.0 : 0.5)), bestCov);
	gl_FragColor = vec4(outC, 1.0);
}
)GLSL";

// Base pass: the video, cover-fitted and desaturated, exactly what the lens shader outputs where no lens covers the pixel (same coordinate math, same grade).
// Used for the full frame when lenses are drawn only inside their own bounds.
static const char* kBaseFrag = R"GLSL(
uniform sampler2D tex0;
varying vec2 vPos;
uniform vec2 uRes;
uniform vec2 uVidScale;
const float kOutsideSat = 0.5;
vec3 setSat(vec3 c, float s) { return mix(vec3(dot(c, vec3(0.2126, 0.7152, 0.0722))), c, s); }
void main() {
	vec2 baseUV = (vPos / uRes - 0.5) * uVidScale + 0.5;
	gl_FragColor = vec4(setSat(texture2D(tex0, baseUV).rgb, kOutsideSat), 1.0);
}
)GLSL";

} // namespace optlens
