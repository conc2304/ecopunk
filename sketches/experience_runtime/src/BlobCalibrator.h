#pragma once

// BlobCalibrator — on-device Blob detector calibration for clips that have no preset yet.
//
// A clip uploaded on the device (assets/local) is published without a Blob preset, so it plays with the detector
// defaults. While the Blob scene plays such a clip this calibrates it: each LOOP of the clip is one trial of one
// candidate preset, measured over the first windowSeconds with the very detector and tracker the scene is running
// (BlobCalibrationMeter), scored with the same scoring as the offline ingest (BlobCalibrationScore, tested against
// Python), and the next candidate chosen from the verdict (BlobCalibrationSearch). The best preset so far is written to
// the device-local profile file after every trial, and the search state beside it, so a restart or a power cut loses at
// most the trial in progress. When a trial lands in range, or the budget is spent, the clip is settled and never
// calibrated again.
//
// Only clips from the device-local tree without a preset (and without a "settled" state) are touched. Deployed clips and
// their presets are never changed. OpenFrameworks-free; file access is std only, so tests drive it directly.

#include "BlobCalibrationSearch.h"
#include "BlobDetectionProfileStore.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

class BlobCalibrator {
public:
	struct Config {
		std::string referencePath;      // tools/blob-calibration/reference/corpus-reference.json
		std::string activitySharedPath; // assets/shared/clip-activity/clip-activity.json
		std::string activityLocalPath;  // assets/local/clip-activity/clip-activity.json
		std::string statePath;          // assets/local/blob/calibration-state.json
		std::string profilesPath;       // assets/local/blob/blob-detection-profiles.json (the file localStore was loaded from)
		double windowSeconds = 15.0;    // clip time each trial measures
		int budget = blobcal::Search::kDefaultBudget;
		double minClipSeconds = 4.0;
	};
	struct Clip {
		std::string mediaId;
		std::string fileName;           // the clip-activity key
		bool local = false;             // from the device-local tree
		bool hasDeployedProfile = false;
	};
	struct Tick {
		double dt = 0;
		double positionSeconds = 0;     // clip time
		bool detectorRan = false;       // an analysis pass completed since the last tick
		size_t detections = 0;
		int maxBlobs = 12;
		double detectorMs = 0;
		std::vector<int> regionIds;
		std::vector<blobcal::Rect> regionBounds;
	};
	struct Status {
		bool calibrating = false;       // a clip is being calibrated right now (trials remain)
		bool measuring = false;         // a trial's window is running
		int trial = 0;                  // 1-based number of the current/next trial
		int budget = 0;
		bool settledNow = false;        // settled during this clip's current playback
		bool inRange = false;           // (with settledNow) the settled preset is inside the corpus range
	};

	using Logger = std::function<void(const std::string &)>;

	// localStore: the scene's in-memory copy of Config::profilesPath; presets are written through it. False = disabled
	// (missing reference, or the local profile file failed to load: it is never overwritten).
	bool setup(const Config & cfg, BlobDetectionProfileStore * localStore, Logger log = Logger());
	bool enabled() const { return enabled_; }

	// A clip became current (or the scene activated). Returns the preset the scene should run now, or nullopt to leave
	// the clip's stored preset alone. `positionSeconds` decides whether a trial can start immediately.
	std::optional<blobcal::Candidate> beginClip(const Clip & clip, double durationSeconds, double positionSeconds);
	// The clip looped (position jumped back). Returns the preset to run for this loop, if calibration owns the clip.
	std::optional<blobcal::Candidate> beginLoop(double positionSeconds);
	// Playback left the clip (media change / scene deactivated): a trial in progress is abandoned, state stays.
	void endClip();
	// One scene update. Returns a preset to apply when the trial window just ended (the best so far, or the abandoned
	// trial's replacement), else nullopt.
	std::optional<blobcal::Candidate> update(const Tick & t);

	Status status() const;
	// "CALIBRATING 2/12" / "CALIBRATED" while there is something to say, else empty.
	std::string hudText() const;
	static BlobDetectionProfile profileOf(const blobcal::Candidate & c);

private:
	bool loadActivity(const std::string & fileName, std::vector<double> & raw) const;
	bool startTrial(double positionSeconds);
	void finishTrial();
	void persist();
	void log(const std::string & s) const { if (log_) log_(s); }

	Config cfg_;
	BlobDetectionProfileStore * store_ = nullptr;
	Logger log_;
	blobcal::Envelope env_;
	bool enabled_ = false;

	// current clip
	bool eligible_ = false;
	Clip clip_;
	double duration_ = 0, window_ = 0, lastPos_ = 0;
	std::vector<double> activity_;
	blobcal::Search search_;
	bool measuring_ = false;
	bool settledNow_ = false;
	blobcal::Meter meter_;
};
