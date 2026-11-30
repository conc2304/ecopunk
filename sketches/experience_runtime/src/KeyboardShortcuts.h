#pragma once

// KeyboardShortcuts.h — the reference list shown on the Settings page's KEYBOARD tab (OF-free).
// Display text only; it binds nothing. The bindings live in InputRouter and
// ExperienceRuntime::keyPressed (and its per-screen handlers): change this list with them.
// Development-only typography playground keys are deliberately not listed.

#include <vector>

namespace settingspage {

struct Shortcut {
	const char* keys;
	const char* does;
};

struct ShortcutGroup {
	int column; // 0 = left, 1 = right
	const char* title;
	std::vector<Shortcut> items;
};

inline const std::vector<ShortcutGroup>& keyboardShortcuts() {
	static const std::vector<ShortcutGroup> groups = {
		{0, "SCENE AND MEDIA", {
			{"[  ]", "Previous / next scene"},
			{"M", "Next mode"},
			{"N  P", "Next / previous media"},
			{"1", "Reset scene"},
			{"2", "Reseed scene (where supported)"},
		}},
		{0, "DISPLAY", {
			{"F", "Toggle fullscreen window"},
			{"H", "Show / hide HUD"},
			{"I", "Immersive view (any key exits)"},
			{"V", "Next HUD skin (pauses schedule)"},
			{"Shift+V", "Resume HUD skin schedule"},
		}},
		{0, "SYSTEM", {
			{"F1  ,", "Open / close Settings"},
			{"Esc", "Quit (when nothing is open)"},
		}},
		{1, "HUD CONTROLS", {
			{"Up  Down", "Move focus"},
			{"Tab", "Next focus (Shift+Tab: previous)"},
			{"Left  Right", "Change selector / value, else move"},
			{"Enter", "Activate, or open selector catalog"},
			{"E", "Adjust ENERGY (arrows; E/Enter ends)"},
		}},
		{1, "WHEN SOMETHING IS OPEN", {
			{"Settings", "Arrows, Enter = OK, Esc = back"},
			{"Catalog", "Arrows, Enter = select, Esc = cancel"},
			{"Orbit edit", "Arrows, Enter = select, Esc = cancel"},
			{"Media", "Arrows, Enter = OK, Esc = back"},
		}},
	};
	return groups;
}

} // namespace settingspage
