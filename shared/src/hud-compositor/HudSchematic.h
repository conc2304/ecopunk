#pragma once

// HudSchematic.h - parser for the compact vector diagram a scene may publish as ONE Identifier metric for the
// "schematic.v1" scene-telemetry variant. OF-free. Data only: no scene IDs, no scene logic.
//
//   schematic:v1|<line 1>|<line 2>|<prim>;<prim>;...
//   prim = <kind><role><alpha 0-9>:<x>,<y>,<x>,<y>,...    x,y integers 0..999 across the diagram box
//   kind F filled polygon, O closed outline, L polyline, A arrow (head at the last point)
//   role 0 muted, 1 primary, 2 accent
//
// Such a payload is presentation data, not a vocabulary key: HudFormattingService leaves it out of the
// vocabulary resolver (whose cache is keyed by the string and would otherwise grow every update).

#include <cstdlib>
#include <string>
#include <vector>

namespace hudpresent {

constexpr const char* kSchematicPrefix = "schematic:v1|";

inline bool isSchematicPayload(const std::string& s) { return s.rfind(kSchematicPrefix, 0) == 0; }

struct HudSchematicShape {
	char kind = 'L';
	int role = 0;
	float alpha = 1.0f;
	int first = 0, count = 0; // into HudSchematic::points, as (x, y) pairs
};

struct HudSchematic {
	bool valid = false;
	std::string line1, line2;
	std::vector<float> points; // x, y, x, y, ... each 0..1
	std::vector<HudSchematicShape> shapes;
};

// Reuses `out`'s storage. Malformed primitives are skipped; a malformed header leaves `out` invalid.
inline void parseSchematic(const std::string& s, HudSchematic& out) {
	out.valid = false;
	out.line1.clear();
	out.line2.clear();
	out.points.clear();
	out.shapes.clear();
	if (!isSchematicPayload(s)) return;
	size_t at = std::string(kSchematicPrefix).size();
	const size_t bar1 = s.find('|', at);
	if (bar1 == std::string::npos) return;
	const size_t bar2 = s.find('|', bar1 + 1);
	if (bar2 == std::string::npos) return;
	out.line1.assign(s, at, bar1 - at);
	out.line2.assign(s, bar1 + 1, bar2 - bar1 - 1);
	out.valid = true;
	at = bar2 + 1;
	while (at < s.size()) {
		size_t end = s.find(';', at);
		if (end == std::string::npos) break;
		const size_t start = at;
		at = end + 1;
		if (end - start < 5 || s[start + 3] != ':') continue;
		HudSchematicShape shape;
		shape.kind = s[start];
		shape.role = s[start + 1] - '0';
		const int alpha = s[start + 2] - '0';
		if ((shape.kind != 'F' && shape.kind != 'O' && shape.kind != 'L' && shape.kind != 'A') || shape.role < 0 || shape.role > 2 || alpha < 0 || alpha > 9) continue;
		shape.alpha = static_cast<float>(alpha) / 9.0f;
		shape.first = static_cast<int>(out.points.size());
		const char* p = s.c_str() + start + 4;
		const char* stop = s.c_str() + end;
		while (p < stop) {
			char* next = nullptr;
			const long v = std::strtol(p, &next, 10);
			if (next == p) break;
			out.points.push_back(static_cast<float>(v < 0 ? 0 : v > 999 ? 999 : v) / 999.0f);
			p = next;
			if (p < stop && *p == ',') ++p;
		}
		const int numbers = static_cast<int>(out.points.size()) - shape.first;
		if (numbers < 4 || (numbers & 1) != 0) { out.points.resize(static_cast<size_t>(shape.first)); continue; }
		shape.count = numbers / 2;
		out.shapes.push_back(shape);
	}
}

} // namespace hudpresent
