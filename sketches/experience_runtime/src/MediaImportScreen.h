#pragma once

// ============================================================================
// MediaImportScreen.h — runtime side of Admin > Media Management > Import Media. OF-free, header-only,
// covered by test/media_import_screen_tests.cpp.
//
// The import SERVICE (tools/media-import/import_service.py) owns every fact: drives, files, selection, jobs,
// progress, safe-to-remove. This header only (a) parses its single status record and (b) turns D-pad input
// into commands for it. There is no second copy of any state here, no processing logic and no media
// selection authority.
// ============================================================================

#include "DpadInput.h"
#include "MediaPortalSession.h"

#include <algorithm>
#include <string>
#include <vector>

namespace mediaimport {

using mediaportal::Json;
using mediaportal::JsonParser;

struct Device { std::string id, label, fs; double size = 0; };
struct Probe { bool present = false, bad = false; int w = 0, h = 0; double dur = 0; std::string codec; };
struct File { std::string id, name, note; double size = 0; bool selected = false; Probe probe; };
struct Stage { bool present = false; std::string label; int index = 0, count = 0; };
struct Job {
	std::string id, state, name, mediaName, error, duplicateOf;
	double size = 0, bytesCopied = 0;
	Stage stage;
};
struct Totals { int selected = 0; double copyBytes = 0, footprintBytes = 0, freeBytes = 0; bool enough = true; };

struct Status {
	bool valid = false;
	std::string phase, state, message, deviceId, safeReason;
	bool safeOk = false;
	std::vector<Device> devices;
	std::vector<File> files;
	std::vector<Job> jobs;
	Totals totals;
	double batchBytes = 0, batchCopied = 0;
	int stagedCount = 0;
};

inline Status parseStatus(const std::string& text) {
	Status st;
	Json j;
	if (!JsonParser(text).parse(j) || j.t != Json::T::Obj) return st;
	st.state = j.str("state");
	if (st.state.empty() || !j.get("phase")) return st;
	st.phase = j.str("phase");
	st.message = j.str("message");
	st.deviceId = j.str("device");
	if (const Json* d = j.get("devices")) if (d->t == Json::T::Arr) for (const Json& x : d->a) {
		Device v; v.id = x.str("id"); v.label = x.str("label"); v.fs = x.str("fs"); v.size = x.num("size"); st.devices.push_back(v);
	}
	if (const Json* f = j.get("files")) if (f->t == Json::T::Arr) for (const Json& x : f->a) {
		File v; v.id = x.str("id"); v.name = x.str("name"); v.note = x.str("note"); v.size = x.num("size");
		if (const Json* s = x.get("selected")) v.selected = s->t == Json::T::Bool && s->b;
		if (const Json* p = x.get("probe")) if (p->t == Json::T::Obj) {
			v.probe.present = true;
			if (const Json* b = p->get("bad")) v.probe.bad = b->t == Json::T::Bool && b->b;
			v.probe.w = static_cast<int>(p->num("w")); v.probe.h = static_cast<int>(p->num("h")); v.probe.dur = p->num("dur"); v.probe.codec = p->str("codec");
		}
		st.files.push_back(v);
	}
	if (const Json* t = j.get("totals")) if (t->t == Json::T::Obj) {
		st.totals.selected = static_cast<int>(t->num("selected")); st.totals.copyBytes = t->num("copyBytes");
		st.totals.footprintBytes = t->num("footprintBytes"); st.totals.freeBytes = t->num("freeBytes");
		if (const Json* e = t->get("enough")) st.totals.enough = !(e->t == Json::T::Bool) || e->b;
	}
	if (const Json* jb = j.get("jobs")) if (jb->t == Json::T::Arr) for (const Json& x : jb->a) {
		Job v; v.id = x.str("id"); v.state = x.str("state"); v.name = x.str("name"); v.mediaName = x.str("mediaName"); v.error = x.str("error");
		v.duplicateOf = x.str("duplicateOf"); v.size = x.num("size"); v.bytesCopied = x.num("bytesCopied");
		if (const Json* s = x.get("stage")) if (s->t == Json::T::Obj) {
			v.stage.present = true; v.stage.label = s->str("label"); v.stage.index = static_cast<int>(s->num("index")); v.stage.count = static_cast<int>(s->num("count"));
		}
		st.jobs.push_back(v);
	}
	if (const Json* b = j.get("batch")) if (b->t == Json::T::Obj) { st.batchBytes = b->num("bytesTotal"); st.batchCopied = b->num("bytesCopied"); }
	if (const Json* s = j.get("safeToRemove")) if (s->t == Json::T::Obj) {
		if (const Json* o = s->get("ok")) st.safeOk = o->t == Json::T::Bool && o->b;
		st.safeReason = s->str("reason");
	}
	st.stagedCount = static_cast<int>(j.num("stagedCount"));
	st.valid = true;
	return st;
}

// Work that must not be abandoned silently: leaving asks first.
inline bool busy(const Status& s) {
	if (s.state == "Copying" || s.state == "Processing") return true;
	for (const Job& j : s.jobs) if (j.state == "Copying" || j.state == "Preparing" || j.state == "Processing" || j.state == "Validating" || j.state == "Publishing" || j.state == "Cancelling") return true;
	return false;
}
inline bool failedJobs(const Status& s) {
	for (const Job& j : s.jobs) if (j.state == "Failed") return true;
	return false;
}

enum class Phase { Normal, Confirming, ConfirmingProcess, Closing };   // Confirming = cancel work; ConfirmingProcess = stop the experience to process

struct Item {
	enum class Kind { Device, File, SelectToggle, Copy, ProcessNow, Retry, Eject, Cancel, Exit } kind = Kind::Exit;
	std::string id;      // device id / file id / job id
	bool enabled = true;
};

struct Action {
	enum class Kind { None, Send, Exit, CancelExit, ProcessNow } kind = Kind::None;
	std::string json;    // Send: the command
};

inline std::string q(const std::string& s) {   // JSON string literal (ids come from our own service, but never trust them)
	std::string o = "\"";
	for (unsigned char c : s) {
		if (c == '"' || c == '\\') { o += '\\'; o += static_cast<char>(c); }
		else if (c < 0x20) { char b[8]; std::snprintf(b, sizeof(b), "\\u%04x", c); o += b; }
		else o += static_cast<char>(c);
	}
	return o + "\"";
}

class Model {
public:
	void open() { open_ = true; phase_ = Phase::Normal; choice_ = 0; focus_ = 0; }
	void dismiss() { open_ = false; phase_ = Phase::Normal; }
	bool isOpen() const { return open_; }
	Phase phase() const { return phase_; }
	int choice() const { return choice_; }       // Confirming: 0 = STAY, 1 = CANCEL & DISCARD; ConfirmingProcess: 0 = NOT NOW, 1 = PROCESS NOW
	int focus() const { return focus_; }

	// The focusable list is a pure function of the record: nothing is remembered here except the cursor.
	static std::vector<Item> items(const Status& s) {
		std::vector<Item> v;
		auto add = [&](Item::Kind k, const std::string& id = "", bool en = true) { Item i; i.kind = k; i.id = id; i.enabled = en; v.push_back(i); };
		if (s.state == "Copying" || s.state == "Processing") { add(Item::Kind::Cancel); return v; }
		if (s.phase == "process") {
			for (const Job& j : s.jobs) if (j.state == "Failed" && !j.id.empty()) add(Item::Kind::Retry, j.id);
			add(Item::Kind::Exit);
			return v;
		}
		for (const Device& d : s.devices) add(Item::Kind::Device, d.id);
		if (!s.deviceId.empty()) {
			for (const File& f : s.files) add(Item::Kind::File, f.id);
			if (!s.files.empty()) add(Item::Kind::SelectToggle);
			add(Item::Kind::Copy, "", s.totals.selected > 0 && s.totals.enough);
		}
		if (s.stagedCount > 0) add(Item::Kind::ProcessNow);
		if (!s.deviceId.empty() && s.safeOk) add(Item::Kind::Eject);
		add(Item::Kind::Exit);
		return v;
	}

	void sync(const Status& s) {
		if (phase_ == Phase::Confirming && !busy(s)) phase_ = Phase::Normal;
		const std::vector<Item> it = items(s);
		const int n = static_cast<int>(it.size());
		if (s.state != lastState_) {
			// Leaving a copy/processing state (the list was just [Cancel] or the jobs): put the cursor on the next
			// sensible action instead of leaving it wherever the old list happened to have it. Never on first sight.
			const bool left = lastState_ == "Copying" || lastState_ == "Processing";
			lastState_ = s.state;
			if (!left) { const int m = n; focus_ = m > 0 ? std::min(std::max(focus_, 0), m - 1) : 0; return; }
			focus_ = n > 0 ? n - 1 : 0;                                     // Exit
			for (int i = 0; i < n; ++i) if (it[size_t(i)].kind == Item::Kind::ProcessNow || it[size_t(i)].kind == Item::Kind::Retry) { focus_ = i; break; }
		}
		focus_ = n > 0 ? std::min(std::max(focus_, 0), n - 1) : 0;
	}

	Action handle(DpadInput d, const Status& s) {
		Action a;
		if (!open_ || phase_ == Phase::Closing) return a;
		if (phase_ == Phase::ConfirmingProcess) {
			switch (d) {
				case DpadInput::Left: case DpadInput::Right: case DpadInput::Up: case DpadInput::Down: choice_ = 1 - choice_; break;
				case DpadInput::Back: phase_ = Phase::Normal; break;
				case DpadInput::Ok:
					phase_ = Phase::Normal;
					if (choice_ == 1) a.kind = Action::Kind::ProcessNow;
					break;
			}
			return a;
		}
		if (phase_ == Phase::Confirming) {
			switch (d) {
				case DpadInput::Left: case DpadInput::Right: case DpadInput::Up: case DpadInput::Down: choice_ = 1 - choice_; break;
				case DpadInput::Back: phase_ = Phase::Normal; break;
				case DpadInput::Ok:
					if (choice_ == 0) phase_ = Phase::Normal;
					else { phase_ = Phase::Closing; a.kind = Action::Kind::CancelExit; }
					break;
			}
			return a;
		}
		const std::vector<Item> it = items(s);
		const int n = static_cast<int>(it.size());
		if (d == DpadInput::Up && n) focus_ = (focus_ + n - 1) % n;
		else if (d == DpadInput::Down && n) focus_ = (focus_ + 1) % n;
		else if (d == DpadInput::Back) return leave(s);
		else if (d == DpadInput::Ok && n) return activate(it[static_cast<size_t>(std::min(focus_, n - 1))], s);
		return a;
	}

	static std::string headline(const Status& s, bool processRunning, bool everStarted) {
		if (!everStarted) return "Starting";
		if (s.valid && s.state != "Closed" && !processRunning) return "Error";   // service died without saying goodbye
		return s.valid ? s.state : std::string("Starting");
	}

private:
	Action leave(const Status& s) {
		Action a;
		if (busy(s)) { phase_ = Phase::Confirming; choice_ = 0; return a; }   // the safe default is STAY
		phase_ = Phase::Closing;
		a.kind = Action::Kind::Exit;
		return a;
	}
	Action activate(const Item& i, const Status& s) {
		Action a;
		auto send = [&](const std::string& j) { a.kind = Action::Kind::Send; a.json = j; };
		switch (i.kind) {
			case Item::Kind::Device: send("{\"cmd\":\"open\",\"device\":" + q(i.id) + "}"); break;
			case Item::Kind::File: send("{\"cmd\":\"toggle\",\"file\":" + q(i.id) + "}"); break;
			case Item::Kind::SelectToggle: {
				bool all = !s.files.empty();
				for (const File& f : s.files) all = all && f.selected;
				send(all ? "{\"cmd\":\"select_none\"}" : "{\"cmd\":\"select_all\"}");
				break;
			}
			case Item::Kind::Copy: if (i.enabled) send("{\"cmd\":\"copy\"}"); break;
			case Item::Kind::ProcessNow: phase_ = Phase::ConfirmingProcess; choice_ = 0; break;   // it stops the experience: always asks, default NOT NOW
			case Item::Kind::Retry: send("{\"cmd\":\"retry\",\"job\":" + q(i.id) + "}"); break;
			case Item::Kind::Eject: send("{\"cmd\":\"eject\"}"); break;
			case Item::Kind::Cancel: phase_ = Phase::Confirming; choice_ = 1; break;   // cancelling work always asks
			case Item::Kind::Exit: return leave(s);
		}
		return a;
	}

	bool open_ = false;
	Phase phase_ = Phase::Normal;
	int choice_ = 0;
	int focus_ = 0;
	std::string lastState_;
};

} // namespace mediaimport
