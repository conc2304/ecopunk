#pragma once

// ============================================================================
// BETexturePlates — framed fragments of the ambient background textures, placed
// in a composition's empty space at a higher opacity than the ground layer.
// Shared by GHOST LAYERS, EDITORIAL COLLAGE and EXPLODED VIEW.
//
// The owner passes the rectangles it is using ("obstacles") every update. A
// plate wipes in where nothing is, holds, and fades out when its time is up or
// when content has moved over too much of it. Plates are drawn UNDER content.
// Owns its RNG, so it never perturbs a composition's seeded sequence.
// ============================================================================

#include "TFAmbientTextureLayer.h"
#include "ofColor.h"
#include "ofGraphics.h"
#include "ofMath.h"
#include "ofRectangle.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <random>
#include <string>
#include <vector>

class BETexturePlates {
public:
	struct Style {
		int maxPlates = 2;
		float lightOpacity = 0.55f; // multiply, on light grounds
		float darkOpacity = 0.7f; // screen, on dark grounds
		float maxCovered = 0.08f; // retire a plate once content covers more than this fraction
		float margin = 40.0f; // keep-out from the canvas edge
		std::vector<glm::vec2> sizes; // candidate sizes, any order
	};

	// True when the ground under a rect is light.
	using GroundFn = std::function<bool(const ofRectangle &)>;

	// `textures` may be null (headless tests): every call is then a no-op.
	void setup(const TFAmbientTextureLayer * textures, int canvasW, int canvasH, const Style & style) {
		textures_ = textures;
		canvasW_ = canvasW;
		canvasH_ = canvasH;
		style_ = style;
		// Tonal textures sit well on cream; line textures read on near-black.
		light_ = indices({ "woodgrain_bark_rings", "cracked_earth_drought", "moss_lichen_patina", "moss_stone_wall", "dried_moss_drought" });
		dark_ = indices({ "leaf_vein_tracery", "contour_topo_lines", "root_mycelium_network", "wind_current_lines", "water_ripple_rings" });
	}

	void reset(uint32_t seed) {
		rng_.seed(seed);
		plates_.clear();
		wait_ = 1.0f;
	}

	void update(float dt, const std::vector<ofRectangle> & obstacles, bool allowNew, const GroundFn & isLight) {
		if (textures_ == nullptr) return;
		for (auto & p : plates_) {
			p.age += dt;
			if (p.leaving < 0.0f && (!allowNew || p.age >= p.hold || covered(p.rect, obstacles) > style_.maxCovered)) p.leaving = 0.0f;
			if (p.leaving >= 0.0f) p.leaving += dt;
		}
		plates_.erase(std::remove_if(plates_.begin(), plates_.end(), [](const Plate & p) { return p.leaving >= FADE_SECONDS; }), plates_.end());

		wait_ -= dt;
		if (!allowNew || wait_ > 0.0f || static_cast<int>(plates_.size()) >= style_.maxPlates) return;
		wait_ = rnd(1.0f, 2.5f);
		spawn(obstacles, isLight);
	}

	void draw(float alpha, const ofColor & frameColor) const {
		if (textures_ == nullptr) return;
		ofPushStyle();
		ofEnableAlphaBlending();
		for (const auto & p : plates_) {
			const float fade = alpha * (p.leaving < 0.0f ? 1.0f : ofClamp(1.0f - p.leaving / FADE_SECONDS, 0.0f, 1.0f));
			const float t = ofClamp(p.age / WIPE_SECONDS, 0.0f, 1.0f);
			const float reveal = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
			ofRectangle r = p.rect;
			r.width *= reveal;
			if (fade <= 0.002f || r.width < 1.0f) continue;
			textures_->drawFragment(static_cast<size_t>(p.texture), r, fade * (p.light ? style_.lightOpacity : style_.darkOpacity),
				p.light ? OF_BLENDMODE_MULTIPLY : OF_BLENDMODE_SCREEN);
			ofNoFill();
			ofSetColor(frameColor, static_cast<int>(150 * fade));
			ofDrawRectangle(r);
			ofFill();
		}
		ofPopStyle();
	}

private:
	static constexpr float WIPE_SECONDS = 1.2f;
	static constexpr float FADE_SECONDS = 0.8f;
	static constexpr float GAP = 16.0f; // clearance from content and other plates
	static constexpr float STEP = 20.0f; // placement search spacing

	struct Plate {
		ofRectangle rect;
		int texture = 0;
		bool light = true;
		float age = 0.0f, hold = 15.0f, leaving = -1.0f;
	};

	float rnd(float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng_); }

	std::vector<int> indices(const std::vector<std::string> & names) const {
		std::vector<int> out;
		if (textures_ == nullptr) return out;
		for (size_t i = 0; i < textures_->textureCount(); i++)
			if (std::find(names.begin(), names.end(), textures_->textureAt(i).baseName) != names.end()) out.push_back(static_cast<int>(i));
		return out;
	}

	// Fraction of `r` under the obstacles (overlapping obstacles count twice; fine for a threshold).
	static float covered(const ofRectangle & r, const std::vector<ofRectangle> & obstacles) {
		float area = 0.0f;
		for (const auto & o : obstacles) {
			const float w = std::min(r.getRight(), o.getRight()) - std::max(r.x, o.x);
			const float h = std::min(r.getBottom(), o.getBottom()) - std::max(r.y, o.y);
			if (w > 0.0f && h > 0.0f) area += w * h;
		}
		return area / std::max(1.0f, r.width * r.height);
	}

	// Largest candidate size that has any free position; random position among those.
	void spawn(const std::vector<ofRectangle> & obstacles, const GroundFn & isLight) {
		std::vector<ofRectangle> blocked = obstacles;
		for (const auto & p : plates_) blocked.push_back(p.rect);

		std::vector<glm::vec2> sizes = style_.sizes;
		std::stable_sort(sizes.begin(), sizes.end(), [](const glm::vec2 & a, const glm::vec2 & b) { return a.x * a.y > b.x * b.y; });
		std::vector<ofRectangle> free;
		for (const auto & s : sizes) {
			for (float y = style_.margin; y + s.y <= canvasH_ - style_.margin; y += STEP)
				for (float x = style_.margin; x + s.x <= canvasW_ - style_.margin; x += STEP) {
					const ofRectangle padded(x - GAP, y - GAP, s.x + 2.0f * GAP, s.y + 2.0f * GAP);
					if (covered(padded, blocked) <= 0.0f) free.emplace_back(x, y, s.x, s.y);
				}
			if (!free.empty()) break;
		}
		if (free.empty()) return;

		Plate p;
		p.rect = free[std::uniform_int_distribution<size_t>(0, free.size() - 1)(rng_)];
		p.light = isLight(p.rect);
		const std::vector<int> & pool = p.light ? light_ : dark_;
		std::vector<int> unused;
		for (int i : pool)
			if (std::none_of(plates_.begin(), plates_.end(), [i](const Plate & q) { return q.texture == i; })) unused.push_back(i);
		if (unused.empty()) return;
		p.texture = unused[std::uniform_int_distribution<size_t>(0, unused.size() - 1)(rng_)];
		p.hold = rnd(12.0f, 22.0f);
		plates_.push_back(p);
	}

	const TFAmbientTextureLayer * textures_ = nullptr;
	int canvasW_ = 1280, canvasH_ = 720;
	Style style_;
	std::vector<int> light_, dark_;
	std::vector<Plate> plates_;
	float wait_ = 1.0f;
	std::mt19937 rng_ { 1u };
};
