#include "TemporalSceneCore.h"
#include "TFSettings.h"
#include "ofLog.h"
#include <cstdlib>
#include <string>

void TemporalSceneCore::setup(TimeOffsetVideoBuffer* buffer, int canvasW, int canvasH) {
	buffer_ = buffer;
	canvasW_ = canvasW;
	canvasH_ = canvasH;

	// Same ordering as the standalone ofApp::setup(): the parameter model
	// first, so every layer/pattern is set up from its values.
	{ params_.setup(); }

	{ 
	shaderLib_.setup();
	}

	prepareImmutableAssets(canvasW_, canvasH_); // no-op if the host preloaded them

	{ 
	backgroundLayer_.setup(buffer_, &shaderLib_, "backgrounds", canvasW_, canvasH_, params_.getBackgroundParams());
	}

	{ bspPattern_.setup(buffer_, canvasW_, canvasH_, params_.getBSPParams()); }
	{ blobGridPattern_.setup(buffer_, canvasW_, canvasH_, params_.getBlobGridParams()); }
	{ bandsPattern_.setup(buffer_, canvasW_, canvasH_, params_.getBandsParams()); }
	{ columnGridPattern_.setup(buffer_, canvasW_, canvasH_, params_.getColumnGridParams()); }
	{ telescopingFramesPattern_.setup(buffer_, canvasW_, canvasH_, params_.getTelescopingFramesParams()); }
	{ particleFieldPattern_.setup(buffer_, canvasW_, canvasH_, params_.getParticleFieldParams()); }
	{ ecologicalSuccessionPattern_.setup(buffer_, canvasW_, canvasH_, params_.getEcologicalSuccessionParams()); }
	{ networkGrowthPattern_.setup(buffer_, canvasW_, canvasH_, params_.getNetworkGrowthParams()); }
	{ temporalTidesPattern_.setup(buffer_, canvasW_, canvasH_, params_.getTemporalTidesParams()); }

	TFComposition::Timing timing;
	timing.cycleDuration = CYCLE_DURATION;
	composition_.setup(timing,
		{
			{ TFPatternType::BSP, &bspPattern_ },
			{ TFPatternType::BLOB_GRID, &blobGridPattern_ },
			{ TFPatternType::BANDS, &bandsPattern_ },
			{ TFPatternType::COLUMN_GRID, &columnGridPattern_ },
			{ TFPatternType::TELESCOPING_FRAMES, &telescopingFramesPattern_ },
			{ TFPatternType::PARTICLE_FIELD, &particleFieldPattern_ },
			{ TFPatternType::ECOLOGICAL_SUCCESSION, &ecologicalSuccessionPattern_ },
			{ TFPatternType::NETWORK_GROWTH, &networkGrowthPattern_ },
			{ TFPatternType::TEMPORAL_TIDES, &temporalTidesPattern_ },
		},
		canvasW_, canvasH_);
	applyParameters(); // composition transition params + buffer settings, same as every update()

	didSetup_ = true;
}

void TemporalSceneCore::prepareImmutableAssets(int canvasW, int canvasH) {
	if (ambientTextures_.isLoaded()) return;
	ambientTextures_.setup(canvasW, canvasH, "backgrounds");
}

void TemporalSceneCore::activate() {
	// A fresh cycle every (re)activation — never carries over a
	// mid-transition/mid-cycle state from a previous activation. See class
	// header comment.
	composition_.startCycle();
	active_ = true;
}

void TemporalSceneCore::deactivate() {
	active_ = false;
}

void TemporalSceneCore::reset() {
	composition_.startCycle();
}

void TemporalSceneCore::shutdown() {
	// See header comment — no separate resource release needed.
}

void TemporalSceneCore::resizeCanvas(int canvasW, int canvasH) {
	canvasW_ = canvasW;
	canvasH_ = canvasH;
	ambientTextures_.resizeCanvas(canvasW_, canvasH_);
	backgroundLayer_.resizeCanvas(canvasW_, canvasH_);
	composition_.resizeCanvas(canvasW_, canvasH_);
}

void TemporalSceneCore::update(float dt) {
	if (!active_) {
		return;
	}
	// Same per-frame order as the standalone ofApp::update(): advance the
	// parameter model (evolution / timeline), push its values everywhere,
	// then background, then composition.
	{ params_.update(dt); applyParameters(); }
	{ backgroundLayer_.update(dt); }
	// A running authored timeline holds one pattern for its own duration.
	composition_.setAutoCycleSuspended(params_.isTimelineActive() || externalModeCycle_);
	{ composition_.update(dt); }
}

void TemporalSceneCore::applyParameters() {
	bspPattern_.setParams(params_.getBSPParams());
	blobGridPattern_.setParams(params_.getBlobGridParams());
	bandsPattern_.setParams(params_.getBandsParams());
	columnGridPattern_.setParams(params_.getColumnGridParams());
	telescopingFramesPattern_.setParams(params_.getTelescopingFramesParams());
	particleFieldPattern_.setParams(params_.getParticleFieldParams());
	ecologicalSuccessionPattern_.setParams(params_.getEcologicalSuccessionParams());
	networkGrowthPattern_.setParams(params_.getNetworkGrowthParams());
	temporalTidesPattern_.setParams(params_.getTemporalTidesParams());
	if (buffer_ != nullptr) {
		buffer_->setNumQuantizeBands(params_.getQuantizeBands());
		buffer_->setMaxHistorySeconds(params_.getMaxHistorySeconds());
	}
	composition_.setTransitionParams(params_.getTransitionDuration(), params_.getHardCutWeight(),
		params_.getCrossfadeWeight(), params_.getErosionWeight());
	backgroundLayer_.setParams(params_.getBackgroundParams());
}

void TemporalSceneCore::draw() {
	if (!active_) {
		return;
	}
	// TEMP-008B: one underlay + one overlay per composition cycle; no-op
	// within a cycle (idempotent per generation).
	ambientTextures_.selectForCycle(composition_.getCycleGeneration(), composition_.getCycleSeed());
	backgroundLayer_.draw();
	ambientTextures_.drawUnderlay();
	composition_.draw();
	ambientTextures_.drawOverlay();
}
