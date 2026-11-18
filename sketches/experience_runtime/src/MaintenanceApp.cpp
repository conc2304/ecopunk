#include "MaintenanceApp.h"

#include "MediaImportScreenView.h"
#include "MediaPortalLaunch.h"
#include "MediaUploadScreenView.h"

#include <algorithm>
#include <chrono>
#include <filesystem>

namespace {
double steady() {
	using namespace std::chrono;
	return duration_cast<duration<double>>(steady_clock::now().time_since_epoch()).count();
}
} // namespace

void MaintenanceApp::setup() {
	ofSetFrameRate(30);   // nothing animates here; keep the CPU for the processing job
	ofSetVerticalSync(true);
	importMode_ = portallaunch::takeMarker() == "import";
	std::string err;
	if (importMode_) {
		const mediaportal::Config cfg = portallaunch::makeImportConfig("process");
		if (!std::filesystem::exists(cfg.script)) err = "Import service not found: " + cfg.script;
		else if (!portallaunch::onPath("python3")) err = "python3 is not installed on this device.";
		else if (!portallaunch::onPath("ffprobe")) err = "ffprobe is not installed (needed to check videos).";
		everStarted_ = err.empty() && portal_.start(cfg, err);
		if (!everStarted_) {
			importStatus_.valid = true; importStatus_.state = "Error"; importStatus_.phase = "process"; importStatus_.message = err;
			ofLogError("Maintenance") << err;
		} else {
			ofLogNotice("Maintenance") << "maintenance shell up (import); service pid " << portal_.pid() << ", state dir " << cfg.stateDir;
		}
		importScreen_.open();
	} else {
		const mediaportal::Config cfg = portallaunch::makeConfig("publish");
		if (!std::filesystem::exists(cfg.script)) err = "Upload service not found: " + cfg.script;
		else if (!portallaunch::onPath("python3")) err = "python3 is not installed on this device.";
		else if (!portallaunch::onPath("ffprobe")) err = "ffprobe is not installed (needed to check uploaded videos).";
		everStarted_ = err.empty() && portal_.start(cfg, err);
		if (!everStarted_) {
			startFailure_.valid = true; startFailure_.state = "Error"; startFailure_.message = err;
			ofLogError("Maintenance") << err;
		} else {
			ofLogNotice("Maintenance") << "maintenance shell up (upload); portal pid " << portal_.pid() << ", state dir " << cfg.stateDir;
		}
		screen_.open();
	}
	lastOkAt_ = steady();
}

void MaintenanceApp::update() {
	if (finishing_) return;
	portal_.update();    // `portal_` is whichever service this shell hosts (same process-control class)
	bool closing = false;
	if (importMode_) {
		if (everStarted_ && !portal_.raw().empty()) {
			mediaimport::Status s = mediaimport::parseStatus(portal_.raw());
			if (s.valid) importStatus_ = s;
		}
		importScreen_.sync(importStatus_);
		closing = importScreen_.phase() == mediaimport::Phase::Closing;
	} else {
		screen_.sync(portal_.status());
		closing = screen_.phase() == uploadscreen::Phase::Closing;
	}
	if (closing) {
		if (!portal_.running()) {
			finish(0);
		} else if (closeRequestedAt_ >= 0.0 && steady() - closeRequestedAt_ > 20.0) {
			ofLogWarning("Maintenance") << "service did not exit within 20 s of the close request; terminating it";
			portal_.stop();
			finish(0);
		}
	} else if (everStarted_ && portal_.exited() && portal_.exitCode() == 0) {
		// The service closed itself cleanly (for example a close from the phone page): nothing is left to wait for.
		// A crashed service (non-zero) or a failed start stays on screen as an Error until the operator exits.
		finish(0);
	}
}

void MaintenanceApp::draw() {
	ofBackground(10, 12, 10);
	const float w = float(ofGetWidth()), h = float(ofGetHeight());
	const float s = std::min(w / 1280.0f, h / 720.0f);
	ofPushMatrix();
	ofTranslate((w - 1280.0f * s) * 0.5f, (h - 720.0f * s) * 0.5f);
	ofScale(s, s);
	if (importMode_) drawMediaImportScreen(importScreen_, importStatus_, portal_.running(), everStarted_, true);
	else drawMediaUploadScreen(screen_, portal_.status().valid ? portal_.status() : startFailure_, portal_.running(), everStarted_, true);
	ofPopMatrix();
	// Dev/evidence hook (same family as the other EXPERIENCE_RUNTIME_* switches): save this window's own pixels once.
	if (const char* cap = std::getenv("EXPERIENCE_RUNTIME_MAINTENANCE_CAPTURE")) {
		if (ofGetFrameNum() == 150 || ofGetFrameNum() == 450) {
			ofImage img;
			img.grabScreen(0, 0, ofGetWidth(), ofGetHeight());
			img.save(std::string(cap) + (ofGetFrameNum() == 150 ? "_a.png" : "_b.png"));
		}
	}
}

void MaintenanceApp::keyPressed(int key) {
	if (finishing_) return;
	auto d = input_.translateToDpad(key);
	if (!d) return;
	if (*d == DpadInput::Ok) {
		const double now = steady();
		if (lastOkAt_ >= 0.0 && now - lastOkAt_ < 0.25) return;
		lastOkAt_ = now;
	}
	if (importMode_) {
		const mediaimport::Action a = importScreen_.handle(*d, importStatus_);
		if (a.kind == mediaimport::Action::Kind::Send && portal_.running()) portal_.commandJson(a.json);
		else if (a.kind == mediaimport::Action::Kind::Exit) {
			if (portal_.running()) { portal_.commandJson("{\"cmd\":\"exit\"}"); closeRequestedAt_ = steady(); } else finish(0);
		} else if (a.kind == mediaimport::Action::Kind::CancelExit) {
			if (portal_.running()) { portal_.commandJson("{\"cmd\":\"cancel_exit\"}"); closeRequestedAt_ = steady(); } else finish(0);
		}
		return;
	}
	const uploadscreen::Action a = screen_.handle(*d, portal_.status().valid ? portal_.status() : startFailure_);
	if (a.kind == uploadscreen::Action::Kind::CloseSession) {
		if (portal_.running()) { portal_.command("close"); closeRequestedAt_ = steady(); }
		else finish(0);
	} else if (a.kind == uploadscreen::Action::Kind::CancelAndClose) {
		if (portal_.running()) { portal_.command("cancel_close"); closeRequestedAt_ = steady(); }
		else finish(0);
	}
}

void MaintenanceApp::finish(int code) {
	if (finishing_) return;
	finishing_ = true;
	portal_.stop();   // always reaped before the supervisor starts the experience
	ofLogNotice("Maintenance") << "leaving maintenance (exit " << code << ")";
	ofExit(code);
}

void MaintenanceApp::exit() {
	portal_.stop();
}
