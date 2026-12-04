// ShellTheme -- seed -> token derivation and contrast fitting (OF-free).
#include "../hud-compositor/ShellTheme.h"

#include <iostream>
#include <string>

namespace {
int g_total = 0, g_failures = 0;
void check(bool c, const std::string& what) {
	g_total++;
	if (!c) { g_failures++; std::cerr << "FAIL: " << what << "\n"; }
}
} // namespace

int main() {
	using namespace shelltheme;

	// Contrast maths.
	check(std::fabs(contrastRatio({0, 0, 0}, {255, 255, 255}) - 21.0f) < 0.01f, "black/white = 21:1");
	check(std::fabs(contrastRatio({120, 120, 120}, {120, 120, 120}) - 1.0f) < 1e-4f, "same colour = 1:1");
	check(parseHex("#79C356") && parseHex("79c356")->g == 0xC3 && !parseHex("#12345") && !parseHex("#GG0000"), "hex parsing");

	// fitContrast leaves a passing colour alone and repairs a failing one.
	const Rgb dark{32, 30, 25};
	check(fitContrast({255, 255, 255, 255}, dark, Mode::Dark, 4.5f).r == 255, "passing colour untouched");
	const Rgba weak = fitContrast({60, 60, 60, 255}, dark, Mode::Dark, 4.5f);
	check(contrastOn(weak, dark) >= 4.5f && weak.r > 60, "dark mode lightens a weak colour");
	const Rgb cream{243, 228, 201};
	const Rgba pale = fitContrast({230, 220, 190, 255}, cream, Mode::Light, 4.5f);
	check(contrastOn(pale, cream) >= 4.5f && pale.r < 230, "light mode darkens a weak colour");

	// The shipped shell palettes (keep in sync with assets/hud/themes/shell-palettes.json).
	struct Case { const char* name; Mode mode; const char* primary; const char* secondary; const char* surface; };
	const Case cases[] = {
		{"dark-moss-experimental", Mode::Dark, "#79C356", "#D2B66A", "#201E19"},
		{"abyssal-bioluminescence", Mode::Dark, "#4FD1C5", "#8FB4FF", "#181C20"},
		{"corroded-circuit", Mode::Dark, "#E8A33D", "#5FB39A", "#1E211A"},
		{"plywood-marble", Mode::Light, "#7A4B12", "#3F6B3A", "#F3E4C9"},
	};
	for (const Case& c : cases) {
		Seeds s;
		s.mode = c.mode;
		s.primary = *parseHex(c.primary);
		s.secondary = parseHex(c.secondary);
		s.surface = *parseHex(c.surface);
		const Tokens t = derive(s);
		const std::string n = c.name;
		for (const auto& [label, tok] : {std::pair<const char*, Rgba>{"primary", t.primary}, {"secondary", t.secondary}, {"accent", t.accent}, {"caption", t.caption}, {"warning", t.warning}})
			check(contrastOn(tok, s.surface) >= kTextContrast - 0.05f, n + ": " + label + " >= 4.5:1");
		for (const auto& [label, tok] : {std::pair<const char*, Rgba>{"muted", t.muted}, {"dataA", t.dataA}, {"dataB", t.dataB}})
			check(contrastOn(tok, s.surface) >= kGraphicContrast - 0.05f, n + ": " + label + " >= 3:1");
		check(t.muted.a < t.primary.a, n + ": muted stays more translucent than primary");
		check(t.border.a == 255 && t.border.r == t.accent.r, n + ": border follows accent");
	}

	// Shipped skins with pinned role colours (keep in sync with shell-palettes.json "overrides"):
	// text -> primary, label -> caption, primary -> accent, secondary -> secondary, series2 -> dataB, alert -> warning, dim -> muted.
	struct Pinned { const char* name; Mode mode; const char* surface; const char* text; const char* label; const char* primary; const char* secondary; const char* series2; const char* alert; const char* dim; };
	const Pinned pinned[] = {
		{"derelict-console", Mode::Light, "#D4CFC3", "#24211C", "#5C554A", "#D0661E", "#B8902A", "#B8902A", "#B83A20", "#A39B8C"},
		{"birch-lichen", Mode::Light, "#E4DCCD", "#1F2A30", "#55626A", "#2F7FA8", "#8A3A3A", "#8A3A3A", "#B8392F", "#A7B2B6"},
		{"terracotta-greenhouse", Mode::Light, "#ECE3D1", "#2A1F18", "#6B5444", "#1D7A58", "#C0603A", "#C0603A", "#B8392F", "#B9A994"},
		{"neon-noir", Mode::Dark, "#0B0914", "#F2EAFF", "#A89CC8", "#FF2BD6", "#22E6FF", "#22E6FF", "#FFB020", "#3A3150"},
		{"slime-containment", Mode::Dark, "#0B1F3A", "#D5E8F5", "#8CAAC8", "#8CFF1A", "#E6FF2E", "#3D6FA8", "#FF7A1A", "#58748F"},
	};
	for (const Pinned& p : pinned) {
		Seeds s;
		s.mode = p.mode;
		s.primary = *parseHex(p.primary);
		s.secondary = parseHex(p.secondary);
		s.surface = *parseHex(p.surface);
		const std::pair<const char*, const char*> roles[] = {{"primary", p.text}, {"caption", p.label}, {"accent", p.primary},
			{"secondary", p.secondary}, {"dataB", p.series2}, {"warning", p.alert}, {"muted", p.dim}};
		for (const auto& [token, hex] : roles) {
			const auto rgb = parseHex(hex);
			check(rgb.has_value(), std::string(p.name) + ": " + token + " is #RRGGBB");
			if (rgb) s.overrides[token] = *rgb;
		}
		const Tokens t = derive(s);
		auto same = [](const Rgba& a, const char* hex) { const Rgb b = *parseHex(hex); return a.r == b.r && a.g == b.g && a.b == b.b; };
		const std::string n = p.name;
		check(same(t.primary, p.text), n + ": text pinned");
		check(same(t.caption, p.label), n + ": label pinned");
		check(same(t.accent, p.primary) && same({t.border.r, t.border.g, t.border.b, 255}, p.primary), n + ": primary pinned (focus + border)");
		check(same(t.secondary, p.secondary) && same(t.dataB, p.series2), n + ": secondary + second series pinned");
		check(same(t.warning, p.alert), n + ": alert pinned");
		check(same(t.muted, p.dim), n + ": dim pinned");
		check(contrastOn(t.dataA, s.surface) >= kGraphicContrast - 0.05f, n + ": unpinned dataA still fitted");
	}

	// Distinct skins get distinct palettes.
	Seeds a, b;
	a.primary = *parseHex("#79C356"); b.primary = *parseHex("#4FD1C5");
	check(derive(a).primary.g != derive(b).primary.g || derive(a).primary.r != derive(b).primary.r, "different seeds -> different primary");

	// Overrides are exact and unfitted; other tokens still fit.
	Seeds o;
	o.surface = *parseHex("#201E19");
	o.overrides["warning"] = Rgb{40, 40, 40}; // deliberately unreadable
	const Tokens ot = derive(o);
	check(ot.warning.r == 40 && ot.warning.g == 40, "override applied exactly");
	check(contrastOn(ot.primary, o.surface) >= kTextContrast - 0.05f, "other tokens still fitted");

	std::cout << (g_total - g_failures) << "/" << g_total << " checks passed\n";
	return g_failures == 0 ? 0 : 1;
}
