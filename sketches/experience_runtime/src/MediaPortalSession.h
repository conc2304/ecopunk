#pragma once

// ============================================================================
// MediaPortalSession.h — runtime side of the on-demand media upload portal
// (tools/media-portal/portal_server.py). OF-free, header-only, covered by
// test/media_portal_session_tests.cpp.
//
// The portal is a SEPARATE PROCESS (so nothing outlives a cancel inside the
// runtime). This class is the narrow control channel:
//   start()     spawns the process (fixed argv, no shell), output -> a log file
//   update()    re-reads <stateDir>/status.json — THE job record, the same one
//               the web page shows (GET /api/status) — only when it changed
//   command()   writes <stateDir>/command ("close" | "cancel" | "cancel_close")
//   stop()      SIGTERM, wait, SIGKILL fallback: the process is always reaped
// It never starts a listener itself and holds no media/catalog authority.
// ============================================================================

#include <fcntl.h>
#include <spawn.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

extern char** environ;

namespace mediaportal {

// ---- minimal JSON reader (objects, arrays, strings, numbers, true/false/null) ----
struct Json {
	enum class T { Null, Bool, Num, Str, Arr, Obj } t = T::Null;
	bool b = false;
	double n = 0;
	std::string s;
	std::vector<Json> a;
	std::map<std::string, Json> o;
	const Json* get(const std::string& k) const {
		if (t != T::Obj) return nullptr;
		auto it = o.find(k);
		return it == o.end() ? nullptr : &it->second;
	}
	std::string str(const std::string& k) const { const Json* v = get(k); return v && v->t == T::Str ? v->s : std::string(); }
	double num(const std::string& k, double d = 0) const { const Json* v = get(k); return v && v->t == T::Num ? v->n : d; }
};

class JsonParser {
public:
	explicit JsonParser(const std::string& s) : s_(s) {}
	bool parse(Json& out) {
		ws();
		if (!value(out, 0)) return false;
		ws();
		return i_ == s_.size();
	}

private:
	const std::string& s_;
	size_t i_ = 0;
	void ws() { while (i_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[i_]))) ++i_; }
	bool lit(const char* w) {
		size_t n = std::char_traits<char>::length(w);
		if (s_.compare(i_, n, w) == 0) { i_ += n; return true; }
		return false;
	}
	bool value(Json& v, int depth) {
		if (depth > 16 || i_ >= s_.size()) return false;
		char c = s_[i_];
		if (c == '{') {
			v.t = Json::T::Obj; ++i_; ws();
			if (i_ < s_.size() && s_[i_] == '}') { ++i_; return true; }
			for (;;) {
				ws();
				Json k;
				if (i_ >= s_.size() || s_[i_] != '"' || !string(k)) return false;
				ws();
				if (i_ >= s_.size() || s_[i_] != ':') return false;
				++i_; ws();
				if (!value(v.o[k.s], depth + 1)) return false;
				ws();
				if (i_ < s_.size() && s_[i_] == ',') { ++i_; continue; }
				if (i_ < s_.size() && s_[i_] == '}') { ++i_; return true; }
				return false;
			}
		}
		if (c == '[') {
			v.t = Json::T::Arr; ++i_; ws();
			if (i_ < s_.size() && s_[i_] == ']') { ++i_; return true; }
			for (;;) {
				ws();
				v.a.emplace_back();
				if (!value(v.a.back(), depth + 1)) return false;
				ws();
				if (i_ < s_.size() && s_[i_] == ',') { ++i_; continue; }
				if (i_ < s_.size() && s_[i_] == ']') { ++i_; return true; }
				return false;
			}
		}
		if (c == '"') return string(v);
		if (lit("true")) { v.t = Json::T::Bool; v.b = true; return true; }
		if (lit("false")) { v.t = Json::T::Bool; v.b = false; return true; }
		if (lit("null")) { v.t = Json::T::Null; return true; }
		char* end = nullptr;
		double d = std::strtod(s_.c_str() + i_, &end);
		if (end == s_.c_str() + i_) return false;
		v.t = Json::T::Num; v.n = d; i_ = static_cast<size_t>(end - s_.c_str());
		return true;
	}
	bool string(Json& v) {
		v.t = Json::T::Str; v.s.clear(); ++i_;
		while (i_ < s_.size()) {
			char c = s_[i_++];
			if (c == '"') return true;
			if (c != '\\') { v.s += c; continue; }
			if (i_ >= s_.size()) return false;
			char e = s_[i_++];
			switch (e) {
				case 'n': v.s += '\n'; break;
				case 't': v.s += '\t'; break;
				case 'r': v.s += '\r'; break;
				case 'b': v.s += '\b'; break;
				case 'f': v.s += '\f'; break;
				case 'u': {
					if (i_ + 4 > s_.size()) return false;
					unsigned cp = static_cast<unsigned>(std::strtoul(s_.substr(i_, 4).c_str(), nullptr, 16));
					i_ += 4;
					if (cp < 0x80) v.s += static_cast<char>(cp);
					else if (cp < 0x800) { v.s += static_cast<char>(0xC0 | (cp >> 6)); v.s += static_cast<char>(0x80 | (cp & 0x3F)); }
					else { v.s += static_cast<char>(0xE0 | (cp >> 12)); v.s += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); v.s += static_cast<char>(0x80 | (cp & 0x3F)); }
					break;
				}
				default: v.s += e; break; // \" \\ \/
			}
		}
		return false;
	}
};

// ---- the job record, as the runtime sees it ----
struct Job {
	bool present = false;
	std::string mediaName, stageLabel;
	double bytesReceived = 0, bytesTotal = 0;
	std::optional<double> progress; // empty = indeterminate (never an invented percentage)
	int stageIndex = 0, stageCount = 0;
	bool failed = false;
	bool hasProbe = false;
	int width = 0, height = 0;
	double durationSec = 0;
	std::string codec;
};

struct Status {
	bool valid = false;
	std::string state;   // Starting Recovering Ready Connected Uploading Preparing Calibrating Installing Staged Processed Installed Cancelling Cancelled Error Closed
	std::string message, url, error, hint;
	std::vector<std::string> qr; // rows of '0'/'1'
	Job job;
};

inline bool isBusyState(const std::string& s) {
	return s == "Uploading" || s == "Preparing" || s == "Calibrating" || s == "Installing" || s == "Cancelling";
}
// A link/QR may be shown only once the server has verified it is listening (it publishes url only then).
inline bool linkUsable(const Status& s) {
	return s.valid && !s.url.empty() && !s.qr.empty() && s.state != "Closed" && s.state != "Error" && s.state != "Starting" && s.state != "Recovering";
}

inline Status parseStatus(const std::string& text) {
	Status st;
	Json j;
	if (!JsonParser(text).parse(j) || j.t != Json::T::Obj) return st;
	st.state = j.str("state");
	if (st.state.empty()) return st;
	st.message = j.str("message");
	st.url = j.str("url");
	st.error = j.str("error");
	st.hint = j.str("recoveryHint");
	if (const Json* q = j.get("qr")) {
		if (q->t == Json::T::Arr) for (const Json& r : q->a) if (r.t == Json::T::Str) st.qr.push_back(r.s);
	}
	if (const Json* jb = j.get("job")) {
		if (jb->t == Json::T::Obj) {
			Job& o = st.job;
			o.present = true;
			o.mediaName = jb->str("mediaName");
			o.stageLabel = jb->str("stageLabel");
			o.bytesReceived = jb->num("bytesReceived");
			o.bytesTotal = jb->num("bytesTotal");
			if (const Json* p = jb->get("progress")) if (p->t == Json::T::Num) o.progress = p->n;
			o.stageIndex = static_cast<int>(jb->num("stageIndex"));
			o.stageCount = static_cast<int>(jb->num("stageCount"));
			if (const Json* f = jb->get("failed")) o.failed = f->t == Json::T::Bool && f->b;
			if (const Json* p = jb->get("probe")) {
				if (p->t == Json::T::Obj) {
					o.hasProbe = true;
					o.width = static_cast<int>(p->num("width"));
					o.height = static_cast<int>(p->num("height"));
					o.durationSec = p->num("durationSec");
					o.codec = p->str("codec");
				}
			}
		}
	}
	st.valid = true;
	return st;
}

struct Config {
	std::string python = "python3";
	std::string script;   // tools/media-portal/portal_server.py
	std::string stateDir;
	int port = 8765;
	std::string hostIp;   // optional override for the displayed address (tests)
	std::string bind;     // optional override (tests); default is the LAN-facing 0.0.0.0
	std::string extra;    // optional extra flags, space separated (tests)
};

class Session {
public:
	~Session() { stop(); }

	bool start(const Config& cfg, std::string& err) {
		if (pid_ > 0 && alive()) { err = "portal already running"; return false; }
		cfg_ = cfg;
		status_ = Status();
		mtime_ = 0;
		::mkdir(cfg.stateDir.c_str(), 0700);
		::unlink(statusPath().c_str());   // never show a previous session's record
		::unlink(commandPath().c_str());
		std::vector<std::string> args = {cfg.python, cfg.script, "--state-dir", cfg.stateDir, "--exit-with-parent"};
		if (cfg.port >= 0) { args.push_back("--port"); args.push_back(std::to_string(cfg.port)); }   // port < 0: a service without a listener (media import)
		if (!cfg.hostIp.empty()) { args.push_back("--host-ip"); args.push_back(cfg.hostIp); }
		if (!cfg.bind.empty()) { args.push_back("--bind"); args.push_back(cfg.bind); }
		{ std::istringstream ex(cfg.extra); std::string tok; while (ex >> tok) args.push_back(tok); }
		std::vector<char*> argv;
		for (auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
		argv.push_back(nullptr);

		posix_spawn_file_actions_t fa;
		posix_spawn_file_actions_init(&fa);
		const std::string log = cfg.stateDir + "/portal.log";
		posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
		posix_spawn_file_actions_addopen(&fa, 1, log.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
		posix_spawn_file_actions_adddup2(&fa, 1, 2);
		posix_spawnattr_t at;
		posix_spawnattr_init(&at);
		posix_spawnattr_setflags(&at, POSIX_SPAWN_SETSID);   // its own session: Ctrl-C on the app does not orphan a half state
		pid_t pid = 0;
		const int rc = posix_spawnp(&pid, argv[0], &fa, &at, argv.data(), environ);
		posix_spawn_file_actions_destroy(&fa);
		posix_spawnattr_destroy(&at);
		if (rc != 0) { err = std::string("could not start the portal: ") + std::strerror(rc); return false; }
		pid_ = pid;
		exited_ = false;
		exitCode_ = -1;
		return true;
	}

	// Cheap: stats the record and re-parses only when it changed. Also reaps the child when it exits.
	void update() {
		alive();
		struct stat st {};
		if (::stat(statusPath().c_str(), &st) != 0) return;
		// The server replaces the file atomically (new inode each time), so inode+size+mtime identifies a version
		// portably (st_mtimespec is macOS-only; the target is Linux).
		const double m = static_cast<double>(st.st_ino) * 1e-3 + static_cast<double>(st.st_size) + static_cast<double>(st.st_mtime) * 1e6;
		if (m == mtime_) return;
		std::ifstream f(statusPath());
		std::stringstream ss;
		ss << f.rdbuf();
		Status parsed = parseStatus(ss.str());
		if (parsed.valid) { status_ = parsed; mtime_ = m; raw_ = ss.str(); }   // a torn read keeps the last good record
	}

	// The last good record exactly as written (other services reuse this class and parse their own fields from it).
	const std::string& raw() const { return raw_; }

	// Command queue for services that take ordered commands: writes <stateDir>/cmd/<seq>.json atomically.
	bool commandJson(const std::string& json) {
		const std::string dir = cfg_.stateDir + "/cmd";
		::mkdir(dir.c_str(), 0700);
		char name[64];
		const auto us = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
		std::snprintf(name, sizeof(name), "%016lld-%04d", static_cast<long long>(us), ++cmdSeq_);
		const std::string tmp = dir + "/" + name + ".tmp", fin = dir + "/" + name + ".json";
		{ std::ofstream f(tmp, std::ios::trunc); f << json; if (!f) return false; }
		return std::rename(tmp.c_str(), fin.c_str()) == 0;
	}

	const Status& status() const { return status_; }
	bool started() const { return pid_ > 0 || exited_; }
	bool running() { return pid_ > 0 && alive(); }
	bool exited() const { return exited_; }
	int exitCode() const { return exitCode_; }
	long pid() const { return pid_; }
	std::string statusPath() const { return cfg_.stateDir + "/status.json"; }
	std::string commandPath() const { return cfg_.stateDir + "/command"; }

	// Command channel: the portal polls this file. Written atomically.
	bool command(const std::string& cmd) {
		const std::string tmp = commandPath() + ".tmp";
		{ std::ofstream f(tmp, std::ios::trunc); f << cmd; if (!f) return false; }
		return std::rename(tmp.c_str(), commandPath().c_str()) == 0;
	}

	// Always reaps. SIGTERM -> wait -> SIGKILL.
	void stop(int waitMs = 5000) {
		if (pid_ <= 0) return;
		if (alive()) {
			::kill(pid_, SIGTERM);
			const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(waitMs);
			while (alive() && std::chrono::steady_clock::now() < end) std::this_thread::sleep_for(std::chrono::milliseconds(20));
			if (alive()) { ::kill(pid_, SIGKILL); int s = 0; ::waitpid(pid_, &s, 0); exited_ = true; pid_ = 0; }
		}
	}

private:
	Config cfg_;
	Status status_;
	double mtime_ = 0;
	pid_t pid_ = 0;
	bool exited_ = false;
	int exitCode_ = -1;
	std::string raw_;
	int cmdSeq_ = 0;

	bool alive() {
		if (pid_ <= 0) return false;
		int s = 0;
		const pid_t r = ::waitpid(pid_, &s, WNOHANG);
		if (r == 0) return true;
		exited_ = true;
		exitCode_ = (r == pid_ && WIFEXITED(s)) ? WEXITSTATUS(s) : -1;
		pid_ = 0;
		return false;
	}
};

} // namespace mediaportal
