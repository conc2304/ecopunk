#include "SceneRoster.h"

#include "BlobProductionScene.h"
#include "BlueprintProductionScene.h"
#include "CrtPhosphorScene.h"
#include "FragmentProductionScene.h"
#include "MosaicAssemblyScene.h"
#include "NoveltyAtlasScene.h"
#include "OpticalLensScene.h"
#include "PhosphorContoursScene.h"
#include "QuadrantProductionScene.h"
#include "RawVideoScene.h"
#include "SharedEffectsGalleryScene.h"
#include "ShredReconstructionScene.h"
#include "SymbioticOpticsScene.h"
#include "TemporalProductionScene.h"
#include "TemporalSeismographScene.h"

SceneRoster::SceneRoster(VideoPlaybackService& video) {
	auto add = [this](auto scene) {
		scenes_.push_back(scene.get());
		owned_.push_back(std::move(scene));
	};
	// Registry order = NextScene ring order (ExperienceRuntime::installProductionScenes, Production roster).
	add(std::make_unique<BlobProductionScene>(video));
	auto temporal = std::make_unique<TemporalProductionScene>(video);
	temporal_ = temporal.get();
	add(std::move(temporal));
	add(std::make_unique<BlueprintProductionScene>(video));
	add(std::make_unique<FragmentProductionScene>(video));
	auto quadrant = std::make_unique<QuadrantProductionScene>(video);
	quadrant_ = quadrant.get();
	add(std::move(quadrant));
	add(std::make_unique<CrtPhosphorScene>(video));
	add(std::make_unique<PhosphorContoursScene>(video));
	add(std::make_unique<ShredReconstructionScene>(video));
	add(std::make_unique<MosaicAssemblyScene>(video));
	add(std::make_unique<OpticalLensScene>(video));
	add(std::make_unique<SymbioticOpticsScene>(video));
	add(std::make_unique<TemporalSeismographScene>(video));
	add(std::make_unique<NoveltyAtlasScene>(video));
	// ROSTER RULE: the Shared Effects Gallery then Raw Video are always the last two. Add new scenes above.
	add(std::make_unique<SharedEffectsGalleryScene>(video));
	add(std::make_unique<RawVideoScene>(video));
}

SceneRoster::~SceneRoster() = default;

void SceneRoster::beforeSetup(IEcopunkScene& scene) {
	if (&scene == temporal_) temporal_->prepareImmutableAssets();
}

void SceneRoster::beforeFrame(IEcopunkScene& scene) {
	if (&scene == quadrant_) quadrant_->setEnergy(0.5f); // installation::Settings::energyTarget default
}
