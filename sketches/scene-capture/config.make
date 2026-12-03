################################################################################
# scene-capture: a small desktop host that runs the PRODUCTION scene classes
# (the same IEcopunkScene objects ExperienceRuntime registers) without
# ExperienceRuntime, the HUD, the settings pages, the media portal or
# SceneManager. It exists so catalog thumbnails (tools/thumbnails) can be
# captured, and the scene/mode list read, without building and running the
# whole application. See tools/thumbnails/README.md.
#
# Sources: src/ holds this host's own files plus symlinks to the scene sources
# it links (the same pattern experience_runtime/src uses). The symlinks are
# generated; after adding a scene run
#   python3 sketches/scene-capture/sync-sources.py
################################################################################
OF_ROOT = ../../../../..

# Exactly ONE external source path (see experience_runtime/config.make for why).
PROJECT_EXTERNAL_SOURCE_PATHS = ../../shared/src/video-playback
PROJECT_EXCLUSIONS = ../../shared/src/video-playback/test%

# Same include paths and defines as experience_runtime/config.make, so every
# scene source compiles exactly as it does in the application.
PROJECT_CFLAGS = -I../../shared/src/scene -I../../shared/src/hud-runtime \
	-I../../shared/src/video-effects/core \
	-I../../shared/src/video-effects/evolution \
	-I../../shared/src/video-effects/knowledge \
	-I../../shared/src/video-effects/catalog \
	-I../../shared/src/video-effects/effects \
	-I../../shared/src \
	-I../temporal-fields/src \
	-I../../shared/src/hud-compositor \
	-I../../shared/src/hud-compositor/widgets \
	-I../blob-region-prototype/src \
	-I../blueprint_emergence/src \
	-I../../shared/src/ridgeline \
	-I../../tools/hud-skin-manifest \
	-I../experience_runtime/src \
	-ffunction-sections -fdata-sections
PROJECT_CFLAGS += $(addprefix -I,$(wildcard ../../shared/src/hud/*/))
PROJECT_CFLAGS += -DFT_PRODUCTION_RUNTIME -DQC_PRODUCTION_RUNTIME \
	-I../../shared/src/hud -I../../shared/src/hud_overlay -I../../shared/src/hud_overlay/organisms \
	-I../fragment-trail/src -I../quadrant-crosshair/src -I../../shared/src/crt-phosphor -I../../shared/src/phosphor-contours -I../../shared/src/optical-lens -I../../shared/src/temporal-seismograph -I../../shared/src/novelty-atlas -I../../shared/src/symbiotic-optics
PROJECT_CFLAGS += -DTF_PARAMETER_PANEL_HEADLESS
ifeq ($(shell uname -s),Darwin)
	PROJECT_LDFLAGS = -Wl,-dead_strip
else
	PROJECT_LDFLAGS = -Wl,--gc-sections
endif

################################################################################
# Runtime data (bin/data is generated, never committed): the same sync scripts
# experience_runtime runs, so the scenes find their shaders, fonts and
# backgrounds exactly where they look in the application.
################################################################################
Release Debug: sync-temporal-runtime-assets
.PHONY: sync-temporal-runtime-assets
sync-temporal-runtime-assets:
	@python3 ../../scripts/sync-temporal-runtime-assets.py $(CURDIR)

Release Debug: sync-blueprint-runtime-assets
.PHONY: sync-blueprint-runtime-assets
sync-blueprint-runtime-assets:
	@python3 ../../scripts/sync-blueprint-runtime-assets.py $(CURDIR)

Release Debug: sync-shared-shader-runtime-assets
.PHONY: sync-shared-shader-runtime-assets
sync-shared-shader-runtime-assets:
	@python3 ../../scripts/sync-shared-shader-runtime-assets.py $(CURDIR)

Release Debug: sync-fragment-runtime-assets
.PHONY: sync-fragment-runtime-assets
sync-fragment-runtime-assets:
	@python3 ../../scripts/sync-fragment-runtime-assets.py $(CURDIR)

Release Debug: sync-video-effect-assets
.PHONY: sync-video-effect-assets
sync-video-effect-assets:
	@python3 ../../scripts/sync-video-effect-assets.py $(CURDIR)
