#include "MediaImportScreenView.h"

#include "ofGraphics.h"
#include "ofUtils.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {
using namespace mediaimport;

void text(const std::string& s, float x, float y, float scale = 1.4f) {
	ofPushMatrix();
	ofTranslate(x, y);
	ofScale(scale, scale);
	ofDrawBitmapString(s, 0, 8);
	ofPopMatrix();
}
std::string fit(const std::string& s, size_t n) { return s.size() <= n ? s : s.substr(0, n >= 2 ? n - 2 : 0) + ".."; }
std::string bytesText(double b) {
	char buf[32];
	if (b >= 1e9) std::snprintf(buf, sizeof(buf), "%.2f GB", b / 1e9);
	else if (b < 1e6) std::snprintf(buf, sizeof(buf), "%.0f KB", b / 1e3);
	else std::snprintf(buf, sizeof(buf), "%.1f MB", b / 1e6);
	return buf;
}
std::string durText(double s) {
	char buf[24];
	std::snprintf(buf, sizeof(buf), "%d:%02d", int(s) / 60, int(s) % 60);
	return buf;
}
void bar(float x, float y, float w, float h, double frac, bool indeterminate) {
	ofNoFill(); ofSetLineWidth(1.5f); ofSetColor(190, 184, 160); ofDrawRectangle(x, y, w, h);
	ofFill(); ofSetColor(120, 200, 150);
	if (indeterminate) {
		const float seg = w * 0.28f, t = std::fmod(ofGetElapsedTimef() * 0.6f, 1.0f);
		ofDrawRectangle(x + (w - seg) * t, y + 1, seg, h - 2);
	} else {
		ofDrawRectangle(x + 1, y + 1, std::max(0.0, std::min(1.0, frac)) * (w - 2), h - 2);
	}
}
void button(const std::string& label, float x, float y, float w, bool focused, bool enabled, bool danger = false) {
	ofFill();
	ofSetColor(focused ? (danger ? 90 : 38) : 20, focused ? (danger ? 36 : 56) : 24, focused ? (danger ? 36 : 38) : 20, 255);
	ofDrawRectangle(x, y, w, 40);
	ofNoFill(); ofSetLineWidth(focused ? 3.0f : 1.5f);
	ofSetColor(focused ? 255 : 190, focused ? 245 : 184, focused ? 200 : 160, enabled ? 255 : 120);
	ofDrawRectangle(x, y, w, 40);
	ofSetColor(235, 230, 205, enabled ? 255 : 110);
	text((focused ? "> " : "  ") + label, x + 12, y + 12, 1.5f);
}

std::string itemLabel(const Item& it, const Status& s) {
	switch (it.kind) {
		case Item::Kind::Device:
			for (const Device& d : s.devices) if (d.id == it.id) return std::string(d.id == s.deviceId ? "[*] " : "[ ] ") + fit(d.label, 28) + (d.size > 0 ? "   " + bytesText(d.size) : "") + (d.fs.empty() ? "" : "   " + d.fs);
			return it.id;
		case Item::Kind::File:
			for (const File& f : s.files) if (f.id == it.id) {
				std::string r = std::string(f.selected ? "[x] " : "[ ] ") + fit(f.name, 30) + "  " + bytesText(f.size);
				if (f.probe.present && !f.probe.bad) { char b[64]; std::snprintf(b, sizeof(b), "  %dx%d  %s", f.probe.w, f.probe.h, durText(f.probe.dur).c_str()); r += b; }
				else if (f.probe.bad) r += "  (unreadable)";
				if (!f.note.empty()) r += "  - " + f.note;
				return r;
			}
			return it.id;
		case Item::Kind::SelectToggle: {
			bool all = !s.files.empty();
			for (const File& f : s.files) all = all && f.selected;
			return all ? "SELECT NONE" : "SELECT ALL";
		}
		case Item::Kind::Copy: {
			char b[96];
			std::snprintf(b, sizeof(b), "COPY & IMPORT  (%d selected, %s)", s.totals.selected, bytesText(s.totals.copyBytes).c_str());
			return b;
		}
		case Item::Kind::ProcessNow: {
			char b[96];
			std::snprintf(b, sizeof(b), "PROCESS %d STAGED CLIP%s NOW", s.stagedCount, s.stagedCount == 1 ? "" : "S");
			return b;
		}
		case Item::Kind::Retry:
			for (const Job& j : s.jobs) if (j.id == it.id) return "RETRY " + fit(j.name, 30);
			return "RETRY";
		case Item::Kind::Eject: return "EJECT DRIVE";
		case Item::Kind::Cancel: return "CANCEL";
		case Item::Kind::Exit: return "EXIT";
	}
	return "";
}

void drawJobs(const Status& s, float x, float y, float w, float rowH, int maxRows) {
	int shown = 0;
	for (const Job& j : s.jobs) {
		if (shown >= maxRows) break;
		const bool done = j.state == "Installed", bad = j.state == "Failed", skipped = j.state == "Cancelled";
		ofSetColor(done ? ofColor(150, 230, 170) : bad ? ofColor(255, 140, 130) : skipped ? ofColor(190, 184, 160) : ofColor(235, 230, 205));
		std::string line = fit(j.name.empty() ? j.id : j.name, 34) + "   " + j.state;
		if (j.state == "Installed") line += "  as " + fit(j.mediaName, 28);
		text(line, x, y, 1.4f);
		ofSetColor(190, 184, 160);
		std::string sub;
		if (j.state == "Copying") sub = bytesText(j.bytesCopied) + " of " + bytesText(j.size);
		else if (j.stage.present) sub = j.stage.label + "  (step " + std::to_string(j.stage.index) + " of " + std::to_string(j.stage.count) + ")";
		else if (!j.error.empty()) sub = fit(j.error, int(w / 11));
		else if (j.state == "Staged" || j.state == "AwaitingResume") sub = "Copied and verified. Waiting to be processed.";
		text(sub, x, y + 22, 1.2f);
		if (j.state == "Copying") bar(x + w - 260, y + 2, 250, 14, j.size > 0 ? j.bytesCopied / j.size : 0, false);
		else if (j.stage.present) bar(x + w - 260, y + 2, 250, 14, 0, true);   // optimizer work has no honest percentage
		y += rowH;
		++shown;
	}
}
} // namespace

void drawMediaImportScreen(const Model& model, const Status& st, bool processRunning, bool everStarted, bool maintenance) {
	ofPushStyle();
	ofEnableAlphaBlending();
	ofFill();
	ofSetColor(10, 12, 10, 252);
	ofDrawRectangle(0, 0, 1280, 720);
	ofNoFill(); ofSetLineWidth(2.0f); ofSetColor(225, 218, 190);
	ofDrawRectangle(16, 16, 1248, 688);

	ofSetColor(235, 230, 205);
	text("MEDIA MANAGEMENT  /  IMPORT MEDIA", 40, 30, 2.0f);
	text(maintenance ? "MAINTENANCE: the experience is stopped while clips are processed. It restarts by itself when you exit."
					 : "Copy videos from a USB drive or SD card. The experience keeps playing; processing starts only when you choose it.",
		40, 66, 1.2f);

	const std::string head = Model::headline(st, processRunning, everStarted);
	ofSetColor(head == "Error" ? ofColor(255, 140, 130) : ofColor(150, 230, 170));
	text(head, 40, 92, 1.6f);
	ofSetColor(235, 230, 205);
	text(fit(!st.valid ? "Starting the import service ..." : (head == "Error" && st.message.empty() ? "The import service stopped. Exit and try again." : st.message), 100), 190, 94, 1.3f);

	const std::vector<Item> items = Model::items(st);
	const bool jobsFocus = st.state == "Copying" || st.state == "Processing" || st.phase == "process";

	if (jobsFocus) {
		drawJobs(st, 48, 130, 1180, 56, 9);
		if (st.jobs.empty()) { ofSetColor(190, 184, 160); text(maintenance ? "No staged clips to process." : "Nothing here yet.", 48, 140, 1.4f); }
		if (st.state == "Copying" && st.batchBytes > 0) {
			ofSetColor(235, 230, 205);
			text("Total: " + bytesText(st.batchCopied) + " of " + bytesText(st.batchBytes) + "   Keep the drive connected.", 48, 600, 1.4f);
		}
		if (st.phase == "process" && st.state == "Done") {
			int ok = 0, bad = 0;
			for (const Job& j : st.jobs) { ok += j.state == "Installed"; bad += j.state == "Failed"; }
			ofSetColor(255, 245, 200);
			text(std::to_string(ok) + " installed, " + std::to_string(bad) + " failed. Exit to restart the experience with the new clips.", 48, 600, 1.4f);
		}
	} else {
		// interactive list (left) with a window that keeps the cursor visible
		const int maxRows = 13, n = int(items.size());
		const int start = std::max(0, std::min(model.focus() - maxRows / 2, std::max(0, n - maxRows)));
		float y = 130;
		if (st.devices.empty()) { ofSetColor(190, 184, 160); text("No drive detected. Insert a USB drive or SD card.", 48, y, 1.5f); y += 34; }
		for (int i = start; i < n && i < start + maxRows; ++i) {
			const Item& it = items[size_t(i)];
			const bool f = i == model.focus() && model.phase() == Phase::Normal;
			const bool wide = it.kind == Item::Kind::Copy || it.kind == Item::Kind::ProcessNow || it.kind == Item::Kind::Exit || it.kind == Item::Kind::Eject || it.kind == Item::Kind::SelectToggle;
			if (wide) button(itemLabel(it, st), 48, y, 700, f, it.enabled);
			else {
				if (f) { ofNoFill(); ofSetLineWidth(2.5f); ofSetColor(255, 245, 200); ofDrawRectangle(44, y - 4, 712, 30); }
				ofSetColor(it.enabled ? ofColor(235, 230, 205) : ofColor(130, 128, 115));
				text((f ? "> " : "  ") + itemLabel(it, st), 52, y, 1.4f);
			}
			y += wide ? 48 : 30;
		}
		// right: storage + results
		ofSetColor(190, 184, 160);
		text("Storage on this device", 800, 130, 1.3f);
		ofSetColor(235, 230, 205);
		text("Selected: " + std::to_string(st.totals.selected) + " video" + (st.totals.selected == 1 ? "" : "s"), 800, 156, 1.3f);
		text("To copy:  " + bytesText(st.totals.copyBytes), 800, 178, 1.3f);
		text("Needed to process: about " + bytesText(st.totals.footprintBytes), 800, 200, 1.3f);
		ofSetColor(st.totals.enough ? ofColor(235, 230, 205) : ofColor(255, 140, 130));
		text("Free: " + bytesText(st.totals.freeBytes) + (st.totals.enough ? "" : "  (not enough)"), 800, 222, 1.3f);
		if (!st.jobs.empty()) { ofSetColor(190, 184, 160); text("Copied / status", 800, 262, 1.3f); drawJobs(st, 800, 290, 440, 50, 6); }
		if (st.safeOk) {
			ofFill(); ofSetColor(20, 52, 30); ofDrawRectangle(800, 600, 440, 60);
			ofNoFill(); ofSetColor(150, 230, 170); ofDrawRectangle(800, 600, 440, 60);
			ofSetColor(190, 255, 205);
			text("SAFE TO REMOVE THE DRIVE", 812, 610, 1.5f);
			text(fit(st.safeReason, 70), 812, 636, 1.0f);
		}
	}

	if (jobsFocus) {   // buttons along the bottom
		float x = 48;
		for (int i = 0; i < int(items.size()); ++i) {
			const bool f = i == model.focus() && model.phase() == Phase::Normal;
			button(itemLabel(items[size_t(i)], st), x, 640, 280, f, items[size_t(i)].enabled, items[size_t(i)].kind == Item::Kind::Cancel);
			x += 296;
		}
	}
	ofSetColor(190, 184, 160);
	text(model.phase() == Phase::Confirming || model.phase() == Phase::ConfirmingProcess ? "Left/Right: choose     OK: confirm     Back: stay"
		: "Up/Down: move     OK: choose     Back: exit (asks first while copying or processing)", 48, 690, 1.1f);

	if (model.phase() == Phase::ConfirmingProcess) {
		ofFill(); ofSetColor(0, 0, 0, 215); ofDrawRectangle(0, 0, 1280, 720);
		ofSetColor(18, 22, 18, 255); ofDrawRectangle(240, 220, 800, 270);
		ofNoFill(); ofSetLineWidth(3.0f); ofSetColor(255, 245, 200); ofDrawRectangle(240, 220, 800, 270);
		ofSetColor(235, 230, 205);
		text("Process the copied clips now?", 270, 244, 2.0f);
		text("The experience STOPS while the clips are converted and tuned (a few minutes per clip).", 270, 290, 1.3f);
		text("It restarts by itself afterwards. Cancelling later keeps clips that are already installed.", 270, 312, 1.3f);
		button("NOT NOW", 270, 400, 340, model.choice() == 0, true);
		button("PROCESS NOW", 640, 400, 380, model.choice() == 1, true, true);
	}
	if (model.phase() == Phase::Confirming) {
		ofFill(); ofSetColor(0, 0, 0, 215); ofDrawRectangle(0, 0, 1280, 720);
		ofSetColor(18, 22, 18, 255); ofDrawRectangle(240, 220, 800, 270);
		ofNoFill(); ofSetLineWidth(3.0f); ofSetColor(255, 245, 200); ofDrawRectangle(240, 220, 800, 270);
		ofSetColor(235, 230, 205);
		text("Work is in progress.", 270, 244, 2.0f);
		text("Cancelling removes unfinished copies and processing. Clips already installed are kept.", 270, 290, 1.3f);
		text("The drive itself is never modified.", 270, 312, 1.3f);
		button("STAY", 270, 400, 340, model.choice() == 0, true);
		button("CANCEL & DISCARD", 640, 400, 380, model.choice() == 1, true, true);
	}
	ofPopStyle();
}
