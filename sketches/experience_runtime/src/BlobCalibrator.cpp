#include "BlobCalibrator.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>

using nlohmann::json;

namespace {
json readJson(const std::string & path) {
	std::ifstream in(path);
	if (!in) return json();
	return json::parse(in, nullptr, false);
}

bool writeJsonAtomic(const std::string & path, const json & doc, std::string & error) {
	std::error_code ec;
	std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
	const std::string tmp = path + ".tmp";
	{
		std::ofstream out(tmp, std::ios::trunc);
		if (!out) { error = "cannot write " + tmp; return false; }
		out << doc.dump(2) << "\n";
		if (!out) { error = "write failed for " + tmp; return false; }
	}
	if (std::rename(tmp.c_str(), path.c_str()) != 0) {
		error = "cannot replace " + path;
		std::remove(tmp.c_str());
		return false;
	}
	return true;
}
} // namespace

BlobDetectionProfile BlobCalibrator::profileOf(const blobcal::Candidate & c) {
	BlobDetectionProfile p;
	p.threshold = c.threshold;
	p.minBlobAreaNormalized = c.minBlobAreaNormalized;
	p.maxBlobAreaNormalized = c.maxBlobAreaNormalized;
	p.erodeIterations = c.erodeIterations;
	p.dilateIterations = c.dilateIterations;
	return p;
}

bool BlobCalibrator::setup(const Config & cfg, BlobDetectionProfileStore * localStore, Logger log) {
	cfg_ = cfg;
	store_ = localStore;
	log_ = std::move(log);
	enabled_ = false;
	if (!store_ || !store_->writable()) {
		this->log("calibration off: the device-local profile file is not writable (it failed to load)");
		return false;
	}
	if (!env_.load(readJson(cfg_.referencePath))) {
		this->log("calibration off: cannot read the reference corpus " + cfg_.referencePath);
		return false;
	}
	enabled_ = true;
	return true;
}

bool BlobCalibrator::loadActivity(const std::string & fileName, std::vector<double> & raw) const {
	// The device-local sidecar first (a clip uploaded here), then the deployed one.
	for (const std::string * path : { &cfg_.activityLocalPath, &cfg_.activitySharedPath }) {
		const json doc = readJson(*path);
		if (!doc.is_object() || !doc.contains("clips") || !doc["clips"].is_object() || !doc["clips"].contains(fileName)) continue;
		const json & e = doc["clips"][fileName];
		if (!e.is_object() || !e.contains("raw") || !e["raw"].is_array()) continue;
		raw = e["raw"].get<std::vector<double>>();
		return raw.size() >= 20;
	}
	return false;
}

std::optional<blobcal::Candidate> BlobCalibrator::beginClip(const Clip & clip, double durationSeconds, double positionSeconds) {
	endClip();
	clip_ = clip;
	duration_ = durationSeconds;
	settledNow_ = false;
	eligible_ = false;
	if (!enabled_ || !clip.local || clip.mediaId.empty() || durationSeconds < cfg_.minClipSeconds) return std::nullopt;

	search_ = blobcal::Search(cfg_.budget);
	const json state = readJson(cfg_.statePath);
	const json * entry = (state.is_object() && state.contains("clips") && state["clips"].is_object() && state["clips"].contains(clip.mediaId))
		? &state["clips"][clip.mediaId] : nullptr;
	if (entry) {
		blobcal::Search restored(cfg_.budget);
		if (entry->contains("search") && restored.fromJson((*entry)["search"])) search_ = restored;
		if (entry->value("status", "") == "settled" || search_.settled()) return std::nullopt;
	} else if (clip.hasDeployedProfile || store_->find(clip.mediaId)) {
		return std::nullopt; // has a preset from somewhere else: not ours to change
	}
	if (!loadActivity(clip.fileName, activity_)) {
		log("calibration skipped for " + clip.fileName + ": no clip-activity curve");
		return std::nullopt;
	}
	window_ = std::min(cfg_.windowSeconds, durationSeconds - 0.5);
	if (window_ < 3.0) return std::nullopt;
	eligible_ = true;
	lastPos_ = positionSeconds;
	if (positionSeconds <= 1.0 && startTrial(positionSeconds)) return search_.next();
	return search_.best();
}

bool BlobCalibrator::startTrial(double positionSeconds) {
	if (search_.settled()) return false;
	meter_.begin(window_, 60.0);
	measuring_ = true;
	lastPos_ = positionSeconds;
	return true;
}

std::optional<blobcal::Candidate> BlobCalibrator::beginLoop(double positionSeconds) {
	if (!eligible_) return std::nullopt;
	measuring_ = false;
	lastPos_ = positionSeconds;
	if (!search_.settled() && positionSeconds <= 1.0 && startTrial(positionSeconds)) return search_.next();
	return search_.best();
}

void BlobCalibrator::endClip() {
	measuring_ = false;
	eligible_ = false;
}

std::optional<blobcal::Candidate> BlobCalibrator::update(const Tick & t) {
	if (!eligible_ || !measuring_) {
		lastPos_ = t.positionSeconds;
		return std::nullopt;
	}
	// A trial is only valid if the clip plays through its window without a jump (a seek or a switch would mix clip time).
	if (t.positionSeconds < lastPos_ - 0.5 || t.positionSeconds > lastPos_ + 1.5) {
		measuring_ = false;
		lastPos_ = t.positionSeconds;
		return search_.best();
	}
	lastPos_ = t.positionSeconds;
	if (t.detectorRan) meter_.analyzed(t.positionSeconds, t.detections, t.maxBlobs, t.detectorMs);
	meter_.advance(t.dt, t.positionSeconds, t.regionIds, t.regionBounds);
	if (t.positionSeconds >= window_) {
		finishTrial();
		return search_.best();
	}
	return std::nullopt;
}

void BlobCalibrator::finishTrial() {
	measuring_ = false;
	const blobcal::Metrics m = meter_.finish();
	// Too few ticks (a stall, a paused video): not a measurement. The same candidate is retried on the next loop.
	if (m.ticks < static_cast<long long>(0.7 * window_ * 60.0) || m.analyzedFrames < 10) {
		log("calibration trial discarded for " + clip_.fileName + " (only " + std::to_string(m.ticks) + " ticks measured)");
		return;
	}
	const blobcal::Summary su = blobcal::summarise(m, activity_, static_cast<int>(std::floor(window_ * 10.0)));
	const blobcal::Score sc = blobcal::score(su, env_);
	const blobcal::Candidate c = search_.next();
	search_.report(sc, su);
	settledNow_ = search_.settled();
	char line[200];
	std::snprintf(line, sizeof(line), "calibration %s trial %d/%d: thr %d dil %d ero %d min %.4f max %.2f -> score %.2f (%s)%s",
		clip_.fileName.c_str(), search_.trialsDone(), search_.budget(), c.threshold, c.dilateIterations, c.erodeIterations,
		c.minBlobAreaNormalized, c.maxBlobAreaNormalized, sc.total, blobcal::confidence(sc),
		settledNow_ ? (search_.settledInRange() ? "  SETTLED in range" : "  SETTLED (budget/no better)") : "");
	log(line);
	persist();
}

void BlobCalibrator::persist() {
	std::string err;
	std::error_code ec; // the first upload on a device has no assets/local/blob yet
	std::filesystem::create_directories(std::filesystem::path(cfg_.profilesPath).parent_path(), ec);
	// The best preset so far becomes the clip's stored preset: a restart (or a power cut) keeps what was learned.
	if (!store_->set(clip_.mediaId, profileOf(search_.best()), err) || !store_->save(cfg_.profilesPath, err)) {
		log("calibration could not save the preset for " + clip_.fileName + ": " + err);
	}
	json state = readJson(cfg_.statePath);
	if (!state.is_object() || !state.contains("clips") || !state["clips"].is_object()) {
		state = { { "schemaVersion", 1 }, { "comment", "On-device Blob calibration state (BlobCalibrator). Deleting a clip's entry calibrates it again." }, { "clips", json::object() } };
	}
	json e;
	e["fileName"] = clip_.fileName;
	e["status"] = search_.settled() ? "settled" : "calibrating";
	e["inRange"] = search_.settledInRange();
	e["trials"] = search_.trialsDone();
	if (const auto * b = search_.bestTrial()) e["confidence"] = b->confidence;
	e["search"] = search_.toJson();
	state["clips"][clip_.mediaId] = e;
	if (!writeJsonAtomic(cfg_.statePath, state, err)) log("calibration could not save its state: " + err);
}

BlobCalibrator::Status BlobCalibrator::status() const {
	Status s;
	s.calibrating = eligible_ && !search_.settled();
	s.measuring = measuring_;
	s.trial = std::min(search_.trialsDone() + 1, search_.budget());
	s.budget = search_.budget();
	s.settledNow = eligible_ && settledNow_;
	s.inRange = search_.settledInRange();
	return s;
}

std::string BlobCalibrator::hudText() const {
	const Status s = status();
	if (s.calibrating) return "CALIBRATING " + std::to_string(s.trial) + "/" + std::to_string(s.budget);
	if (s.settledNow) return "CALIBRATED";
	return std::string();
}
