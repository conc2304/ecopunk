#include "EffectSettingsSelector.h"
#include "EffectKnowledgePrecedence.h"
#include "EffectPresetId.h"
#include <algorithm>
#include <chrono>
#include <cmath>

namespace videoeffects {

	namespace {
		bool isScalar(const VideoEffectParameterSchema & p) {
			return p.type == VideoEffectParameterType::Float || p.type == VideoEffectParameterType::Int
				|| p.type == VideoEffectParameterType::Bool;
		}

		// The artistic range, or the hard range where the artistic one is a single point.
		std::pair<float, float> rangeOf(const VideoEffectParameterSchema & p) {
			float lo = asFloat(p.artisticMin, 0.0f), hi = asFloat(p.artisticMax, 1.0f);
			if (!(hi > lo)) {
				lo = asFloat(p.hardMin, 0.0f);
				hi = asFloat(p.hardMax, 1.0f);
			}
			return { lo, hi };
		}

		void setScalar(VideoEffectParameters & out, const VideoEffectParameterSchema & p, float value) {
			value = std::clamp(value, asFloat(p.hardMin, value), std::max(asFloat(p.hardMin, value), asFloat(p.hardMax, value)));
			if (p.type == VideoEffectParameterType::Int) out.set(p.id, static_cast<int>(std::lround(value)));
			else if (p.type == VideoEffectParameterType::Bool) out.set(p.id, value >= 0.5f);
			else out.set(p.id, value);
		}

		VideoEffectParameters fromEntry(const VideoEffectDefinition & definition, const KnowledgeEntry & entry) {
			VideoEffectParameters out;
			for (const auto & p : definition.params) {
				auto it = entry.snapshot.find(p.id);
				if (it != entry.snapshot.end() && isScalar(p)) setScalar(out, p, it->second);
			}
			return out;
		}

		VideoEffectParameters drawRandom(const VideoEffectDefinition & definition, const SettingsRequest & request, std::mt19937 & rng) {
			std::uniform_real_distribution<float> unit(0.0f, 1.0f);
			VideoEffectParameters out;
			for (const auto & p : definition.params) {
				if (!p.randomizable || !isScalar(p)) continue;
				if (p.type == VideoEffectParameterType::Bool) {
					out.set(p.id, unit(rng) < 0.5f);
					continue;
				}
				float hardMin = asFloat(p.hardMin, 0.0f), hardMax = asFloat(p.hardMax, 1.0f);
				std::pair<float, float> range = { std::clamp(asFloat(p.artisticMin, hardMin), hardMin, hardMax),
					std::clamp(asFloat(p.artisticMax, hardMax), hardMin, hardMax) };
				auto over = request.overrideRanges.find(p.id);
				if (over != request.overrideRanges.end()) {
					range = { std::clamp(over->second.first, hardMin, hardMax), std::clamp(over->second.second, hardMin, hardMax) };
				}
				if (range.first > range.second) std::swap(range.first, range.second);
				if (p.type == VideoEffectParameterType::Int) {
					std::uniform_int_distribution<int> d(static_cast<int>(std::lround(range.first)), static_cast<int>(std::lround(range.second)));
					out.set(p.id, d(rng));
				} else {
					out.set(p.id, range.first + unit(rng) * (range.second - range.first));
				}
			}
			return out;
		}
	} // namespace

	std::map<std::string, float> toSnapshot(const VideoEffectParameters & params) {
		std::map<std::string, float> out;
		for (const auto & kv : params.all()) {
			if (std::holds_alternative<float>(kv.second)) out[kv.first] = std::get<float>(kv.second);
			else if (std::holds_alternative<int>(kv.second)) out[kv.first] = static_cast<float>(std::get<int>(kv.second));
			else if (std::holds_alternative<bool>(kv.second)) out[kv.first] = std::get<bool>(kv.second) ? 1.0f : 0.0f;
		}
		return out;
	}

	bool matchesBlacklist(
		const VideoEffectDefinition & definition, const std::map<std::string, float> & candidate,
		const std::vector<KnowledgeEntry> & blacklist, float tolerance) {
		for (const auto & entry : blacklist) {
			for (const auto & range : entry.forbiddenRanges) {
				auto it = candidate.find(range.first);
				if (it != candidate.end() && it->second >= range.second.first && it->second <= range.second.second) return true;
			}
			int shared = 0; // randomizable settings both sides state
			bool all = true;
			for (const auto & p : definition.params) {
				if (!isScalar(p)) continue;
				auto b = entry.snapshot.find(p.id);
				if (b == entry.snapshot.end()) continue;
				// A setting the candidate leaves alone renders at its default.
				auto a = candidate.find(p.id);
				const float value = a != candidate.end() ? a->second : asFloat(p.defaultValue, 0.0f);
				if (p.randomizable && a != candidate.end()) ++shared;
				const auto range = rangeOf(p);
				const float allowed = p.type == VideoEffectParameterType::Float ? tolerance * (range.second - range.first) : 0.0f;
				if (std::fabs(value - b->second) > allowed + 1e-4f) {
					all = false;
					break;
				}
			}
			if (shared > 0 && all) return true;
		}
		return false;
	}

	SettingsSelection selectEffectSettings(
		const VideoEffectDefinition & definition, const std::vector<KnowledgeEntry> & whitelist,
		const std::vector<KnowledgeEntry> & blacklist, const EffectLevelKnowledge * effectDefault,
		const SettingsRequest & request) {
		std::mt19937 rng;
		if (request.seed.has_value()) {
			rng.seed(*request.seed);
		} else {
			std::random_device rd;
			rng.seed(rd() ^ static_cast<uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count()));
		}
		std::uniform_real_distribution<float> unit(0.0f, 1.0f);

		std::vector<const KnowledgeEntry *> usable;
		for (const auto & entry : whitelist) {
			if (!isReusableAuthoredPreset(entry)) continue;
			if (request.piTarget) {
				const std::optional<bool> piSafe = resolvePiSafe(entry, effectDefault);
				if (piSafe.has_value() && !*piSafe) continue;
			}
			if (matchesBlacklist(definition, entry.snapshot, blacklist, request.tolerance)) continue;
			usable.push_back(&entry);
		}

		SettingsSelection result;
		const auto useWhitelist = [&] {
			const size_t index = std::min(usable.size() - 1, static_cast<size_t>(unit(rng) * usable.size()));
			const KnowledgeEntry & entry = *usable[index];
			const VideoEffectParameters exact = fromEntry(definition, entry);
			VideoEffectParameters varied = exact;
			for (const auto & p : definition.params) {
				if (!p.randomizable || p.type != VideoEffectParameterType::Float || !exact.has(p.id)) continue;
				const auto range = rangeOf(p);
				float radius = request.tolerance * (range.second - range.first);
				auto authored = entry.tolerance.find(p.id);
				if (authored != entry.tolerance.end()) radius = std::min(radius, std::fabs(authored->second));
				setScalar(varied, p, exact.getFloat(p.id) + (unit(rng) * 2.0f - 1.0f) * radius);
			}
			result.source = SettingsSource::Whitelist;
			result.params = matchesBlacklist(definition, toSnapshot(varied), blacklist, request.tolerance) ? exact : varied;
			result.presetId = entry.presetId;
		};

		if (!usable.empty() && unit(rng) < request.whitelistProbability) {
			useWhitelist();
			return result;
		}
		if (usable.empty() && !request.randomWithoutWhitelist) return result;

		for (int attempt = 0; attempt <= request.maxRetries; ++attempt) {
			VideoEffectParameters candidate = request.randomGenerator ? request.randomGenerator(rng) : drawRandom(definition, request, rng);
			if (matchesBlacklist(definition, toSnapshot(candidate), blacklist, request.tolerance)) continue;
			result.source = SettingsSource::Random;
			result.params = std::move(candidate);
			return result;
		}
		if (!usable.empty()) useWhitelist();
		else result.source = SettingsSource::Fallback;
		return result;
	}

} // namespace videoeffects
