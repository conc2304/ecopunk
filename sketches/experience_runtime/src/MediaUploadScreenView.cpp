#include "MediaUploadScreenView.h"

#include "ofGraphics.h"
#include "ofUtils.h"

#include <algorithm>
#include <cstdio>

namespace {

void text(const std::string& s, float x, float y, float scale = 1.6f) {
	ofPushMatrix();
	ofTranslate(x, y);
	ofScale(scale, scale);
	ofDrawBitmapString(s, 0, 8);
	ofPopMatrix();
}

std::string fit(const std::string& s, size_t maxChars) {
	return s.size() <= maxChars ? s : s.substr(0, maxChars - 2) + "..";
}

std::string megabytes(double b) {
	char buf[32];
	std::snprintf(buf, sizeof(buf), "%.1f MB", b / 1e6);
	return buf;
}

void drawQr(const std::vector<std::string>& rows, float x, float y, float side) {
	const int n = static_cast<int>(rows.size());
	const int quiet = 4;                                  // the standard quiet zone: scanners need it
	const float cell = std::floor(side / float(n + 2 * quiet));
	const float total = cell * float(n + 2 * quiet);
	ofFill();
	ofSetColor(255);
	ofDrawRectangle(x, y, total, total);
	ofSetColor(0);
	for (int r = 0; r < n; ++r)
		for (int c = 0; c < n && c < static_cast<int>(rows[size_t(r)].size()); ++c)
			if (rows[size_t(r)][size_t(c)] == '1') ofDrawRectangle(x + cell * float(c + quiet), y + cell * float(r + quiet), cell, cell);
}

void button(const std::string& label, float x, float y, float w, bool focused, bool danger = false) {
	ofFill();
	ofSetColor(focused ? (danger ? 90 : 38) : 20, focused ? (danger ? 36 : 56) : 24, focused ? (danger ? 36 : 38) : 20, 255);
	ofDrawRectangle(x, y, w, 40);
	ofNoFill();
	ofSetLineWidth(focused ? 3.0f : 1.5f);
	ofSetColor(focused ? 255 : 190, focused ? 245 : 184, focused ? 200 : 160);
	ofDrawRectangle(x, y, w, 40);
	ofSetColor(235, 230, 205);
	text((focused ? "> " : "  ") + label, x + 14, y + 12, 1.6f);
}

} // namespace

void drawMediaUploadScreen(const uploadscreen::Model& model, const mediaportal::Status& st, bool processRunning, bool everStarted, bool maintenance) {
	using uploadscreen::Phase;
	ofPushStyle();
	ofEnableAlphaBlending();
	ofFill();
	ofSetColor(10, 12, 10, 252);
	ofDrawRectangle(0, 0, 1280, 720);
	ofNoFill();
	ofSetLineWidth(2.0f);
	ofSetColor(225, 218, 190);
	ofDrawRectangle(16, 16, 1248, 688);

	ofSetColor(235, 230, 205);
	text("MEDIA MANAGEMENT  /  UPLOAD MEDIA", 40, 30, 2.0f);
	text(maintenance
		? "MAINTENANCE: the experience is stopped while media is added. It restarts by itself when you exit."
		: "Add a video from a phone or computer on the same network. The experience keeps playing; automatic cycling is paused.",
		40, 66, 1.2f);

	const std::string head = uploadscreen::Model::headline(st, processRunning, everStarted);
	const bool showLink = mediaportal::linkUsable(st) && processRunning;

	// Left: QR (only once the server has verified it is listening)
	const float qx = 48, qy = 110, qs = 440;
	if (showLink) {
		drawQr(st.qr, qx, qy, qs);
		ofSetColor(190, 184, 160);
		text("Scan with the phone camera", qx, qy + qs + 12, 1.3f);
	} else {
		ofNoFill();
		ofSetLineWidth(2.0f);
		ofSetColor(150, 146, 130);
		ofDrawRectangle(qx, qy, qs, qs);
		text(head == "Error" ? "No link available" : "Preparing the link...", qx + 100, qy + qs / 2 - 8, 1.6f);
	}

	// Right: state, link, job
	const float rx = 540;
	float y = 116;
	ofSetColor(head == "Error" ? 255 : 130, head == "Error" ? 150 : 240, head == "Error" ? 130 : 190);
	text("STATE   " + head, rx, y, 2.0f);
	y += 40;
	ofSetColor(235, 230, 205);
	std::string msg = st.message;
	if (head == "Error" && !processRunning && st.state != "Error") msg = "The upload service stopped unexpectedly.";
	text(fit(msg, 70), rx, y, 1.4f);
	y += 28;
	if (!st.hint.empty()) { ofSetColor(225, 218, 190); text(fit(st.hint, 70), rx, y, 1.3f); y += 26; }
	y += 8;

	if (showLink) {
		ofSetColor(190, 184, 160);
		text("Or open this address:", rx, y, 1.3f);
		y += 26;
		ofSetColor(255, 245, 200);
		// the same complete address that the QR encodes, split in two rows only for width
		const size_t cut = st.url.find("/?t=");
		if (cut != std::string::npos) {
			text(st.url.substr(0, cut + 1), rx, y, 1.8f);
			text(st.url.substr(cut + 1), rx, y + 30, 1.8f);
		} else {
			text(st.url, rx, y, 1.8f);
		}
		y += 76;
	}

	if (st.job.present && !st.job.mediaName.empty()) {
		const auto& j = st.job;
		ofSetColor(235, 230, 205);
		text("Media: " + fit(j.mediaName, 60), rx, y, 1.5f);
		y += 30;
		// bar: honest bytes during upload; an indeterminate sweep (no percentage) when the stage has no measurable progress
		const float bw = 640, bh = 18;
		ofNoFill();
		ofSetLineWidth(2.0f);
		ofSetColor(225, 218, 190);
		ofDrawRectangle(rx, y, bw, bh);
		ofFill();
		if (j.progress) {
			ofSetColor(130, 240, 190);
			ofDrawRectangle(rx + 2, y + 2, (bw - 4) * float(std::clamp(*j.progress, 0.0, 1.0)), bh - 4);
		} else {
			const float t = std::fmod(float(ofGetElapsedTimef()) * 0.8f, 1.0f);
			ofSetColor(130, 240, 190);
			ofDrawRectangle(rx + 2 + (bw - 4) * 0.65f * t, y + 2, (bw - 4) * 0.35f, bh - 4);
		}
		y += 30;
		ofSetColor(190, 184, 160);
		std::string line = j.stageLabel;
		if (j.stageCount > 0 && j.stageIndex > 0) line += "   (step " + std::to_string(j.stageIndex) + " of " + std::to_string(j.stageCount) + ")";
		if (j.bytesTotal > 0 && j.stageLabel == "Uploading") line += "   " + megabytes(j.bytesReceived) + " of " + megabytes(j.bytesTotal);
		text(fit(line, 78), rx, y, 1.3f);
		y += 26;
		if (j.hasProbe) {
			char b[96];
			std::snprintf(b, sizeof(b), "Video: %dx%d, %.1f s, %s", j.width, j.height, j.durationSec, j.codec.c_str());
			text(b, rx, y, 1.3f);
			y += 26;
		}
		if (st.state == "Staged") {
			ofSetColor(255, 245, 200);
			text("Staged for processing. NOT installed: it will not play in the experience yet.", rx, y, 1.3f);
		} else if (st.state == "Processed") {
			ofSetColor(255, 245, 200);
			text("Processed into the trial library. NOT installed: it will not play in the experience.", rx, y, 1.3f);
		} else if (st.state == "Installed") {
			ofSetColor(190, 255, 200);
			text("Installed. Restart the installation to load and play it.", rx, y, 1.3f);
		}
	}

	// Exit
	const bool confirming = model.phase() == Phase::Confirming;
	const bool closing = model.phase() == Phase::Closing;
	button(closing ? "CLOSING..." : "EXIT", 48, 640, 200, !confirming && !closing);
	ofSetColor(190, 184, 160);
	text(confirming ? "Left/Right: choose     OK: confirm     Back: keep processing"
		: "OK / Back: exit (asks first while a video is uploading or processing)", 270, 652, 1.2f);

	if (confirming) {
		ofFill();
		ofSetColor(0, 0, 0, 215);
		ofDrawRectangle(0, 0, 1280, 720);
		ofSetColor(18, 22, 18, 255);
		ofDrawRectangle(240, 220, 800, 270);
		ofNoFill();
		ofSetLineWidth(3.0f);
		ofSetColor(255, 245, 200);
		ofDrawRectangle(240, 220, 800, 270);
		ofSetColor(255, 245, 200);
		text("WORK IS NOT FINISHED", 272, 244, 2.0f);
		ofSetColor(235, 230, 205);
		text("A video is still being " + std::string(st.state == "Uploading" ? "uploaded." : "prepared."), 272, 292, 1.5f);
		text("Cancelling stops the work and removes the unfinished upload.", 272, 320, 1.4f);
		text("Videos already installed are never touched.", 272, 346, 1.4f);
		button("KEEP PROCESSING", 272, 410, 330, model.choice() == 0);
		button("CANCEL & DISCARD", 636, 410, 330, model.choice() == 1, true);
	}
	ofPopStyle();
}
