#pragma once

// Maps existing runtime telemetry to AdaptiveQualityController input. Read-only;
// samples no hardware itself. OF-free.
//
//   frame time  the caller's measure of THIS frame (ofGetLastFrameTime()*1000),
//               stamped `now`. SystemVitals::frameTime() is deliberately not
//               used: it is the MAX of each 500 ms bucket, so one spike per
//               bucket would look like sustained load.
//   temperature SystemVitals::gpuTemp(): the zone whose type is "gpu-thermal",
//               with its own sample time. No CPU/SoC fallback: no sensor means
//               no reading.
//
// `now` must be on the clock SystemVitals::update() was fed with
// (RuntimeTelemetryCollector::monotonicSeconds()).
//
// With EXPERIENCE_RUNTIME_VITALS_SYNTHETIC set, SystemVitals reports a FAKE
// "gpu-thermal" series and this adapter cannot tell; a future runtime wiring must
// not act on temperature in that mode.

#include "AdaptiveQualityController.h"
#include "SystemVitals.h"

namespace adaptive {

inline Metrics metricsFromVitals(const sysvitals::SystemVitals& vitals, double frameTimeMs, double now) {
	Metrics m;
	if (frameTimeMs > 0.0) m.frameTimeMs = Reading{frameTimeMs, now};
	// newestValid() survives later gaps; its timestamp lets the controller age it out.
	if (const auto* s = vitals.gpuTemp().newestValid()) {
		m.tempC = Reading{static_cast<double>(s->value), s->t};
	}
	return m;
}

} // namespace adaptive
