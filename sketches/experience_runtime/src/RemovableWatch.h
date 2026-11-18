#pragma once

// ============================================================================
// RemovableWatch.h — PASSIVE detection of removable drives while the artwork runs.
//
// It only ever LISTS mount-point names (a few stat() calls every couple of seconds, on its own thread so a slow
// or hung mount can never stall rendering). It never mounts, reads files, scans, copies or starts anything, and
// it opens no window: the result is one short string the Settings page shows next to Import Media.
//
// Same rules as tools/media-import/sources.py: macOS /Volumes entries that are real mounts on another device than
// "/", Linux mounts only under the desktop's removable roots. EXPERIENCE_RUNTIME_IMPORT_ROOT (development/CI)
// treats the sub-directories of a folder as drives. Linux event-driven detection (udev) is not used: polling a
// few directories is the simplest thing that cannot be wrong and has no privileges; see docs.
// ============================================================================

#include <sys/stat.h>
#include <unistd.h>

#include <dirent.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace removable {

inline std::vector<std::string> listMounts() {
	std::vector<std::string> out;
	auto subdirs = [](const std::string& dir, bool mountsOnly, std::vector<std::string>& into) {
		struct stat root {};
		if (mountsOnly && ::stat("/", &root) != 0) return;
		DIR* d = ::opendir(dir.c_str());
		if (!d) return;
		while (dirent* e = ::readdir(d)) {
			const std::string n = e->d_name;
			if (n.empty() || n[0] == '.') continue;
			const std::string p = dir + "/" + n;
			struct stat lst {}, st {};
			if (::lstat(p.c_str(), &lst) != 0 || S_ISLNK(lst.st_mode)) continue;   // "Macintosh HD" is a link to "/"
			if (::stat(p.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) continue;
			if (mountsOnly && st.st_dev == root.st_dev) continue;                   // not a separate device
			if (n == "Macintosh HD" || n == "Data" || n == "Preboot" || n == "Recovery" || n == "VM" || n == "Update") continue;
			into.push_back(n);
		}
		::closedir(d);
	};
	if (const char* dev = std::getenv("EXPERIENCE_RUNTIME_IMPORT_ROOT")) {
		subdirs(dev, false, out);
		return out;
	}
#ifdef __APPLE__
	subdirs("/Volumes", true, out);
#else
	const char* user = std::getenv("USER");
	const std::string u = user ? user : "user";
	subdirs("/run/media/" + u, true, out);
	subdirs("/media/" + u, true, out);
	subdirs("/media", true, out);
#endif
	return out;
}

class Watch {
public:
	~Watch() { stop(); }
	void start(double periodSeconds = 2.0) {
		if (running_.exchange(true)) return;
		period_ = periodSeconds;
		th_ = std::thread([this] {
			std::unique_lock<std::mutex> lk(m_);
			while (running_) {
				lk.unlock();
				std::vector<std::string> now = listMounts();
				lk.lock();
				names_ = now;
				cv_.wait_for(lk, std::chrono::duration<double>(period_), [this] { return !running_.load(); });
			}
		});
	}
	void stop() {
		if (!running_.exchange(false)) return;
		cv_.notify_all();
		if (th_.joinable()) th_.join();
	}
	// "STICK" / "STICK +1" / "" — a short string for the Settings row; never blocks.
	std::string summary() {
		std::lock_guard<std::mutex> lk(m_);
		if (names_.empty()) return "";
		return names_.size() == 1 ? names_[0] : names_[0] + " +" + std::to_string(names_.size() - 1);
	}
	int count() {
		std::lock_guard<std::mutex> lk(m_);
		return static_cast<int>(names_.size());
	}

private:
	std::atomic<bool> running_{false};
	double period_ = 2.0;
	std::thread th_;
	std::mutex m_;
	std::condition_variable cv_;
	std::vector<std::string> names_;
};

} // namespace removable
