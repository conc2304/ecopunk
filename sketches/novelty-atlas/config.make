# Novelty Atlas standalone. Compiles the shared sources the canonical VideoEffectService needs (video-effects plus the
# top-level motion-extraction / ridgeline helpers its catalog links against) so the Lens, Contact Sheet and Differential
# compositions can use shared effects. Runtime/HUD/scene trees are excluded; the header-only atlas code is reached via -I.
OF_ROOT = ../../../../..
PROJECT_EXTERNAL_SOURCE_PATHS = ../../shared/src
PROJECT_EXCLUSIONS = ../../shared/src/video-playback% ../../shared/src/video-effects/test% ../../shared/src/hud-compositor% ../../shared/src/hud-compositor-test% ../../shared/src/hud-runtime% ../../shared/src/hud% ../../shared/src/hud_overlay% ../../shared/src/scene% ../../shared/src/crt-phosphor% ../../shared/src/temporal-seismograph% ../../shared/src/phosphor-contours% ../../shared/src/optical-lens% ../../shared/src/novelty-atlas%
PROJECT_CFLAGS = -I../../shared/src/novelty-atlas

# Synced copy of the shared whitelist/blacklist pack (DEC-021).
Release Debug: sync-video-effect-assets
.PHONY: sync-video-effect-assets
sync-video-effect-assets:
	@python3 ../../scripts/sync-video-effect-assets.py $(CURDIR)
