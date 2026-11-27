// CRT LEAN render profile -- OF-free tests: compatibility predicates, profile-filtered Selection (Reference lists must be
// unchanged), bounded aspect-aware signal sizing, cover-fit mapping, and the CPU mirror of the shaders' hash/uniform terms.
#include "CrtRegistries.h"
#include "CrtLeanGeometry.h"

#include <cmath>
#include <iostream>
#include <string>

namespace {
int g_total = 0, g_failures = 0;
void check(bool cond, const std::string& what) { g_total++; if (!cond) { g_failures++; std::cerr << "FAIL: " << what << "\n"; } }
bool near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }
}

int main() {
	using namespace crt;
	// ---- selection is the full model: every look stays available
	{
		Selection s;
		check(s.count(Axis::Composition) == 4 && s.count(Axis::Structure) == 6 && s.count(Axis::Palette) == 8, "Selection: 4/6/8");
		check(s.setById(Axis::Structure, "rgb_triad") && s.setById(Axis::Palette, "thermal") && s.setById(Axis::Composition, "signal_columns"), "every axis selectable");
	}
	// ---- production quality dial
	{
		check(leanSignalScale(Quality::Full) == 0.75f && leanSignalScale(Quality::Reduced) == 0.5f, "tier scales");
		check(std::string(qualityId(Quality::Full)) == "full" && std::string(qualityId(Quality::Reduced)) == "reduced", "tier ids");
		check(kProductionQuality == Quality::Reduced, "production dial = reduced");
		SignalSize m = leanSignalSize(1280, 720, 960, 540, leanSignalScale(Quality::Reduced));
		check(m.w == 640 && m.h == 360, "reduced tier: 960x540 clip -> 640x360 signal");
		m = leanSignalSize(1280, 720, 960, 540, leanSignalScale(Quality::Full));
		check(m.w == 960 && m.h == 540, "full tier: 960x540 clip -> 960x540 signal");
	}
	// ---- renderer choice: the optimized path serves exactly one look
	{
		Selection s;
		check(leanSupports(s.mode(), s.structure(), s.colorMap()), "default look uses the optimized path");
		int lean = 0, total = 0;
		for (int m = 0; m < s.count(Axis::Composition); m++, s.step(Axis::Composition, 1))
			for (int t = 0; t < s.count(Axis::Structure); t++, s.step(Axis::Structure, 1))
				for (int c = 0; c < s.count(Axis::Palette); c++, s.step(Axis::Palette, 1)) { total++; lean += leanSupports(s.mode(), s.structure(), s.colorMap()) ? 1 : 0; }
		check(total == 192 && lean == 1, "exactly one of 192 looks uses the optimized path");
	}
	// ---- predicates
	{
		check(leanSupports(Mode::PhosphorPortrait) && !leanSupports(Mode::RasterExcavation) && !leanSupports(Mode::PhosphorMemory) && !leanSupports(Mode::SignalColumns), "mode support");
		check(leanSupports(Structure::Original) && !leanSupports(Structure::RgbTriad) && !leanSupports(Structure::VectorBeam), "structure support");
		check(leanSupports(ColorMap::ClassicMono) && !leanSupports(ColorMap::Sunset) && !leanSupports(ColorMap::DualPhosphor), "colour map support");
		check(leanSupports(Behavior::None) && !leanSupports(Behavior::FloatingPhosphors), "behavior support");
	}
	// ---- cover-fit mapping
	{
		CoverFit c = coverFit(960, 540, 1280, 720);
		check(near(c.kx, 1.f) && near(c.ky, 1.f) && near(c.bx, 0.f) && near(c.by, 0.f), "16:9 source on 16:9 frame: identity");
		c = coverFit(640, 480, 1280, 720); // 4:3 on 16:9: width fits, height cropped
		check(near(c.kx, 1.f) && near(c.bx, 0.f) && near(c.ky, 720.f / 960.f) && near(c.by, 0.5f - 0.5f * 0.75f), "4:3 source crops top/bottom symmetrically");
		c = coverFit(1000, 1000, 1280, 720); // square on 16:9
		check(near(c.kx, 1.f) && near(c.ky, 0.5625f) && near(c.by, 0.21875f), "square source");
		c = coverFit(400, 1000, 1280, 720); // portrait source on a wide frame: width fits, top/bottom cropped
		check(near(c.kx, 1.f) && c.ky < 0.3f && near(c.by, 0.5f - 0.5f * c.ky), "portrait source crops top/bottom");
		c = coverFit(2000, 720, 1280, 720); // wider than the frame: height fits, left/right cropped
		check(near(c.ky, 1.f) && near(c.kx, 0.64f) && near(c.bx, 0.5f - 0.5f * c.kx), "ultra-wide source crops left/right");
		c = coverFit(0, 0, 1280, 720);
		check(near(c.kx, 1.f) && near(c.bx, 0.f), "degenerate source: identity, no NaN");
	}
	// ---- signal sizing: bounded, aspect-aware, derived (not hard-coded)
	{
		SignalSize m = leanSignalMax(1280, 720, 0.75f);
		check(m.w == 960 && m.h == 540, "bound for 1280x720 @0.75 = 960x540");
		SignalSize s = leanSignalSize(1280, 720, 960, 540, 0.75f);
		check(s.w == 960 && s.h == 540, "960x540 clip -> 960x540");
		s = leanSignalSize(1280, 720, 1920, 1080, 0.75f);
		check(s.w == 960 && s.h == 540, "1080p clip is capped at the bound");
		s = leanSignalSize(1280, 720, 640, 360, 0.75f);
		check(s.w == 640 && s.h == 360, "640x360 clip keeps its own detail level");
		s = leanSignalSize(1280, 720, 160, 90, 0.75f);
		check(s.w == 320 && s.h == 180, "tiny clip floors at 25% of the frame");
		s = leanSignalSize(1280, 720, 640, 480, 0.75f);
		check(s.w == 640 && s.h == 360, "4:3 clip: visible width 640, aspect of the OUTPUT frame");
		s = leanSignalSize(1280, 720, 0, 0, 0.75f);
		check(s.w == m.w && s.h == m.h, "no source: bound");
		s = leanSignalSize(1280, 720, 1920, 1080, 0.5f);
		check(s.w == 640 && s.h == 360, "scale 0.5 bound");
		s = leanSignalSize(1280, 720, 1920, 1080, 9.f);
		check(s.w == 1280 && s.h == 720, "scale clamps to 1.0");
		s = leanSignalSize(1280, 720, 1920, 1080, 0.01f);
		check(s.w == 320 && s.h == 180, "scale clamps to 0.25");
		// other frame sizes / aspects never exceed the allocation bound and keep the frame aspect
		const int outs[][2] = {{1920, 1080}, {1024, 768}, {800, 480}, {2560, 1440}, {1280, 800}};
		const int srcs[][2] = {{960, 540}, {1920, 1080}, {640, 480}, {320, 240}, {3840, 2160}, {400, 1000}};
		bool ok = true;
		for (auto& o : outs) {
			const SignalSize mx = leanSignalMax(o[0], o[1], 0.75f);
			for (auto& sc : srcs) {
				const SignalSize z = leanSignalSize(o[0], o[1], sc[0], sc[1], 0.75f);
				const double aspect = double(o[0]) / o[1], za = double(z.w) / z.h;
				if (z.w > mx.w || z.h > mx.h || z.w < 2 || z.h < 2 || std::fabs(za - aspect) > 0.02) ok = false;
			}
		}
		check(ok, "signal size stays inside the allocation bound with the frame's aspect for many frame/source combinations");
	}
	// ---- CPU mirror of the shader hash + per-frame uniform terms
	{
		check(near(glslFract(2.75f), 0.75f) && near(glslFract(-0.25f), 0.75f), "glslFract = x - floor(x)");
		bool inRange = true;
		for (int i = 0; i < 2000; i++) { const float h = glslHash(float(i), float(i % 97) + 7.f); if (!(h >= 0.f && h < 1.f)) inRange = false; }
		check(inRange, "hash stays in [0,1)");
		check(glslHash(3.f, 7.f) == glslHash(3.f, 7.f) && glslHash(3.f, 7.f) != glslHash(4.f, 7.f), "hash deterministic and input-sensitive");
		const LeanFrame a = leanFrame(1.234f, 0.f, 0.02f);
		check(a.tearActive == 0.f, "tear 0 -> never active");
		check(near(a.driftT, std::floor(1.234f * 24.f)) && near(a.t6, std::floor(1.234f * 6.f)) && near(a.bandPh, 1.234f * 9.f), "time-derived terms");
		check(near(a.noiseOff, glslFract(1.234f) * 311.f) && near(a.bandY, 1.f - glslFract(1.234f * 0.11f)), "noise offset / band position");
		const LeanFrame z = leanFrame(5.f, 0.f, 0.f);
		check(near(z.flickerGain, 1.f), "flicker 0 -> gain 1");
		int active = 0;
		for (int i = 0; i < 300; i++) { const LeanFrame t = leanFrame(float(i) / 3.0f + 0.01f, 0.55f, 0.f); if (t.tearActive > 0.5f) { active++; check(t.tearY1 > t.tearY0 && t.tearY0 >= 0.f && t.tearY0 < 1.f && t.tearY1 - t.tearY0 >= 0.02f - 1e-5f && t.tearY1 - t.tearY0 <= 0.10f + 1e-5f, "tear block: y0 in [0,1), height 2..10% (may run past the frame, as in the reference shader)"); } }
		check(active > 100 && active < 230, "tear 0.55 is active in roughly 55% of slots");
		const LeanFrame full = leanFrame(2.f, 2.f, 0.f);
		check(full.tearActive == 1.f, "tear >= 1 -> always active");
	}

	std::cout << (g_failures == 0 ? "OK" : "FAILED") << ": " << g_total - g_failures << "/" << g_total << " checks passed\n";
	return g_failures == 0 ? 0 : 1;
}
