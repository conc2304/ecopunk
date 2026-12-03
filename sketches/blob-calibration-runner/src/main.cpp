// blob-calibration-runner — offline replay of ONE clip through the production
// BlobDetector + BlobTracker, printing per-clip behaviour metrics as JSON.
//
// Why an openFrameworks app: the production BlobDetector allocates
// ofxCvGrayscaleImage buffers with their default GL texture, so it needs a GL
// context. A hidden window gives it one without touching production code.
//
// Why the production sources are #included below instead of re-implemented:
// calibration is only meaningful if it measures the code the runtime runs.
// These are the very same translation units the runtime compiles.
//
//   blob_calibration_runner --video <file.mp4> [--rel <path under assets/shared/media>]
//       [--profiles <blob-detection-profiles.json>] [--render-fps 60] [--loops 1]
//       [--threshold N] [--min-area F] [--max-area F] [--erode N] [--dilate N]
//       [--trace <file.csv>]
//
// Detector settings: canonical defaults, then the clip's stored profile (when
// --profiles and --rel/--video resolve a media id), then explicit overrides.
// Tracker settings: BlobTracker::Config defaults (production does not
// persist tracker settings per clip). Output: one JSON object on stdout.
//
// Replay model (what "production-equivalent" means here): the scene updates at
// the render rate; each update presents the video frame current at that time
// and runs BlobDetector::update (which itself runs every processEveryNFrames-th
// update) and BlobTracker::update with dt = 1/renderFps. Render rate is an
// input because production does not pin one (openFrameworks default is 60).

#include "ofMain.h"

#include "../../../shared/src/BlobCalibrationMeter.h"
#include "../../../shared/src/BlobCalibrationScore.h"
#include "../../../shared/src/BlobCalibrationSearch.h"
#include "../../../shared/src/BlobDetectionProfileApply.h"
#include "../../../shared/src/BlobDetectionProfileStore.cpp"
#include "../../../shared/src/BlobDetector.cpp"
#include "../../../shared/src/BlobTracker.cpp"
#include "../../../shared/src/VideoRegionMath.cpp"
#include "../../../shared/src/video-playback/MediaCatalog.cpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <csignal>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <climits>
#include <unistd.h>
#include <map>
#include <set>

using nlohmann::json;

namespace {

struct Args {
	std::string video;
	std::string rel;
	std::string profiles;
	std::string trace;
	std::string label;      // text drawn on the preview (A-Z 0-9 - . : _ = /)
	std::string render;     // write an overlay preview video here (single-preset mode)
	double renderOutFps = 30.0;
	std::string candidates; // batch mode: JSON array of detector candidates
	bool direct = false;    // bypass the sampled-frame cache (validation only)
	double renderFps = 60.0;
	int loops = 1;
	std::string search;     // --search <corpus-reference.json>: replay the on-device search (one candidate per window loop)
	std::string activity;   // --activity <clip-activity.json> (search mode)
	double window = 15.0;   // seconds of clip each search trial measures
	int budget = 12;
	std::optional<int> threshold, erode, dilate;
	std::optional<double> minArea, maxArea;
};

struct VideoInfo {
	int width = 0, height = 0;
	double fps = 0.0;
	double durationSeconds = 0.0;
	std::string pixFmt;
};

std::string shellQuote(const std::string & s) {
	std::string out = "'";
	for (char c : s) {
		if (c == '\'') {
			out += "'\\''";
		} else {
			out += c;
		}
	}
	return out + "'";
}

std::string runCapture(const std::string & cmd) {
	std::string out;
	FILE * p = popen(cmd.c_str(), "r");
	if (!p) return out;
	char buf[4096];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), p)) > 0) out.append(buf, n);
	pclose(p);
	return out;
}

bool probe(const std::string & path, VideoInfo & v, std::string & err) {
	std::string txt = runCapture("ffprobe -v error -select_streams v:0 -show_entries "
		"stream=width,height,r_frame_rate,pix_fmt,duration -of default=noprint_wrappers=1 "
		+ shellQuote(path) + " 2>&1");
	std::map<std::string, std::string> kv;
	size_t i = 0;
	while (i < txt.size()) {
		size_t e = txt.find('\n', i);
		if (e == std::string::npos) e = txt.size();
		std::string line = txt.substr(i, e - i);
		size_t eq = line.find('=');
		if (eq != std::string::npos) kv[line.substr(0, eq)] = line.substr(eq + 1);
		i = e + 1;
	}
	if (!kv.count("width") || !kv.count("height") || !kv.count("r_frame_rate")) {
		err = "ffprobe could not read a video stream from " + path;
		return false;
	}
	v.width = std::atoi(kv["width"].c_str());
	v.height = std::atoi(kv["height"].c_str());
	v.pixFmt = kv["pix_fmt"];
	const std::string & r = kv["r_frame_rate"];
	size_t sl = r.find('/');
	double num = std::atof(r.c_str());
	double den = sl == std::string::npos ? 1.0 : std::atof(r.c_str() + sl + 1);
	v.fps = den > 0 ? num / den : 0.0;
	v.durationSeconds = kv.count("duration") ? std::atof(kv["duration"].c_str()) : 0.0;
	if (v.width <= 0 || v.height <= 0 || v.fps <= 0.0 || v.durationSeconds <= 0.0) {
		err = "invalid video geometry/rate/duration for " + path;
		return false;
	}
	return true;
}

double round6(double v) { return std::round(v * 1e6) / 1e6; }

json roundAll(json j) {
	if (j.is_number_float()) return round6(j.get<double>());
	if (j.is_object() || j.is_array()) {
		for (auto & el : j) el = roundAll(el);
	}
	return j;
}

bool parseArgs(int argc, char ** argv, Args & a, std::string & err) {
	for (int i = 1; i < argc; i++) {
		std::string k = argv[i];
		auto next = [&](std::string & dst) {
			if (i + 1 >= argc) { err = "missing value for " + k; return false; }
			dst = argv[++i];
			return true;
		};
		std::string v;
		if (k == "--video") { if (!next(a.video)) return false; }
		else if (k == "--rel") { if (!next(a.rel)) return false; }
		else if (k == "--profiles") { if (!next(a.profiles)) return false; }
		else if (k == "--trace") { if (!next(a.trace)) return false; }
		else if (k == "--candidates") { if (!next(a.candidates)) return false; }
		else if (k == "--search") { if (!next(a.search)) return false; }
		else if (k == "--activity") { if (!next(a.activity)) return false; }
		else if (k == "--window") { if (!next(v)) return false; a.window = std::atof(v.c_str()); }
		else if (k == "--budget") { if (!next(v)) return false; a.budget = std::atoi(v.c_str()); }
		else if (k == "--direct") { a.direct = true; }
		else if (k == "--label") { if (!next(a.label)) return false; }
		else if (k == "--render") { if (!next(a.render)) return false; }
		else if (k == "--render-out-fps") { if (!next(v)) return false; a.renderOutFps = std::atof(v.c_str()); }
		else if (k == "--render-fps") { if (!next(v)) return false; a.renderFps = std::atof(v.c_str()); }
		else if (k == "--loops") { if (!next(v)) return false; a.loops = std::atoi(v.c_str()); }
		else if (k == "--threshold") { if (!next(v)) return false; a.threshold = std::atoi(v.c_str()); }
		else if (k == "--erode") { if (!next(v)) return false; a.erode = std::atoi(v.c_str()); }
		else if (k == "--dilate") { if (!next(v)) return false; a.dilate = std::atoi(v.c_str()); }
		else if (k == "--min-area") { if (!next(v)) return false; a.minArea = std::atof(v.c_str()); }
		else if (k == "--max-area") { if (!next(v)) return false; a.maxArea = std::atof(v.c_str()); }
		else { err = "unknown argument " + k; return false; }
	}
	if (a.video.empty()) { err = "--video is required"; return false; }
	if (a.renderFps < 1.0 || a.renderFps > 240.0) { err = "--render-fps must be in [1,240]"; return false; }
	if (a.loops < 1 || a.loops > 20) { err = "--loops must be in [1,20]"; return false; }
	return true;
}

// The clip, decoded once. Frames are kept already sampled to the detector's
// analysis grid using the detector's own nearest-neighbour index mapping
// (sx = x*srcW/dstW, sy = y*srcH/dstH), so feeding such a frame to a detector
// whose analysis size equals the grid sees byte-identical pixels to feeding it
// the full frame. (--direct bypasses this and is used to prove the equivalence.)
struct Clip {
	VideoInfo info;
	int gridW = 0, gridH = 0;
	std::vector<ofPixels> sampled; // RGB, gridW x gridH
};

bool decodeClip(const Args & args, const VideoInfo & vi, int gridW, int gridH, bool keepFullFrames, Clip & clip, std::vector<ofPixels> * full,
	std::string & err) {
	clip.info = vi;
	clip.gridW = gridW;
	clip.gridH = gridH;
	const size_t frameBytes = static_cast<size_t>(vi.width) * vi.height * 3;
	// -fps_mode passthrough: one output frame per decoded frame (no dup/drop).
	std::string cmd = "ffmpeg -nostdin -v error -i " + shellQuote(args.video)
		+ " -an -sn -fps_mode passthrough -f rawvideo -pix_fmt rgb24 - 2>/dev/null";
	FILE * pipe = popen(cmd.c_str(), "r");
	if (!pipe) { err = "cannot start ffmpeg"; return false; }
	ofPixels frame;
	frame.allocate(vi.width, vi.height, OF_PIXELS_RGB);
	while (std::fread(frame.getData(), 1, frameBytes, pipe) == frameBytes) {
		if (keepFullFrames && full) {
			full->push_back(frame);
		} else {
			ofPixels g;
			g.allocate(gridW, gridH, OF_PIXELS_RGB);
			const unsigned char * src = frame.getData();
			unsigned char * dst = g.getData();
			for (int y = 0; y < gridH; y++) {
				int sy = std::min(vi.height - 1, (y * vi.height) / gridH);
				for (int x = 0; x < gridW; x++) {
					int sx = std::min(vi.width - 1, (x * vi.width) / gridW);
					const unsigned char * p = src + (static_cast<size_t>(sy) * vi.width + sx) * 3;
					unsigned char * q = dst + (static_cast<size_t>(y) * gridW + x) * 3;
					q[0] = p[0]; q[1] = p[1]; q[2] = p[2];
				}
			}
			clip.sampled.push_back(std::move(g));
		}
	}
	pclose(pipe);
	size_t n = keepFullFrames && full ? full->size() : clip.sampled.size();
	if (n == 0) { err = "no frames decoded from " + args.video; return false; }
	return true;
}

// Called after every tracker update: (tick, video frame index, tracked regions, raw detections).
using TickHook = std::function<void(long long, long long, const std::vector<VideoRegion> &, const std::vector<BlobDetection> &)>;

// Replays decoded frames through a fresh production detector+tracker.
// `frames` are whatever the detector should be fed (sampled or full).
json evaluate(const Args & args, const VideoInfo & vi, const std::vector<ofPixels> & frames, const BlobDetector::Config & dc,
	const std::string & traceFilePath, std::string & err, bool & ok, const TickHook & hook = TickHook(),
	blobcal::Metrics * metricsOut = nullptr) {
	ok = false;
	BlobDetector detector;
	detector.setup(dc);
	BlobTracker tracker;
	tracker.setup(BlobTracker::Config {});

	const float dt = static_cast<float>(1.0 / args.renderFps);
	const long long ticksPerLoop = static_cast<long long>(std::floor(vi.durationSeconds * args.renderFps));
	if (ticksPerLoop < 2) { err = "clip too short to replay"; return json(); }
	const long long nFrames = static_cast<long long>(frames.size());

	// Metrics come from the shared meter (shared/src/BlobCalibrationMeter.h), the same code the runtime's on-device
	// calibration uses, so the two cannot disagree about what a "track count" or "occupancy" is.
	blobcal::Meter meter;
	meter.begin(vi.durationSeconds, args.renderFps);
	FILE * traceFile = nullptr;
	if (!traceFilePath.empty()) {
		traceFile = std::fopen(traceFilePath.c_str(), "w");
		if (!traceFile) { err = "cannot open trace file " + traceFilePath; return json(); }
		std::fprintf(traceFile, "tick,t,detections,tracks,occupancy\n");
	}

	long long tickBase = 0;
	for (int loop = 0; loop < args.loops; loop++) {
		for (long long tick = 0; tick < ticksPerLoop; tick++) {
			// The frame current at this render time; holds the last frame if the
			// decoder ran short of the probed duration.
			long long fi = std::min(nFrames - 1, static_cast<long long>(std::floor(tick / args.renderFps * vi.fps)));
			bool ran = detector.update(frames[static_cast<size_t>(fi)]);
			const double binTime = tick / args.renderFps;
			if (ran) meter.analyzed(binTime, detector.getDetections().size(), dc.maxBlobs, detector.getLastProcessingTimeMs());
			tracker.update(detector.getDetections(), dt);

			const auto & regions = tracker.getActiveRegions();
			if (hook) hook(tick, fi, regions, detector.getDetections());
			long long gTick = tickBase + tick;
			std::vector<int> ids;
			std::vector<blobcal::Rect> bounds;
			for (const VideoRegion & r : regions) {
				ids.push_back(r.id);
				const ofRectangle & b = r.smoothedNormalizedBounds;
				bounds.push_back({ b.x, b.y, b.width, b.height });
			}
			meter.tick(binTime, ids, bounds);
			if (traceFile)
				std::fprintf(traceFile, "%lld,%.4f,%zu,%zu,%.4f\n", gTick, gTick / args.renderFps,
					detector.getDetections().size(), regions.size(), meter.lastOccupancy());
		}
		tickBase += ticksPerLoop;
	}
	if (traceFile) std::fclose(traceFile);

	const blobcal::Metrics mm = meter.finish();
	if (metricsOut) *metricsOut = mm;
	auto q = [](const blobcal::Quantiles & x) {
		json j;
		j["p05"] = x.p05; j["p25"] = x.p25; j["p50"] = x.p50; j["p75"] = x.p75; j["p95"] = x.p95; j["mean"] = x.mean;
		return j;
	};
	json m;
	m["ticks"] = mm.ticks;
	m["analyzedFrames"] = mm.analyzedFrames;
	m["detectionsPerAnalyzedFrame"] = q(mm.detectionsPerAnalyzedFrame);
	m["activeTracksPerTick"] = q(mm.activeTracksPerTick);
	m["unionOccupancyFraction"] = q(mm.unionOccupancyFraction);
	m["quadrantOccupancyMean"] = json::array();
	for (int k = 0; k < 4; k++) m["quadrantOccupancyMean"].push_back(mm.quadrantOccupancyMean[k]);
	m["centroidSpread"] = q(mm.centroidSpread);
	m["trackLifetimeSeconds"] = q(mm.trackLifetimeSeconds);
	m["tracksCompleted"] = mm.tracksCompleted;
	m["birthsPerMinute"] = mm.birthsPerMinute;
	m["deathsPerMinute"] = mm.deathsPerMinute;
	m["zeroTrackTickFraction"] = mm.zeroTrackTickFraction;
	m["longestZeroTrackRunSeconds"] = mm.longestZeroTrackRunSeconds;
	m["meanAbsTrackCountDeltaPerTick"] = mm.meanAbsTrackCountDeltaPerTick;
	m["fractionAnalyzedAtMaxBlobs"] = mm.fractionAnalyzedAtMaxBlobs;
	m["detectorMs"] = q(mm.detectorMs);
	json series;
	series["stepSeconds"] = 0.1;
	series["tracks"] = json::array();
	series["occupancy"] = json::array();
	series["detections"] = json::array();
	for (size_t k = 0; k < mm.seriesTracks.size(); k++) {
		series["tracks"].push_back(mm.seriesTracks[k]);
		series["occupancy"].push_back(mm.seriesOccupancy[k]);
		series["detections"].push_back(mm.seriesDetections[k]);
	}
	m["series"] = series;
	ok = true;
	return roundAll(m);
}


// ---- preview rendering --------------------------------------------------------------------
void drawRect(ofPixels & p, int x0, int y0, int x1, int y1, const unsigned char c[3], int t) {
	const int W = static_cast<int>(p.getWidth()), H = static_cast<int>(p.getHeight());
	x0 = std::max(0, std::min(W - 1, x0)); x1 = std::max(0, std::min(W - 1, x1));
	y0 = std::max(0, std::min(H - 1, y0)); y1 = std::max(0, std::min(H - 1, y1));
	unsigned char * d = p.getData();
	auto put = [&](int x, int y) {
		unsigned char * q = d + (static_cast<size_t>(y) * W + x) * 3;
		q[0] = c[0]; q[1] = c[1]; q[2] = c[2];
	};
	for (int k = 0; k < t; k++) {
		for (int x = x0; x <= x1; x++) { if (y0 + k <= y1) put(x, y0 + k); if (y1 - k >= y0) put(x, y1 - k); }
		for (int y = y0; y <= y1; y++) { if (x0 + k <= x1) put(x0 + k, y); if (x1 - k >= x0) put(x1 - k, y); }
	}
}

void fillRect(ofPixels & p, int x0, int y0, int x1, int y1, const unsigned char c[3]) {
	const int W = static_cast<int>(p.getWidth()), H = static_cast<int>(p.getHeight());
	unsigned char * d = p.getData();
	for (int y = std::max(0, y0); y <= std::min(H - 1, y1); y++)
		for (int x = std::max(0, x0); x <= std::min(W - 1, x1); x++) {
			unsigned char * q = d + (static_cast<size_t>(y) * W + x) * 3;
			q[0] = c[0]; q[1] = c[1]; q[2] = c[2];
		}
}


// Minimal 5x7 bitmap font so previews can be labelled without freetype/drawtext.
const unsigned char * glyph(char ch) {
	static const struct { char c; unsigned char r[7]; } T[] = {
		{ 'A', { 0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 } }, { 'B', { 0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E } },
		{ 'C', { 0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E } }, { 'D', { 0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E } },
		{ 'E', { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F } }, { 'F', { 0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10 } },
		{ 'G', { 0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F } }, { 'H', { 0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11 } },
		{ 'I', { 0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E } }, { 'J', { 0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C } },
		{ 'K', { 0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11 } }, { 'L', { 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F } },
		{ 'M', { 0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11 } }, { 'N', { 0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11 } },
		{ 'O', { 0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E } }, { 'P', { 0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10 } },
		{ 'Q', { 0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D } }, { 'R', { 0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11 } },
		{ 'S', { 0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E } }, { 'T', { 0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04 } },
		{ 'U', { 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E } }, { 'V', { 0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04 } },
		{ 'W', { 0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A } }, { 'X', { 0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11 } },
		{ 'Y', { 0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04 } }, { 'Z', { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F } },
		{ '0', { 0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E } }, { '1', { 0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E } },
		{ '2', { 0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F } }, { '3', { 0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E } },
		{ '4', { 0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02 } }, { '5', { 0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E } },
		{ '6', { 0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E } }, { '7', { 0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08 } },
		{ '8', { 0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E } }, { '9', { 0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C } },
		{ '-', { 0, 0, 0, 0x1F, 0, 0, 0 } }, { '.', { 0, 0, 0, 0, 0, 0x0C, 0x0C } }, { ':', { 0, 0x0C, 0x0C, 0, 0x0C, 0x0C, 0 } },
		{ '_', { 0, 0, 0, 0, 0, 0, 0x1F } }, { '=', { 0, 0, 0x1F, 0, 0x1F, 0, 0 } }, { '/', { 0x01, 0x02, 0x02, 0x04, 0x08, 0x08, 0x10 } },
	};
	static const unsigned char blank[7] = { 0, 0, 0, 0, 0, 0, 0 };
	ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
	for (const auto & g : T)
		if (g.c == ch) return g.r;
	return blank;
}

void drawLabel(ofPixels & p, int x, int y, const std::string & text, int scale) {
	const unsigned char dark[3] = { 15, 15, 15 }, fg[3] = { 255, 255, 255 };
	fillRect(p, x - scale, y - scale, x + static_cast<int>(text.size()) * 6 * scale, y + 7 * scale, dark);
	for (size_t i = 0; i < text.size(); i++) {
		const unsigned char * g = glyph(text[i]);
		for (int r = 0; r < 7; r++)
			for (int c = 0; c < 5; c++)
				if (g[r] & (1 << (4 - c)))
					fillRect(p, x + static_cast<int>(i) * 6 * scale + c * scale, y + r * scale,
						x + static_cast<int>(i) * 6 * scale + c * scale + scale - 1, y + r * scale + scale - 1, fg);
	}
}

// Replays the clip with `dc` and writes an H.264 preview with the detector's raw detections (thin
// white boxes), the tracker's regions (thick coloured boxes, one colour per track id) and a row of
// squares at the top-left, one per live track, as a count readout. Frames are decoded a second time
// in lock-step so the overlay is drawn on the full-resolution picture.
int renderPreview(const Args & args, const VideoInfo & vi, const std::vector<ofPixels> & frames, const BlobDetector::Config & dc,
	std::string & err) {
	std::signal(SIGPIPE, SIG_IGN);
	std::string dec = "ffmpeg -nostdin -v error -i " + shellQuote(args.video) + " -an -sn -fps_mode passthrough -f rawvideo -pix_fmt rgb24 - 2>/dev/null";
	FILE * in = popen(dec.c_str(), "r");
	if (!in) { err = "cannot start ffmpeg decoder"; return 5; }
	char fps[32];
	std::snprintf(fps, sizeof(fps), "%g", args.renderOutFps);
	std::string enc = "ffmpeg -nostdin -y -v error -f rawvideo -pix_fmt rgb24 -s " + std::to_string(vi.width) + "x" + std::to_string(vi.height)
		+ " -r " + fps + " -i - -an -c:v libx264 -preset veryfast -crf 20 -pix_fmt yuv420p -movflags +faststart " + shellQuote(args.render) + " 2>/dev/null";
	FILE * outp = popen(enc.c_str(), "w");
	if (!outp) { pclose(in); err = "cannot start ffmpeg encoder"; return 5; }

	const size_t frameBytes = static_cast<size_t>(vi.width) * vi.height * 3;
	ofPixels full;
	full.allocate(vi.width, vi.height, OF_PIXELS_RGB);
	long long loaded = -1;
	const long long step = std::max(1LL, std::llround(args.renderFps / args.renderOutFps));
	bool writeFailed = false;

	TickHook hook = [&](long long tick, long long fi, const std::vector<VideoRegion> & regions, const std::vector<BlobDetection> & dets) {
		if (tick % step != 0 || writeFailed) return;
		while (loaded < fi) {
			if (std::fread(full.getData(), 1, frameBytes, in) != frameBytes) break;
			loaded++;
		}
		ofPixels img = full;
		const unsigned char white[3] = { 235, 235, 235 };
		for (const BlobDetection & d : dets) {
			const ofRectangle & b = d.normalizedBounds;
			drawRect(img, static_cast<int>(b.x * vi.width), static_cast<int>(b.y * vi.height),
				static_cast<int>((b.x + b.width) * vi.width), static_cast<int>((b.y + b.height) * vi.height), white, 1);
		}
		for (const VideoRegion & r : regions) {
			const ofRectangle & b = r.smoothedNormalizedBounds;
			ofColor col = ofColor::fromHsb(static_cast<float>((r.id * 47) % 256), 230.0f, 255.0f);
			const unsigned char c[3] = { col.r, col.g, col.b };
			drawRect(img, static_cast<int>(b.x * vi.width), static_cast<int>(b.y * vi.height),
				static_cast<int>((b.x + b.width) * vi.width), static_cast<int>((b.y + b.height) * vi.height), c, r.missingSeconds > 0.0f ? 1 : 3);
		}
		const unsigned char dark[3] = { 20, 20, 20 }, lit[3] = { 255, 220, 0 };
		fillRect(img, 4, 4, 4 + 8 * 40 + 4, 18, dark);
		for (int i = 0; i < std::min<int>(40, static_cast<int>(regions.size())); i++) fillRect(img, 8 + i * 8, 7, 8 + i * 8 + 5, 15, lit);
		if (!args.label.empty()) drawLabel(img, 8, vi.height - 8 - 7 * 3, args.label, 3);
		if (std::fwrite(img.getData(), 1, frameBytes, outp) != frameBytes) writeFailed = true;
	};
	bool ok = false;
	evaluate(args, vi, frames, dc, "", err, ok, hook);
	pclose(in);
	int rc = pclose(outp);
	if (!ok) return 7;
	if (writeFailed || rc != 0) { err = "preview encoder failed"; return 5; }
	return 0;
}

json describeDetector(const BlobDetector::Config & dc) {
	json cfg;
	cfg["threshold"] = dc.threshold;
	cfg["minBlobAreaNormalized"] = blobdetectionprofile::tidy(dc.minBlobAreaNormalized);
	cfg["maxBlobAreaNormalized"] = blobdetectionprofile::tidy(dc.maxBlobAreaNormalized);
	cfg["erodeIterations"] = dc.erodeIterations;
	cfg["dilateIterations"] = dc.dilateIterations;
	cfg["maxBlobs"] = dc.maxBlobs;
	cfg["processEveryNFrames"] = dc.processEveryNFrames;
	cfg["analysis"] = std::to_string(dc.analysisWidth) + "x" + std::to_string(dc.analysisHeight);
	return cfg;
}

// Returns 0 on success; non-zero is a technical failure (never a judgement of
// the clip's content).
// --search: what the device does, offline. One search trial per loop of the first `window` seconds of the clip, each trial
// scored with the shared meter/score/search headers; then the winner is re-scored over the WHOLE clip and compared with
// the production default, so the quality of a short on-device search can be judged against the full-clip scoring.
int searchReplay(const Args & args, const VideoInfo & vi, const std::vector<ofPixels> & frames, json & out, std::string & err) {
	blobcal::Envelope env;
	{
		std::ifstream in(args.search);
		if (!env.load(json::parse(in, nullptr, false))) { err = "cannot read the corpus reference: " + args.search; return 8; }
	}
	std::vector<double> activity;
	{
		std::ifstream in(args.activity);
		json doc = json::parse(in, nullptr, false);
		const std::string name = args.video.substr(args.video.find_last_of('/') + 1);
		if (doc.is_discarded() || !doc.contains("clips") || !doc["clips"].contains(name)) { err = "no clip-activity entry for " + name; return 9; }
		activity = doc["clips"][name]["raw"].get<std::vector<double>>();
	}
	auto toConfig = [](const blobcal::Candidate & c) {
		BlobDetector::Config dc;
		dc.threshold = c.threshold;
		dc.minBlobAreaNormalized = static_cast<float>(c.minBlobAreaNormalized);
		dc.maxBlobAreaNormalized = static_cast<float>(c.maxBlobAreaNormalized);
		dc.erodeIterations = c.erodeIterations;
		dc.dilateIterations = c.dilateIterations;
		return dc;
	};
	auto candJson = [](const blobcal::Candidate & c) {
		return json { { "threshold", c.threshold }, { "dilateIterations", c.dilateIterations }, { "erodeIterations", c.erodeIterations },
			{ "minBlobAreaNormalized", c.minBlobAreaNormalized }, { "maxBlobAreaNormalized", c.maxBlobAreaNormalized } };
	};
	VideoInfo wvi = vi;
	wvi.durationSeconds = std::min(vi.durationSeconds, args.window);
	const int windowBins = static_cast<int>(std::floor(wvi.durationSeconds * 10.0));
	bool ok = false;
	blobcal::Search search(args.budget);
	json trials = json::array();
	while (!search.settled()) {
		const blobcal::Candidate c = search.next();
		blobcal::Metrics m;
		evaluate(args, wvi, frames, toConfig(c), "", err, ok, TickHook(), &m);
		if (!ok) return 7;
		const blobcal::Summary su = blobcal::summarise(m, activity, windowBins);
		const blobcal::Score sc = blobcal::score(su, env);
		search.report(sc, su);
		trials.push_back({ { "candidate", candJson(c) }, { "windowScore", sc.total }, { "inRange", sc.inRange() },
			{ "confidence", blobcal::confidence(sc) } });
	}
	auto fullScore = [&](const blobcal::Candidate & c) {
		blobcal::Metrics m;
		bool fok = false;
		std::string ferr;
		evaluate(args, vi, frames, toConfig(c), "", ferr, fok, TickHook(), &m);
		const blobcal::Score sc = blobcal::score(blobcal::summarise(m, activity), env);
		return json { { "score", sc.total }, { "confidence", blobcal::confidence(sc) }, { "inRange", sc.inRange() } };
	};
	json s;
	s["windowSeconds"] = wvi.durationSeconds;
	s["trials"] = trials;
	s["trialCount"] = search.trialsDone();
	s["settledInRange"] = search.settledInRange();
	s["best"] = candJson(search.best());
	s["bestFullClip"] = fullScore(search.best());
	s["defaultFullClip"] = fullScore(blobcal::Candidate());
	out["search"] = s;
	return 0;
}

int replay(const Args & args, json & out, std::string & err) {
	VideoInfo vi;
	if (!probe(args.video, vi, err)) return 2;

	BlobDetector::Config base; // production defaults
	std::string mediaId, profileSource = "defaults";
	if (!args.rel.empty()) mediaId = MediaCatalog::synthesizeMediaId(args.rel);
	if (!args.profiles.empty() && !mediaId.empty()) {
		BlobDetectionProfileStore store;
		auto st = store.load(args.profiles);
		if (st == BlobDetectionProfileStore::LoadStatus::Invalid) {
			err = "profile file rejected: " + args.profiles;
			return 3;
		}
		if (const BlobDetectionProfile * p = store.find(mediaId)) {
			blobdetectionprofile::applyTo(base, *p);
			profileSource = "stored profile";
		}
	}

	// Cached frames require the detector's grid; --direct feeds full frames.
	Clip clip;
	std::vector<ofPixels> full;
	if (!decodeClip(args, vi, base.analysisWidth, base.analysisHeight, args.direct, clip, &full, err)) return 5;
	const std::vector<ofPixels> & frames = args.direct ? full : clip.sampled;

	BlobTracker::Config tc;
	json tcfg = { { "maxAssociationDistanceNormalized", tc.maxAssociationDistanceNormalized }, { "minIoU", tc.minIoU },
		{ "maxMissingSeconds", tc.maxMissingSeconds }, { "positionSmoothing", tc.positionSmoothing },
		{ "sizeSmoothing", tc.sizeSmoothing } };
	out["video"] = args.video;
	out["mediaId"] = mediaId.empty() ? json(nullptr) : json(mediaId);
	out["videoInfo"] = { { "width", vi.width }, { "height", vi.height }, { "fps", vi.fps },
		{ "durationSeconds", vi.durationSeconds }, { "pixFmt", vi.pixFmt }, { "decodedFrames", frames.size() } };
	out["replay"] = { { "renderFps", args.renderFps }, { "loops", args.loops }, { "dt", 1.0 / args.renderFps },
		{ "frameSource", args.direct ? "full-frames" : "analysis-grid-sampled" } };
	out["trackerConfig"] = tcfg;

	bool ok = false;
	if (!args.search.empty()) return searchReplay(args, vi, frames, out, err);
	if (!args.candidates.empty()) {
		// Batch mode: every candidate starts from the production defaults (NOT the
		// stored profile) so results never depend on the clip's current preset.
		std::ifstream in(args.candidates);
		json list = json::parse(in, nullptr, false);
		if (list.is_discarded() || !list.is_array()) { err = "candidates file is not a JSON array: " + args.candidates; return 6; }
		json results = json::array();
		for (const json & c : list) {
			BlobDetector::Config dc;
			if (c.contains("threshold")) dc.threshold = c["threshold"].get<int>();
			if (c.contains("minBlobAreaNormalized")) dc.minBlobAreaNormalized = c["minBlobAreaNormalized"].get<float>();
			if (c.contains("maxBlobAreaNormalized")) dc.maxBlobAreaNormalized = c["maxBlobAreaNormalized"].get<float>();
			if (c.contains("erodeIterations")) dc.erodeIterations = c["erodeIterations"].get<int>();
			if (c.contains("dilateIterations")) dc.dilateIterations = c["dilateIterations"].get<int>();
			json m = evaluate(args, vi, frames, dc, "", err, ok);
			if (!ok) return 7;
			json r;
			r["id"] = c.contains("id") ? c["id"] : json(nullptr);
			r["detectorConfig"] = describeDetector(dc);
			r["metrics"] = m;
			results.push_back(r);
		}
		out["results"] = results;
		return 0;
	}

	BlobDetector::Config dc = base;
	if (args.threshold) { dc.threshold = *args.threshold; profileSource += "+override"; }
	if (args.erode) { dc.erodeIterations = *args.erode; profileSource += "+override"; }
	if (args.dilate) { dc.dilateIterations = *args.dilate; profileSource += "+override"; }
	if (args.minArea) { dc.minBlobAreaNormalized = static_cast<float>(*args.minArea); profileSource += "+override"; }
	if (args.maxArea) { dc.maxBlobAreaNormalized = static_cast<float>(*args.maxArea); profileSource += "+override"; }
	json cfg = describeDetector(dc);
	cfg["source"] = profileSource;
	out["detectorConfig"] = cfg;
	if (!args.render.empty()) {
		int rc = renderPreview(args, vi, frames, dc, err);
		out["rendered"] = args.render;
		return rc;
	}
	out["metrics"] = evaluate(args, vi, frames, dc, args.trace, err, ok);
	return ok ? 0 : 7;
}

} // namespace

class RunnerApp : public ofBaseApp {
public:
	explicit RunnerApp(Args a)
		: args(std::move(a)) { }
	void setup() override {
		ofSetLogLevel(OF_LOG_WARNING);
		json out;
		std::string err;
		int rc = replay(args, out, err);
		if (rc != 0) {
			std::fprintf(stderr, "blob_calibration_runner: %s\n", err.c_str());
		} else {
			std::printf("%s\n", out.dump(2).c_str());
		}
		std::fflush(stdout);
		std::fflush(stderr);
		// _Exit, not exit: results are already flushed, and running openFrameworks'
		// static destructors / atexit handlers from inside the GLFW loop is
		// pointless for a one-shot tool and a possible source of teardown crashes.
		std::_Exit(rc);
	}
	void update() override { }
	void draw() override { }

private:
	Args args;
};

int main(int argc, char ** argv) {
	Args a;
	std::string err;
	if (!parseArgs(argc, argv, a, err)) {
		std::fprintf(stderr, "blob_calibration_runner: %s\n", err.c_str());
		return 1;
	}
	// openFrameworks moves the working directory to bin/data at startup, so
	// resolve every user-supplied path against the launch directory first.
	for (std::string * p : { &a.video, &a.profiles, &a.trace, &a.candidates, &a.render }) {
		if (p->empty()) continue;
		char buf[PATH_MAX];
		if (p == &a.trace || p == &a.render) { // may not exist yet
			if ((*p)[0] != '/' && getcwd(buf, sizeof(buf))) *p = std::string(buf) + "/" + *p;
		} else if (realpath(p->c_str(), buf)) {
			*p = buf;
		}
	}
	ofGLFWWindowSettings settings;
	settings.setSize(64, 64);
	settings.visible = false;
	ofCreateWindow(settings);
	return ofRunApp(new RunnerApp(a));
}
