#pragma once
// LensDirector - arrangement/motion controller shared by the optical-lens sketch and OpticalLensScene.
// Pure CPU, dt-driven, no GL, deterministic from (seed, mode). Each mode ("composition") exposes exactly TWO dials
// (0..1 stored; the HUD maps them to 11 detents). Lens space: centers normalized to the canvas, lengths in canvas
// HEIGHT units (see OpticalLens.h); internally procedural modes simulate in "H units" (x in 0..aspect, y in 0..1).
//
//   0 Portrait Capsule : SMEAR %  | REFRACT x          (classic eased arrangement)
//   1 Specimen Lens    : MAGNIFY x| SIZE %             (classic eased arrangement)
//   2 Drift Field      : LENSES n | DRIFT x            (wandering/floating; DRIFT scales speed AND range)
//   3 Rising Bubbles   : RISE x   | BUBBLES n          (drink-like bubbles, lazy sway, grow as they rise)
//   4 Metaballs        : MERGE %  | SPEED x            (smooth-union blobs that fuse and separate)
//   5 Pill Rows        : ANGLE deg| SPEED x            (rows/columns/diagonals of long & round pills scrolling forever)
//   6 Bounce           : BALLS n  | SPEED x            (energy-conserving elastic collisions, perpetual)
//
// Transitions: Portrait<->Specimen morph (positions/sizes ease). Any change involving a procedural mode fades the
// outgoing mode out (0.6 s), re-initialises, and fades the new mode in (0.8 s).
#include "OpticalLens.h"
#include <array>
#include <random>
#include <cmath>
#include <algorithm>
#include <cstdint>

class LensDirector {
public:
	static constexpr int kCompositions = 7;
	static constexpr int kSlots = optlens::kMaxLenses;

	// Scene-quality limits. Rising Bubbles, Pill Rows and Metaballs each read their own field; defaults are the authored look.
	// Which quality profile maps to which values is the owning scene's decision.
	struct Density {
		float bubbleFraction = 1.f; // Rising Bubbles: share of the BUBBLES dial count kept (never below 3)
		int pillsPerRow = 4;        // Pill Rows: 2..4 of the 4 pills in each row stay visible
		float metaSizeScale = 1.f;  // Metaballs: share of the authored ball size, so the largest ball is capped at the same share
		bool reduced() const { return bubbleFraction < 1.f || pillsPerRow < 4; }
	};
	// Call between frames. Hidden lenses fade out / back in on later update()s; layout, motion and the random sequence do not change.
	void setDensity(Density d) {
		d.bubbleFraction = std::min(std::max(d.bubbleFraction, 0.f), 1.f);
		d.pillsPerRow = std::min(std::max(d.pillsPerRow, 2), 4);
		d.metaSizeScale = std::min(std::max(d.metaSizeScale, 0.5f), 1.f);
		density = d;
	}

	static const char* compositionName(int i) {
		static const char* n[kCompositions] = { "Portrait Capsule", "Specimen Lens", "Drift Field", "Rising Bubbles", "Metaballs", "Pill Rows", "Bounce" };
		return n[wrap(i)];
	}
	static const char* dialLabel(int comp, int d) {
		static const char* l[kCompositions][2] = { {"SMEAR", "REFRACT"}, {"MAGNIFY", "SIZE"}, {"LENSES", "DRIFT"}, {"RISE", "BUBBLES"},
												  {"MERGE", "SPEED"}, {"ANGLE", "SPEED"}, {"BALLS", "SPEED"} };
		return l[wrap(comp)][d & 1];
	}
	static const char* dialUnit(int comp, int d) {
		static const char* u[kCompositions][2] = { {"%", "x"}, {"x", "%"}, {"", "x"}, {"x", ""}, {"%", "x"}, {"deg", "x"}, {"", "x"} };
		return u[wrap(comp)][d & 1];
	}
	static float dialPhysical(int comp, int d, float v) {
		v = std::min(std::max(v, 0.f), 1.f);
		switch (wrap(comp)) {
		case 0: return d == 0 ? v * 100.f : v * 2.f;
		case 1: return d == 0 ? 1.f + 2.5f * v : 2.f * (0.18f + 0.22f * v) * 100.f;
		case 2: return d == 0 ? float(1 + int(std::lround(v * 3.f))) : v * 2.f;
		case 3: return d == 0 ? v * 2.f : float(3 + int(std::lround(v * 9.f)));
		case 4: return d == 0 ? v * 100.f : v * 2.f;
		case 5: return d == 0 ? v * 90.f : v * 2.f;
		default: return d == 0 ? float(2 + int(std::lround(v * 6.f))) : v * 2.f;
		}
	}
	static int wrap(int c) { return (c % kCompositions + kCompositions) % kCompositions; }
	static bool classic(int c) { return c == 0 || c == 1; }

	void init(uint32_t s, int c) { setSeed(s); setComposition(c, true); }
	void setSeed(uint32_t s) { seed = s; prng.seed(s ^ 0x9e3779b9u); }
	// Reseed: new seed, same mode. Classic modes ease to the re-rolled layout; procedural modes fade out/in.
	void reseed(uint32_t s) { setSeed(s); if (classic(comp)) retargetClassic(comp); else pending = comp; }
	uint32_t getSeed() const { return seed; }

	// snap=true: immediate (re)initialisation of mode c. snap=false: animated request (morph or fade).
	void setComposition(int c, bool snap) {
		c = wrap(c);
		if (snap) { pending = -1; env = 1.f; initComposition(c); return; }
		if (c == comp && pending < 0) return;
		if (pending < 0 && classic(comp) && classic(c)) { retargetClassic(c); return; }
		pending = c;
	}
	void next() { setComposition(pending >= 0 ? pending + 1 : comp + 1, false); }
	void previous() { setComposition(pending >= 0 ? pending - 1 : comp - 1, false); }

	void setAutoCycle(bool on) { autoCycle = on; }
	void setMotionSpeed(float s) { speed = s; }
	void setRotationOffset(float r) { rotOffset = r; }
	void setAspect(float a) { aspect = std::max(0.3f, a); }
	int composition() const { return comp; }
	int targetComposition() const { return pending >= 0 ? pending : comp; } // where a running transition is heading
	float timeInComposition() const { return timer; }
	float dwellTime() const { return dwell; }

	float dial(int c, int d) const { return dials[wrap(c)][d & 1]; }
	void setDial(int c, int d, float v) { dials[wrap(c)][d & 1] = std::min(std::max(v, 0.f), 1.f); if (classic(wrap(c)) && wrap(c) == comp) applyClassicDials(); }
	void resetDials() { dials = defaultDials(); if (classic(comp)) applyClassicDials(); }

	// metaball merge parameters for the renderer (valid every frame; merge()==false outside Metaballs)
	bool merge() const { return comp == 4 && pending < 0; }
	float mergeBlend() const { return 0.02f + 0.12f * dials[4][0]; }
	float mergeDepth() const { return 0.12f; }

	void update(float dt) {
		dt = std::min(std::max(dt, 0.f), 0.1f);
		timer += dt;
		if (autoCycle && pending < 0 && timer > dwell) next();
		if (pending >= 0) {
			env -= dt / 0.6f;
			if (env <= 0.f) { env = 0.f; const int c = pending; pending = -1; initComposition(c); }
		} else if (env < 1.f) env = std::min(1.f, env + dt / 0.8f);

		time += dt * speed;
		switch (comp) {
		case 0: case 1: updateClassic(dt); break;
		case 2: updateDrift(dt); break;
		case 3: updateBubbles(dt); break;
		case 4: updateMeta(dt); break;
		case 5: updatePills(dt); break;
		default: updateBounce(dt); break;
		}
		for (int i = 0; i < outCount; i++) out[i].presence *= env;
		if (outCount > 0) out[0].rotation += rotOffset;
	}
	const optlens::LensArray& lenses() const { return out; }
	int count() const { return outCount; }
	int activeCount() const { int n = 0; for (int i = 0; i < outCount; i++) if (out[i].presence > 0.003f) n++; return n; }
	void snapAll() { for (auto& s : slots) { s.cur = s.tgt; } }

private:
	using Dials = std::array<std::array<float, 2>, kCompositions>;
	static Dials defaultDials() { return {{ {{0.8f, 0.5f}}, {{0.5f, 0.5f}}, {{0.7f, 0.5f}}, {{0.5f, 0.6f}}, {{0.5f, 0.5f}}, {{0.3f, 0.5f}}, {{0.5f, 0.5f}} }}; }

	struct Slot {
		optlens::OpticalLens cur, tgt, base; // classic modes
		// procedural state (H units unless noted)
		float x = 0, y = 0, vx = 0, vy = 0, r = 0.05f, hl = 0, rot = 0;
		float f1 = 0.1f, f2 = 0.1f, f3 = 0.1f, th1 = 0, th2 = 0, th3 = 0, amp = 1, a = 0, b = 0;
		float u = 0, dir = 1, vel = 0, pres = 0, hue = 0, mag = 1.8f, smear = 0;
		// classic drift constants
		float w1 = 0.1f, w2 = 0.13f, wb = 0.2f, p1 = 0, p2 = 0, pb = 0, phase0 = 0;
	};
	std::array<Slot, kSlots> slots;
	optlens::LensArray out;
	int outCount = 0;
	std::mt19937 prng{1};
	uint32_t seed = 1;
	int comp = 0, pending = -1;
	float time = 0.f, timer = 0.f, dwell = 30.f, speed = 1.f, rotOffset = 0.f, env = 1.f, aspect = 16.f / 9.f, angle = 0.f;
	bool autoCycle = true;
	Dials dials = defaultDials();
	Density density;
	float metaScale = 1.f;

	int bubbleCount() const {
		const int n = 3 + int(std::lround(dials[3][1] * 9.f));
		return density.bubbleFraction < 1.f ? std::max(3, int(std::lround(n * density.bubbleFraction))) : n;
	}
	// 3 per row hides one column, 2 per row also hides the opposite one (so each level's hidden set contains the previous one's);
	// the hidden column steps by row, so gaps do not line up.
	bool pillVisible(int i) const {
		const int hidden = 4 - density.pillsPerRow, rel = (i % 4 - (i / 4) % 4 + 4) % 4;
		return !((hidden >= 1 && rel == 0) || (hidden >= 2 && rel == 2));
	}
	// A faded-out lens only approaches 0 asymptotically and the renderer would keep submitting it. Below this it is dropped outright.
	static constexpr float kPresenceCutoff = 0.004f;

	static float TAU() { return 6.2831853f; }
	float rnd(float a, float b) { return a + (b - a) * (prng() / 4294967296.0f); }

	// ------------------------------------------------------------------ initialisation
	void initComposition(int c) {
		comp = wrap(c); timer = 0.f;
		std::mt19937 r(seed * 2654435761u + 1013904223u * (uint32_t)(comp + 1));
		auto U = [&](float a, float b) { return a + (b - a) * (r() / 4294967296.0f); };
		dwell = U(26.f, 40.f);
		prng.seed((seed ^ 0x9e3779b9u) + 7919u * (uint32_t)(comp + 1)); // procedural respawns: deterministic per (seed, mode)
		for (auto& s : slots) {
			s = Slot();
			s.w1 = U(0.06f, 0.14f); s.w2 = U(0.07f, 0.16f); s.wb = U(0.12f, 0.25f);
			s.p1 = U(0, TAU()); s.p2 = U(0, TAU()); s.pb = U(0, TAU()); s.phase0 = U(0, TAU());
		}
		outCount = 0;
		switch (comp) {
		case 0: case 1: buildClassic(r); applyClassicDials(); for (auto& s : slots) { s.cur = s.tgt; s.cur.phase = s.phase0; } break;
		case 2: initDrift(U); break;
		case 3: initBubbles(U); break;
		case 4: initMeta(U); break;
		case 5: initPills(U); break;
		default: initBounce(U); break;
		}
	}

	// ------------------------------------------------------------------ classic (Portrait Capsule / Specimen Lens)
	void buildClassic(std::mt19937& r) {
		auto U = [&](float a, float b) { return a + (b - a) * (r() / 4294967296.0f); };
		for (auto& sl : slots) { sl.base = optlens::OpticalLens(); sl.base.presence = 0.f; }
		auto set = [&](int i, float x, float y, float rad, float hl, float rot, float mag, float smear, float hue, float refr = 1.f) {
			optlens::OpticalLens& t = slots[i].base;
			t.shape = hl > 0.f ? optlens::Shape::Capsule : optlens::Shape::Circle;
			t.cx = x; t.cy = y; t.radius = rad; t.halfLength = hl; t.rotation = rot;
			t.presence = 1.f; t.magnification = mag; t.smear = smear; t.hue = hue; t.refraction = refr;
		};
		if (comp == 0) {
			set(0, 0.50f + U(-0.03f, 0.03f), 0.40f + U(-0.02f, 0.02f), U(0.14f, 0.17f), U(0.46f, 0.56f), U(-0.05f, 0.05f), U(1.7f, 2.1f), U(0.75f, 0.95f), U(0.0f, 0.12f));
			set(1, U(0.76f, 0.84f), U(0.70f, 0.78f), U(0.06f, 0.085f), 0.f, 0.f, U(1.6f, 2.0f), 0.f, U(0.45f, 0.6f));
		} else {
			set(0, U(0.62f, 0.70f), U(0.56f, 0.63f), U(0.27f, 0.32f), 0.f, 0.f, U(2.1f, 2.6f), 0.f, U(0.30f, 0.45f), 1.15f);
			set(1, U(0.16f, 0.24f), U(0.26f, 0.34f), U(0.05f, 0.07f), 0.f, 0.f, U(1.6f, 1.9f), 0.f, U(0.05f, 0.15f));
			if (U(0, 1) > 0.35f) set(2, U(0.30f, 0.38f), U(0.80f, 0.86f), U(0.03f, 0.045f), 0.f, 0.f, U(1.5f, 1.8f), 0.f, U(0.62f, 0.75f));
		}
	}
	void retargetClassic(int c) {
		comp = wrap(c); timer = 0.f;
		std::mt19937 r(seed * 2654435761u + 1013904223u * (uint32_t)(comp + 1));
		dwell = 26.f + 14.f * (r() / 4294967296.0f);
		buildClassic(r); applyClassicDials();
		for (auto& sl : slots) if (sl.cur.presence < 0.01f && sl.tgt.presence > 0.f) { sl.cur = sl.tgt; sl.cur.presence = 0.f; }
	}
	void applyClassicDials() {
		for (auto& sl : slots) sl.tgt = sl.base;
		if (comp == 0) {
			slots[0].tgt.smear = dials[0][0];
			for (auto& sl : slots) sl.tgt.refraction = sl.base.refraction * 2.f * dials[0][1];
		} else if (comp == 1) {
			slots[0].tgt.magnification = 1.f + 2.5f * dials[1][0];
			slots[0].tgt.radius = 0.18f + 0.22f * dials[1][1];
		}
	}
	void updateClassic(float dt) {
		const float kg = 1.f - std::exp(-dt / 2.2f), kp = 1.f - std::exp(-dt / 1.4f);
		for (auto& s : slots) {
			auto ease = [&](float& a, float b, float k) { a += (b - a) * k; };
			ease(s.cur.cx, s.tgt.cx, kg); ease(s.cur.cy, s.tgt.cy, kg);
			ease(s.cur.radius, s.tgt.radius, kg); ease(s.cur.halfLength, s.tgt.halfLength, kg);
			ease(s.cur.rotation, s.tgt.rotation, kg); ease(s.cur.magnification, s.tgt.magnification, kg);
			ease(s.cur.smear, s.tgt.smear, kg); ease(s.cur.refraction, s.tgt.refraction, kg);
			ease(s.cur.hue, s.tgt.hue, kg); ease(s.cur.presence, s.tgt.presence, kp);
			s.cur.phase = s.phase0;
		}
		outCount = 4;
		for (int i = 0; i < 4; i++) {
			const Slot& s = slots[i];
			optlens::OpticalLens L = s.cur;
			// Livelier idle motion (periods ~6-20 s): two incommensurate sines per axis so the path never visibly repeats,
			// plus breathing size/length, a rotation sweep, a magnification pulse and (capsule) a smear surge.
			const float big = std::min(1.f, L.radius * 4.f);
			const float A = 0.05f + 0.07f * (1.f - big);                  // H units; small lenses roam further
			const float k = 6.f;                                           // slot freqs are 0.06-0.16 rad/s -> ~0.4-1 rad/s
			const float ox = A * 1.5f * (std::sin(time * s.w1 * k + s.p1) + 0.45f * std::sin(time * s.w2 * k * 1.7f + s.p2));
			const float oy = A * (std::sin(time * s.w2 * k + s.p2) + 0.45f * std::sin(time * s.w1 * k * 1.9f + s.p1));
			L.cx += ox / aspect;
			L.cy += oy;
			const float br = 1.f + 0.07f * std::sin(time * s.wb * k + s.pb);
			L.radius *= br; L.halfLength *= (2.f - br) + 0.10f * std::sin(time * s.w1 * k * 0.8f + s.p2);
			L.rotation += (L.halfLength > 0.05f ? 0.22f : 0.05f) * std::sin(time * s.w2 * k * 0.6f + s.p1);
			L.magnification *= 1.f + 0.07f * std::sin(time * s.w1 * k * 1.3f + s.pb);
			if (L.smear > 0.f) L.smear = std::min(1.f, std::max(0.f, L.smear * (1.f + 0.2f * std::sin(time * s.wb * k * 0.9f + s.p1))));
			L.shape = L.halfLength > 0.003f ? optlens::Shape::Capsule : optlens::Shape::Circle;
			out[i] = L;
		}
	}

	// helper: write a procedural lens to out[i]
	void emit(int i, float cxH, float cyH, float rad, float hl, float rot, float pres, float mag, float smear, float hue, float refr, float phase) {
		optlens::OpticalLens& L = out[i];
		L.shape = hl > 0.003f ? optlens::Shape::Capsule : optlens::Shape::Circle;
		L.cx = cxH / aspect; L.cy = cyH; L.radius = rad; L.halfLength = hl; L.rotation = rot;
		L.presence = std::min(std::max(pres, 0.f), 1.f); L.magnification = mag; L.refraction = refr; L.smear = smear; L.hue = hue; L.phase = phase;
	}
	static float ease1(float cur, float tgt, float dt, float tau) { return cur + (tgt - cur) * (1.f - std::exp(-dt / tau)); }

	// ------------------------------------------------------------------ 2 Drift Field (wander + float)
	template <class U> void initDrift(U& Uf) {
		struct B { float x, y, r, hl, rot, mag, smear, hue, refr; };
		B b[4] = {
			{ Uf(0.22f, 0.30f), Uf(0.30f, 0.40f), Uf(0.10f, 0.12f), Uf(0.14f, 0.20f), Uf(0.25f, 0.5f), Uf(1.6f, 1.9f), Uf(0.5f, 0.7f), Uf(0.0f, 0.1f), 0.9f },
			{ Uf(0.58f, 0.66f), Uf(0.62f, 0.72f), Uf(0.14f, 0.18f), 0.f, 0.f, Uf(1.9f, 2.3f), 0.f, Uf(0.3f, 0.45f), 1.1f },
			{ Uf(0.82f, 0.88f), Uf(0.22f, 0.30f), Uf(0.06f, 0.08f), 0.f, 0.f, Uf(1.5f, 1.8f), 0.f, Uf(0.55f, 0.7f), 1.f },
			{ Uf(0.40f, 0.46f), Uf(0.80f, 0.86f), Uf(0.035f, 0.05f), 0.f, 0.f, Uf(1.5f, 1.7f), 0.f, Uf(0.7f, 0.9f), 1.f } };
		for (int i = 0; i < 4; i++) {
			Slot& s = slots[i];
			s.x = b[i].x * aspect; s.y = b[i].y; s.r = b[i].r; s.hl = b[i].hl; s.rot = b[i].rot; s.mag = b[i].mag; s.smear = b[i].smear; s.hue = b[i].hue; s.a = b[i].refr;
			s.th1 = Uf(0, TAU()); s.th2 = Uf(0, TAU()); s.f1 = Uf(0.25f, 0.55f); s.f2 = Uf(0.20f, 0.48f); s.amp = Uf(0.75f, 1.3f);
			s.pres = 1.f;
		}
		outCount = 4;
	}
	void updateDrift(float dt) {
		const float d1 = dials[2][1], sp = speed * 2.f * d1, range = 0.03f + 0.27f * d1;
		const int n = 1 + int(std::lround(dials[2][0] * 3.f));
		for (int i = 0; i < 4; i++) {
			Slot& s = slots[i];
			s.th1 += s.f1 * dt * sp; s.th2 += s.f2 * dt * sp;
			s.pres = ease1(s.pres, i < n ? 1.f : 0.f, dt, 1.2f);
			const float big = 1.f - std::min(0.5f, s.r * 2.2f); // larger lenses wander a little less
			const float A = range * s.amp * big;
			float ox = A * (std::sin(s.th1) + 0.45f * std::sin(s.th2 * 1.7f + 1.f));
			float oy = A * 0.8f * (std::sin(s.th2) + 0.4f * std::sin(s.th1 * 1.3f + 2.f));
			float cx = std::min(std::max(s.x + ox, 0.07f * aspect), 0.93f * aspect), cy = std::min(std::max(s.y + oy, 0.07f), 0.93f);
			const float br = 1.f + 0.04f * std::sin(time * s.wb + s.pb);
			emit(i, cx, cy, s.r * br, s.hl * (2.f - br), s.rot + 0.25f * std::sin(s.th2) * (s.hl > 0 ? 1.f : 0.f), s.pres, s.mag, s.smear, s.hue, s.a, s.phase0);
		}
		outCount = 4;
	}

	// ------------------------------------------------------------------ 3 Rising Bubbles
	void respawnBubble(Slot& s, bool anywhere) {
		s.r = rnd(0.055f, 0.135f);
		s.x = rnd(0.08f, 0.92f) * aspect;
		s.y = anywhere ? rnd(-0.05f, 1.15f) : 1.f + s.r * 1.6f + rnd(0.f, 0.25f);
		s.vel = 0.03f + 0.9f * s.r;                       // bigger bubbles rise faster
		s.a = rnd(0.02f, 0.06f);                           // sway amplitude (H units)
		s.f1 = rnd(0.35f, 0.8f); s.f2 = rnd(0.2f, 0.5f);   // lazy sway rates (rad/s)
		s.th1 = rnd(0, TAU()); s.th2 = rnd(0, TAU());
		s.hue = rnd(0.0f, 0.65f); s.mag = rnd(2.0f, 2.7f);
	}
	template <class U> void initBubbles(U&) {
		for (int i = 0; i < 12; i++) { respawnBubble(slots[i], true); slots[i].pres = (density.reduced() && i >= bubbleCount()) ? 0.f : 1.f; slots[i].b = rnd(0, TAU()); }
		outCount = 12;
	}
	void updateBubbles(float dt) {
		const float rise = speed * 2.f * dials[3][0];
		const int n = bubbleCount();
		for (int i = 0; i < 12; i++) {
			Slot& s = slots[i];
			s.y -= s.vel * rise * dt;
			s.th1 += s.f1 * dt * speed; s.th2 += s.f2 * dt * speed;
			const float prog = std::min(std::max((1.1f - s.y) / 1.2f, 0.f), 1.f);
			const float rad = s.r * (1.f + 0.3f * prog) * (1.f + 0.03f * std::sin(time * 0.9f + s.b));
			if (s.y < -rad * 1.6f) respawnBubble(s, false);
			s.pres = ease1(s.pres, i < n ? 1.f : 0.f, dt, 0.8f);
			if (density.reduced() && i >= n && s.pres < kPresenceCutoff) s.pres = 0.f;
			const float sx = s.a * (std::sin(s.th1) + 0.4f * std::sin(s.th2 * 1.6f));
			emit(i, s.x + sx, s.y, rad, 0.f, 0.f, s.pres, s.mag, 0.f, s.hue, 1.5f, s.b);
		}
		outCount = 12;
	}

	// ------------------------------------------------------------------ 4 Metaballs
	template <class U> void initMeta(U& Uf) {
		metaScale = density.metaSizeScale; // a fresh composition starts at its level; later changes ease in updateMeta
		for (int i = 0; i < 7; i++) {
			Slot& s = slots[i];
			s.r = Uf(0.10f, 0.20f); s.a = Uf(0.22f, 0.55f); s.b = Uf(0.14f, 0.34f); // orbit radii x,y (H units)
			s.th1 = Uf(0, TAU()); s.th2 = Uf(0, TAU()); s.th3 = Uf(0, TAU());
			s.f1 = Uf(0.16f, 0.40f); s.f2 = Uf(0.13f, 0.36f); s.f3 = Uf(0.3f, 0.7f);
			s.hue = Uf(0.0f, 0.5f); s.mag = 1.f + Uf(0.6f, 1.1f) * 1.2f; s.pres = 1.f; // magnification excess +20%
		}
		outCount = 7;
	}
	void updateMeta(float dt) {
		const float sp = speed * 2.f * dials[4][1];
		metaScale = ease1(metaScale, density.metaSizeScale, dt, 0.8f);
		if (std::fabs(metaScale - density.metaSizeScale) < 0.001f) metaScale = density.metaSizeScale;
		for (int i = 0; i < 7; i++) {
			Slot& s = slots[i];
			s.th1 += s.f1 * dt * sp; s.th2 += s.f2 * dt * sp; s.th3 += s.f3 * dt * sp;
			const float px = aspect * 0.5f + s.a * std::sin(s.th1) + 0.4f * s.a * std::sin(s.th2 * 1.9f + 1.f);
			const float py = 0.5f + s.b * std::sin(s.th2) + 0.35f * s.b * std::sin(s.th1 * 1.7f + 2.f);
			emit(i, px, py, s.r * (1.f + 0.22f * std::sin(s.th3)) * metaScale, 0.f, 0.f, 1.f, s.mag, 0.f, s.hue, 1.2f * 1.2f, s.phase0); // refraction +20%
		}
		outCount = 7;
	}

	// ------------------------------------------------------------------ 5 Pill Rows (6 rows x 4 pills, no overlaps)
	// Every row is a fixed-length loop (kTrack, H units >= the longest on-screen row + margin at ANY angle). Pills in one
	// row share one speed, so their spacing never changes; lengths are chosen so neighbours never touch (gap >= kGap).
	// Sized to leave most of the frame as plain video: lens cost on the Pi grows with the area covered.
	static constexpr float kTrack = 3.1f, kGap = 0.07f, kPillMaxR = 0.085f;
	template <class U> void initPills(U& Uf) {
		for (int row = 0; row < 6; row++) {
			const float v = Uf(0.05f, 0.12f), dir = (row % 2) ? 1.f : -1.f, pitch = kTrack / 4.f;
			float half[4];
			for (int col = 0; col < 4; col++) { // half extent along the row = hl + radius (upper bound kPillMaxR)
				const bool lng = Uf(0, 1) < 0.55f;
				Slot& s = slots[row * 4 + col];
				s.hl = lng ? Uf(0.075f, 0.165f) : 0.f;
				s.smear = lng ? Uf(0.6f, 0.9f) : 0.f;
				s.a = lng ? 1.f : Uf(1.0f, 1.1f);
				half[col] = s.hl + kPillMaxR * s.a;
			}
			for (int col = 0; col < 4; col++) { // even pitch; verify (and if ever needed shorten) so neighbours clear each other
				const int nx = (col + 1) % 4;
				const float room = pitch - kGap;
				if (half[col] + half[nx] > room) { Slot& t = slots[row * 4 + nx]; t.hl = std::max(0.f, t.hl - (half[col] + half[nx] - room)); half[nx] = t.hl + kPillMaxR * t.a; }
			}
			for (int col = 0; col < 4; col++) {
				Slot& s = slots[row * 4 + col];
				s.u = col / 4.f; s.dir = dir; s.vel = v;
				s.mag = Uf(2.0f, 2.6f); s.hue = Uf(0.f, 1.f); s.pres = pillVisible(row * 4 + col) ? 1.f : 0.f;
			}
		}
		angle = dials[5][0] * 90.f * TAU() / 360.f;
		outCount = 24;
	}
	void updatePills(float dt) {
		const float sp = speed * 2.f * dials[5][1];
		const float tgt = dials[5][0] * 90.f * TAU() / 360.f;
		angle = ease1(angle, tgt, dt, 0.9f);
		const float c = std::cos(angle), sn = std::sin(angle);
		const float extent = aspect * std::fabs(sn) + std::fabs(c);
		const float spacing = extent / 6.f;
		const float rad = std::min(std::max(0.30f * spacing, 0.045f), kPillMaxR); // diameter < row spacing: rows never touch
		for (int i = 0; i < 24; i++) {
			Slot& s = slots[i];
			const int row = i / 4;
			s.u += s.dir * s.vel * sp * dt / kTrack;
			s.u -= std::floor(s.u);
			const float sPos = (s.u - 0.5f) * kTrack, t = (row - 2.5f) * spacing;
			const float px = aspect * 0.5f + c * sPos - sn * t, py = 0.5f + sn * sPos + c * t;
			const bool vis = pillVisible(i);
			s.pres = ease1(s.pres, vis ? 1.f : 0.f, dt, 0.8f);
			if (!vis && s.pres < kPresenceCutoff) s.pres = 0.f;
			if (vis && s.pres > 1.f - kPresenceCutoff) s.pres = 1.f;
			emit(i, px, py, std::min(rad * s.a, kPillMaxR * s.a), s.hl, angle, s.pres, s.mag, s.smear, s.hue, 1.4f, s.phase0);
		}
		outCount = 24;
	}

	// ------------------------------------------------------------------ 6 Bounce (elastic, energy-conserving)
	template <class U> void initBounce(U& Uf) {
		for (int i = 0; i < 8; i++) {
			Slot& s = slots[i];
			s.r = Uf(0.08f, 0.16f);
			for (int tries = 0; tries < 40; tries++) { // spread out, avoid overlaps at start
				s.x = Uf(s.r, aspect - s.r); s.y = Uf(s.r, 1.f - s.r);
				bool ok = true; for (int j = 0; j < i; j++) { float dx = s.x - slots[j].x, dy = s.y - slots[j].y; if (std::sqrt(dx * dx + dy * dy) < s.r + slots[j].r + 0.03f) ok = false; }
				if (ok) break;
			}
			const float ang = Uf(0, TAU()), v = Uf(0.08f, 0.15f);
			s.vx = v * std::cos(ang); s.vy = v * std::sin(ang);
			s.hue = Uf(0.f, 1.f); s.mag = Uf(2.0f, 2.7f); s.pres = 1.f;
		}
		outCount = 8;
	}
	void updateBounce(float dt) {
		const float sp = speed * 2.f * dials[6][1];
		const int n = 2 + int(std::lround(dials[6][0] * 6.f));
		const int steps = std::max(1, int(std::ceil(dt * sp / (1.f / 120.f))));
		const float h = dt * sp / float(steps);
		for (int st = 0; st < steps; st++) {
			for (int i = 0; i < 8; i++) {
				Slot& s = slots[i];
				s.x += s.vx * h; s.y += s.vy * h;
				if (s.x < s.r) { s.x = s.r; s.vx = std::fabs(s.vx); }
				if (s.x > aspect - s.r) { s.x = aspect - s.r; s.vx = -std::fabs(s.vx); }
				if (s.y < s.r) { s.y = s.r; s.vy = std::fabs(s.vy); }
				if (s.y > 1.f - s.r) { s.y = 1.f - s.r; s.vy = -std::fabs(s.vy); }
			}
			for (int i = 0; i < 8; i++) for (int j = i + 1; j < 8; j++) {
				Slot &a = slots[i], &b = slots[j];
				const bool ai = i < n || a.pres > 0.05f, bj = j < n || b.pres > 0.05f;
				if (!ai || !bj) continue;
				float dx = b.x - a.x, dy = b.y - a.y; const float d2 = dx * dx + dy * dy, R = a.r + b.r;
				if (d2 >= R * R || d2 < 1e-10f) continue;
				const float d = std::sqrt(d2); dx /= d; dy /= d;
				const float ma = a.r * a.r, mb = b.r * b.r, overlap = R - d;
				a.x -= dx * overlap * mb / (ma + mb); a.y -= dy * overlap * mb / (ma + mb);
				b.x += dx * overlap * ma / (ma + mb); b.y += dy * overlap * ma / (ma + mb);
				const float rv = (b.vx - a.vx) * dx + (b.vy - a.vy) * dy;
				if (rv < 0.f) { // approaching: elastic impulse along the normal
					const float j2 = -2.f * rv / (1.f / ma + 1.f / mb);
					a.vx -= j2 / ma * dx; a.vy -= j2 / ma * dy; b.vx += j2 / mb * dx; b.vy += j2 / mb * dy;
				}
			}
		}
		for (int i = 0; i < 8; i++) {
			Slot& s = slots[i];
			const float v = std::sqrt(s.vx * s.vx + s.vy * s.vy); // keep balls from ever stalling (perpetual motion)
			if (v < 0.04f) { const float k = v > 1e-6f ? 0.04f / v : 0.f; s.vx = v > 1e-6f ? s.vx * k : 0.04f; s.vy *= k; }
			s.pres = ease1(s.pres, i < n ? 1.f : 0.f, dt, 0.7f);
			emit(i, s.x, s.y, s.r, 0.f, 0.f, s.pres, s.mag, 0.f, s.hue, 1.5f, s.phase0);
		}
		outCount = 8;
	}
};
