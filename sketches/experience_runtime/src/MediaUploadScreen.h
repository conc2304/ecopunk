#pragma once

// ============================================================================
// MediaUploadScreen.h — input model of the Admin -> Media Management -> Upload
// Media screen (OF-free, header-only, covered by test/media_portal_session_
// tests.cpp). The view (MediaUploadScreenView) only draws what this exposes.
//
// Exit rules (the portal's job record is the single truth, passed in):
//   idle / Staged / Error / Cancelled / Closed  -> OK or Back closes the session
//   work in progress (upload, processing)       -> a confirm dialog with exactly the
//       choices that keep status reachable:  KEEP PROCESSING  |  CANCEL & DISCARD
//   closing                                     -> input ignored until the portal exits
// ============================================================================

#include "DpadInput.h"
#include "MediaPortalSession.h"

#include <string>

namespace uploadscreen {

enum class Phase { Normal, Confirming, Closing };

struct Action {
	enum class Kind { None, CloseSession, CancelAndClose };
	Kind kind = Kind::None;
};

class Model {
public:
	void open() { phase_ = Phase::Normal; choice_ = 0; open_ = true; closeStartedAt_ = -1.0; }
	bool isOpen() const { return open_; }
	void dismiss() { open_ = false; phase_ = Phase::Normal; }
	Phase phase() const { return phase_; }
	int choice() const { return choice_; }   // Confirming: 0 = KEEP PROCESSING, 1 = CANCEL & DISCARD

	// Called every frame so a job that finishes while the dialog is up never leaves a stale choice.
	void sync(const mediaportal::Status& st) {
		if (phase_ == Phase::Confirming && !mediaportal::isBusyState(st.state)) phase_ = Phase::Normal;
	}

	Action handle(DpadInput d, const mediaportal::Status& st) {
		Action a;
		if (!open_ || phase_ == Phase::Closing) return a;
		const bool busy = mediaportal::isBusyState(st.state);
		if (phase_ == Phase::Confirming) {
			switch (d) {
				case DpadInput::Left: case DpadInput::Up: case DpadInput::Right: case DpadInput::Down: choice_ = 1 - choice_; break;
				case DpadInput::Back: phase_ = Phase::Normal; break;       // Back = keep processing
				case DpadInput::Ok:
					if (choice_ == 0) { phase_ = Phase::Normal; }
					else { phase_ = Phase::Closing; a.kind = Action::Kind::CancelAndClose; }
					break;
			}
			return a;
		}
		if (d == DpadInput::Ok || d == DpadInput::Back) {
			if (busy) { phase_ = Phase::Confirming; choice_ = 0; }          // default is the safe choice
			else { phase_ = Phase::Closing; a.kind = Action::Kind::CloseSession; }
		}
		return a;
	}

	// Which headline the screen shows. Honest when the portal itself has gone away.
	static std::string headline(const mediaportal::Status& st, bool processRunning, bool everStarted) {
		if (!everStarted) return "Starting";
		if (st.valid && st.state != "Closed" && !processRunning) return "Error";   // process died without saying goodbye
		return st.valid ? st.state : std::string("Starting");
	}

private:
	bool open_ = false;
	Phase phase_ = Phase::Normal;
	int choice_ = 0;
	double closeStartedAt_ = -1.0;
};

} // namespace uploadscreen
