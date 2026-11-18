#pragma once

// Shared by the experience (in-process portal, dev) and the maintenance shell (supervised, production):
// where the portal script and state live, whether the tools exist, and the portal's launch Config.

#include "MediaPortalSession.h"

#include "ofUtils.h"

#include <unistd.h>

#include <sys/stat.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

namespace portallaunch {

// Process exit codes shared with tools/supervisor/ecopunk_supervisor.sh.
constexpr int kExitEnterMaintenance = 75;   // experience -> "stop me, run the maintenance shell, then start me again"

inline bool supervised() {
	const char* e = std::getenv("EXPERIENCE_RUNTIME_SUPERVISED");
	return e && std::string(e) == "1";
}
inline bool maintenanceRequested() {
	const char* e = std::getenv("EXPERIENCE_RUNTIME_MAINTENANCE");
	return e && std::string(e) == "1";
}

inline std::string scriptPath() {
	if (const char* e = std::getenv("EXPERIENCE_RUNTIME_PORTAL_SCRIPT")) return e;
	return ofToDataPath("../../../../tools/media-portal/portal_server.py", true);
}
inline std::string stateDir() {
	if (const char* e = std::getenv("EXPERIENCE_RUNTIME_PORTAL_STATE_DIR")) return e;
	const char* home = std::getenv("HOME");
	return std::string(home ? home : "/tmp") + "/.ecopunk-media-portal";
}
inline bool onPath(const std::string& tool) {
	const char* path = std::getenv("PATH");
	if (!path) return false;
	std::stringstream ss(path);
	std::string dir;
	while (std::getline(ss, dir, ':')) {
		if (!dir.empty() && ::access((dir + "/" + tool).c_str(), X_OK) == 0) return true;
	}
	return false;
}

// defaultPipeline: "trial" while the experience is running (never touches assets/shared),
// "publish" in the maintenance shell (the experience is stopped and is restarted afterwards).
inline mediaportal::Config makeConfig(const std::string& defaultPipeline) {
	mediaportal::Config cfg;
	cfg.script = scriptPath();
	cfg.stateDir = stateDir();
	if (const char* p = std::getenv("EXPERIENCE_RUNTIME_PORTAL_PORT")) cfg.port = std::atoi(p);
	if (const char* h = std::getenv("EXPERIENCE_RUNTIME_PORTAL_HOST_IP")) cfg.hostIp = h; // test/dev override of the displayed address
	std::string mode = defaultPipeline;
	if (const char* m = std::getenv("EXPERIENCE_RUNTIME_PORTAL_PIPELINE")) mode = m;
	if (mode != "off" && mode != "trial" && mode != "publish") mode = defaultPipeline;
	cfg.extra = "--pipeline " + mode;
	return cfg;
}

// ---- media import (USB / SD) ------------------------------------------------------------------------------
inline std::string importScriptPath() {
	if (const char* e = std::getenv("EXPERIENCE_RUNTIME_IMPORT_SCRIPT")) return e;
	return ofToDataPath("../../../../tools/media-import/import_service.py", true);
}
inline std::string importStateDir() {
	if (const char* e = std::getenv("EXPERIENCE_RUNTIME_IMPORT_STATE_DIR")) return e;
	const char* home = std::getenv("HOME");
	return std::string(home ? home : "/tmp") + "/.ecopunk-media-import";
}
// mode "browse": next to the experience (list + copy only). "process": in the maintenance shell (publishes).
inline mediaportal::Config makeImportConfig(const std::string& mode) {
	mediaportal::Config cfg;
	cfg.script = importScriptPath();
	cfg.stateDir = importStateDir();
	cfg.port = -1;                                   // no listener: this service only talks through files
	cfg.extra = "--mode " + mode;
	if (const char* r = std::getenv("EXPERIENCE_RUNTIME_IMPORT_ROOT")) cfg.extra += std::string(" --source-dir ") + r;   // dev/CI: folders as drives
	std::string pipeline = "publish";
	if (const char* p = std::getenv("EXPERIENCE_RUNTIME_IMPORT_PIPELINE")) pipeline = p;
	if (pipeline != "trial") pipeline = "publish";
	cfg.extra += " --pipeline " + pipeline;
	return cfg;
}

// The experience asks the supervisor for a maintenance run by exiting kExitEnterMaintenance; WHICH maintenance is
// recorded in this one-line marker file (read and removed by MaintenanceApp; absent = the upload portal).
inline std::string markerPath() { return importStateDir() + "/maintenance-request"; }
inline bool writeMarker(const std::string& what) {
	::mkdir(importStateDir().c_str(), 0700);
	const std::string tmp = markerPath() + ".tmp";
	{ std::ofstream f(tmp, std::ios::trunc); f << what; if (!f) return false; }
	return std::rename(tmp.c_str(), markerPath().c_str()) == 0;
}
inline std::string takeMarker() {
	std::string what;
	{ std::ifstream f(markerPath()); std::getline(f, what); }
	::unlink(markerPath().c_str());
	return what;
}

} // namespace portallaunch
