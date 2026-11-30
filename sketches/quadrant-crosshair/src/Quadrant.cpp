#include "Quadrant.h"
#include "DefaultVideoEffectCatalog.h"
#include "SharedEffectKnowledge.h"
#include "VideoEffectRegistry.h"
#include "VideoEffectTypes.h"
#include <algorithm>
#include "QCCanvas.h"

namespace quadrantcrosshair {

namespace {
	float sampleAverageBrightness(const ofPixels& px) {
		int W = px.getWidth(), H = px.getHeight();
		if (W <= 0 || H <= 0) return 0.5f;
		float sum = 0.f; int n = 0;
		const int STEP = 32;
		for (int y = 0; y < H; y += STEP)
			for (int x = 0; x < W; x += STEP) {
				auto c = px.getColor(x, y);
				sum += 0.299f * c.r + 0.587f * c.g + 0.114f * c.b;
				n++;
			}
		return n > 0 ? sum / (n * 255.f) : 0.5f;
	}

	// Lazily-built, process-lifetime registry of the canonical Contract-A
	// single-pass catalog — see Quadrant::drawWithEffect()'s fallback branch.
	// Mirrors shared/src/VideoRegionEffectRenderer.cpp's identical helper.
	const videoeffects::VideoEffectRegistry& quadrantCatalogRegistry() {
		static videoeffects::VideoEffectRegistry registry = [] {
			videoeffects::VideoEffectRegistry r;
			videoeffects::registerSinglePassEffects(r);
			return r;
		}();
		return registry;
	}
}

namespace {
	// dither and hue_rotate are randomized by QuadrantManager, which chooses
	// their settings; every other effect keeps its look until whitelisted.
	videoeffects::VideoEffectParameters chosenAtPush(const std::string& name) {
		if (name == "dither" || name == "hue_rotate") return {};
		return videoeffects::chooseFixedLookSettings(name);
	}
}

void Quadrant::setup(int id_, ofRectangle region_, ShaderLibrary* lib_) {
    id        = id_;
    region    = region_;
    shaderLib = lib_;
    lastCx    = region.x + region.width  * 0.5f;
    lastCy    = region.y + region.height * 0.5f;

    ofFbo::Settings s;
    s.width          = (int)canvasWidth();
    s.height         = (int)canvasHeight();
    s.internalformat = GL_RGBA;
    s.useDepth       = false;
    fbo_read.allocate(s);
    fbo_write.allocate(s);
    fbo_read.begin();  ofClear(0, 0, 0, 255); fbo_read.end();
    fbo_write.begin(); ofClear(0, 0, 0, 255); fbo_write.end();
    erosionReady = true;
}

void Quadrant::setScaleConfig(float min, float max, float seed) {
    scaleMin       = min;
    scaleMax       = max;
    targetScaleMin = min;
    targetScaleMax = max;
    scaleNoiseSeed = seed;
    currentScale   = (min + max) * 0.5f;
}

void Quadrant::setScaleTarget(float min, float max) {
    targetScaleMin = min;
    targetScaleMax = max;
}

void Quadrant::setSlotSettings(const std::string& effect, const videoeffects::VideoEffectParameters& settings) {
    for (auto& slot : slots)
        if (slot.state == ShaderSlot::State::FADE_IN && slot.name == effect) slot.settings = settings;
}

void Quadrant::updateSlot(ShaderSlot& slot, float dt) {
    using State = ShaderSlot::State;
    switch (slot.state) {
        case State::FADE_IN:
            slot.alpha += dt / slot.fadeDur;
            if (slot.alpha >= 1.f) {
                slot.alpha    = 1.f;
                slot.state    = State::ACTIVE;
                slot.dwellAcc = 0.f;
            }
            break;
        case State::ACTIVE:
            slot.dwellAcc  += dt;
            slot.noiseTime += dt;
            if (slot.dwellAcc >= slot.dwellDur)
                slot.state = State::FADE_OUT;
            break;
        case State::FADE_OUT:
            slot.alpha -= dt / slot.fadeDur;
            if (slot.alpha <= 0.f)
                slot.clear();
            break;
        case State::IDLE:
            break;
    }
    if (slot.state == State::ACTIVE) {
        // Noise is loud at the dwell edges (first/last 20%) and silent at centre,
        // so the full-opacity "rest" window feels genuinely still.
        float dwellProg = slot.dwellAcc / slot.dwellDur;
        float edgeFactor;
        if (dwellProg < 0.2f)
            edgeFactor = 1.f - dwellProg / 0.2f;
        else if (dwellProg > 0.8f)
            edgeFactor = (dwellProg - 0.8f) / 0.2f;
        else
            edgeFactor = 0.f;

        float noise    = ofNoise(slot.noiseSeed + slot.noiseTime * 0.08f);
        float noiseAmt = ofMap(noise, 0.f, 1.f, -0.15f * edgeFactor, 0.15f * edgeFactor);
        slot.drawnAlpha = ofClamp(slot.alpha + noiseAmt, 0.05f, 1.f);
    } else {
        // Smooth ease-in-out on the linear fade progress
        float p = slot.alpha;
        slot.drawnAlpha = p * p * (3.f - 2.f * p);
    }
}

void Quadrant::update(float dt, float cx, float cy) {
    lastCx = cx;
    lastCy = cy;

    timeAccum += dt;
    float t = timeAccum;

    scaleMin += (targetScaleMin - scaleMin) * 0.5f * dt;
    scaleMax += (targetScaleMax - scaleMax) * 0.5f * dt;

    currentScale = ofMap(
        ofNoise(t * 0.03f + scaleNoiseSeed),
        0, 1, scaleMin, scaleMax
    );

    float wScale = canvasWidth()  / 1280.f;
    float hScale = canvasHeight() / 720.f;
    morphOffX = ofMap(ofNoise(t * 0.018f + id * 9.1f),         0, 1, -25.f * wScale,  25.f * wScale);
    morphOffY = ofMap(ofNoise(t * 0.018f + id * 9.1f + 77.f),  0, 1, -25.f * hScale,  25.f * hScale);
    morphW    = ofMap(ofNoise(t * 0.012f + id * 6.3f + 155.f), 0, 1, -50.f * wScale,  50.f * wScale);
    morphH    = ofMap(ofNoise(t * 0.012f + id * 6.3f + 233.f), 0, 1, -50.f * hScale,  50.f * hScale);
    cropOffX  = ofMap(ofNoise(t * 0.022f + id * 4.7f + 311.f), 0, 1, -70.f * wScale,  70.f * wScale);
    cropOffY  = ofMap(ofNoise(t * 0.022f + id * 4.7f + 389.f), 0, 1, -70.f * hScale,  70.f * hScale);

    for (auto& slot : slots)
        updateSlot(slot, dt);

    // Rebuild ridgeline geometry whenever the effect is live and pixels are fresh.
    if (videoPixels && videoPixels->isAllocated()) {
        bool active = false;
        for (const auto& slot : slots)
            if (!slot.isIdle() && slot.name == "ridgeline") { active = true; break; }
        if (active) {
            int W = (int)canvasWidth(), H = (int)canvasHeight();
            if (W != ridgelineW || H != ridgelineH) {
                ridgelineRenderer.setup(W, H);
                ridgelineW = W;
                ridgelineH = H;
            }
            ridgelineRenderer.update(*videoPixels);
        }
    }
}

void Quadrant::accumulateErosion(const ofTexture& videoTex) {
    // Off-screen erosion accumulation pass. Runs during update, never inside
    // another bound FBO: ofFbo::end() resets the renderer's render surface to
    // the window, so nesting this pass inside ExperienceRuntime's scene FBO
    // flipped every later orientation-dependent draw that frame (the HUD
    // layer's bitmap-string labels rendered upside down).
    if (!erosionReady || !shaderLib->has("erosion")) return;
    fbo_write.begin();
    ofShader& er = shaderLib->get("erosion");
    er.begin();
    er.setUniformTexture("accumulated", fbo_read.getTexture(), 0);
    er.setUniformTexture("videoFrame",  videoTex,              1);
    er.setUniform1f("decayRate",  decayRate);
    er.setUniform1f("videoAlpha", videoAlpha);
    // Draw via accumulated texture so vert.glsl receives correct texcoords
    ofSetColor(255);
    fbo_read.getTexture().draw(0, 0, fbo_write.getWidth(), fbo_write.getHeight());
    er.end();
    fbo_write.end();
    std::swap(fbo_read, fbo_write);
}

void Quadrant::draw(const ofTexture& videoTex, glm::vec2 videoSize) {
    // Guard: zero-width/height scissor rects cause GL errors on VideoCore IV
    if (region.width < 2.f || region.height < 2.f) return;

    float rx = region.x + morphOffX;
    float ry = region.y + morphOffY;
    float rw = std::max(region.width  + morphW, 1.f);
    float rh = std::max(region.height + morphH, 1.f);

    // (Erosion accumulation runs in accumulateErosion(), before any draw.)

    // ── Draw to screen (scissor-clipped) ─────────────────────────────────
    // Use exact region bounds (not morphed) so scissor edges stay flush with crosshair lines.
    // Morph offsets still animate the draw position inside the clipped area.
    // glScissor takes framebuffer rows. The window framebuffer's rows run
    // bottom-up relative to the canvas, so the rect is flipped there. An
    // ofFbo bound with its default matrix flip (ExperienceRuntime's scene
    // FBO) stores canvas row y at FBO row y — flipping there clips each
    // quadrant to its vertically mirrored region.
    GLint boundFramebuffer = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &boundFramebuffer);
    const float scissorY = boundFramebuffer != 0 ? region.y : canvasHeight() - region.y - region.height;
    glEnable(GL_SCISSOR_TEST);
    glScissor(
        (GLint)region.x,
        (GLint)scissorY,
        (GLint)region.width,
        (GLint)region.height
    );

    // Layer 1: Erosion FBO — ghost/accumulation base
    if (erosionReady) {
        ofPushMatrix();
        ofTranslate(lastCx, lastCy);
        ofScale(currentScale);
        ofTranslate(-lastCx, -lastCy);
        ofSetColor(255);
        fbo_read.getTexture().draw(rx, ry, rw, rh);
        ofPopMatrix();
    }

    // Layer 2: Raw video — same transform as shaders, sits cleanly between ghost and effect
    ofPushMatrix();
    ofTranslate(lastCx, lastCy);
    ofScale(currentScale);
    ofTranslate(-lastCx, -lastCy);
    ofSetColor(255);
    videoTex.draw(cropOffX, cropOffY, videoSize.x, videoSize.y);
    ofPopMatrix();

    // Layer 3: Shader effects alpha-fade in over the raw video
    ofEnableAlphaBlending();
    for (auto& slot : slots) {
        if (slot.isIdle() || slot.drawnAlpha <= 0.f) continue;
        if (slot.name == "ridgeline") {
            // CPU-side renderer: draws full canvas (0,0→W,H), clipped by the
            // active GL scissor to this quadrant's region.
            if (ridgelineW > 0 && ridgelineH > 0) {
                // RidgelineRenderer::draw() (shared) takes a non-const pointer but
                // only binds/draws the texture.
                ofTexture* overlayTex = ridgelineRenderer.getParams().overlayMode ? const_cast<ofTexture*>(&videoTex) : nullptr;
                ridgelineRenderer.draw(overlayTex, slot.drawnAlpha);
            }
        } else {
            drawWithEffect(videoTex, videoSize, slot.name, slot.drawnAlpha, lastCx, lastCy, slot.ditherArc, slot.ditherPx, slot.hueOffset, slot.hueSpeed, slot.settings);
        }
    }
    ofDisableAlphaBlending();

    glDisable(GL_SCISSOR_TEST);
}

bool Quadrant::pushShader(const std::string& name, float fadeSecs, float dwellSecs) {
    using State = ShaderSlot::State;
    for (auto& slot : slots) {
        if (slot.state == State::IDLE) {
            slot.name       = name;
            slot.settings   = chosenAtPush(name);
            slot.fadeDur    = fadeSecs;
            slot.dwellDur   = dwellSecs;
            slot.alpha      = 0.f;
            slot.drawnAlpha = 0.f;
            slot.dwellAcc   = 0.f;
            slot.noiseTime  = 0.f;
            slot.noiseSeed  = ofRandom(0.f, 1000.f);
            slot.state      = State::FADE_IN;
            return true;
        }
    }
    for (auto& slot : slots) {
        if (slot.state == State::FADE_OUT) {
            slot.name       = name;
            slot.settings   = chosenAtPush(name);
            slot.fadeDur    = fadeSecs;
            slot.dwellDur   = dwellSecs;
            slot.alpha      = 0.f;
            slot.drawnAlpha = 0.f;
            slot.dwellAcc   = 0.f;
            slot.noiseTime  = 0.f;
            slot.noiseSeed  = ofRandom(0.f, 1000.f);
            slot.state      = State::FADE_IN;
            return true;
        }
    }
    return false;
}

void Quadrant::clearShaders(float fadeSecs) {
    using State = ShaderSlot::State;
    for (auto& slot : slots) {
        if (slot.state == State::FADE_IN || slot.state == State::ACTIVE) {
            slot.state   = State::FADE_OUT;
            slot.fadeDur = fadeSecs;
        }
    }
}

void Quadrant::drawWithEffect(const ofTexture& tex, glm::vec2 videoSize,
                               const std::string& effect, float alpha,
                               float cx, float cy,
                               float ditherArc, float ditherPx,
                               float hueOffset, float hueSpeed,
                               const videoeffects::VideoEffectParameters& settings) {
    bool useShader = (effect != "passthrough" && shaderLib->has(effect));

    if (useShader) {
        ofShader& sh = shaderLib->get(effect);
        sh.begin();
        sh.setUniformTexture("tex",  tex, 0);  // legacy shaders
        sh.setUniformTexture("tex0", tex, 0);  // nature pack shaders
        sh.setUniform2f("resolution", canvasWidth(), canvasHeight());
        if (effect == "dither") {
            // arc and px are frozen per-slot at push time; only opacity follows the lifecycle.
            // ditherPx is stored in reference pixels (1280px width); scale to actual screen pixels.
            float wScale = canvasWidth() / 1280.f;
            sh.setUniform1f("alpha",         ditherArc);
            sh.setUniform1f("opacity",       alpha);
            sh.setUniform1f("maxPixelation", ditherPx * wScale);
        } else {
            sh.setUniform1f("alpha", alpha);
        }
        if (gridTex)          sh.setUniformTexture("gridState",        *gridTex,          3);
        if (motionTex)        sh.setUniformTexture("motionTex",        *motionTex,        4);
        if (motionDelayedTex) sh.setUniformTexture("motionDelayedTex", *motionDelayedTex, 5);
        sh.setUniform1f("motionGamma",      1.0f);
        sh.setUniform1i("blendMode",        0);
        sh.setUniform1i("motionSourceMode", motionSourceMode);
        bindUniforms(sh);

        // Fixed-literal nature-pack effects (no per-instance/LFO-driven
        // variation, unlike recolor/threshold/pixel_sorting's threshold via
        // bindUniforms() or hue_rotate/dither's function-parameter-driven
        // state below) — bound generically from the canonical catalog
        // (shared/src/video-effects/catalog/DefaultVideoEffectCatalog.h)
        // instead of duplicating these same literals a fifth time (see
        // docs/shader-effect-system-probe.md §10's duplication finding,
        // which named this exact function as one of the four/five copies).
        // "alpha" is skipped here — already bound generically above.
        if (effect == "bioluminescence" || effect == "chromatic_aberration" || effect == "edge_glow"
            || effect == "ink_outlines" || effect == "pixel_drift" || effect == "water_refraction"
            || effect == "ascii_solarpunk") {
            const videoeffects::VideoEffectDefinition * def = quadrantCatalogRegistry().getDefinition(effect);
            if (def != nullptr) {
                for (const auto & param : def->params) {
                    if (param.id == "alpha") continue;
                    switch (param.type) {
                        case videoeffects::VideoEffectParameterType::Float:
                            sh.setUniform1f(param.id, videoeffects::asFloat(param.defaultValue));
                            break;
                        case videoeffects::VideoEffectParameterType::Int:
                            sh.setUniform1i(param.id, videoeffects::asInt(param.defaultValue));
                            break;
                        case videoeffects::VideoEffectParameterType::Bool:
                            sh.setUniform1i(param.id, videoeffects::asBool(param.defaultValue) ? 1 : 0);
                            break;
                        case videoeffects::VideoEffectParameterType::Vec3: {
                            glm::vec3 v = videoeffects::asVec3(param.defaultValue);
                            sh.setUniform3f(param.id, v.x, v.y, v.z);
                            break;
                        }
                        default:
                            break;
                    }
                }
                sh.setUniform1f("time", timeAccum);
            }
        }
        if (effect == "pixel_sorting") {
            sh.setUniform1f("rangePx",   12.0f);
            sh.setUniform1f("direction", 0.0f);
            sh.setUniform1f("intensity", 1.0f);
            // threshold is LFO-driven via bindUniforms
        }
        if (effect == "hue_rotate") {
            sh.setUniform1f("hueOffset",      hueOffset);
            sh.setUniform1f("hueSpeed",       hueSpeed);
            sh.setUniform1f("time",           timeAccum);
            sh.setUniform1f("saturationMult", 1.0f);
            sh.setUniform1f("valueMult",      1.0f);
        }
        if (effect == "heatmap_recolor") {
            sh.setUniform1f("intensity", 1.0f);
            sh.setUniform1f("gamma", 0.9f);
            sh.setUniform1f("minLuminance", 0.05f);
            sh.setUniform1f("maxLuminance", 0.95f);
            sh.setUniform1i("palette", 0);
            sh.setUniform1i("reverse", 0);
        }
        // Chosen settings over the values above, except those this scene
        // drives itself (lifecycle alpha, LFO threshold/shift/tint).
        videoeffects::applySettingsUniforms(sh, settings, { "alpha", "threshold", "shift", "tint" });
    }

    ofPushMatrix();
    ofTranslate(cx, cy);
    ofScale(currentScale);
    ofTranslate(-cx, -cy);
    ofSetColor(255, 255, 255, (int)(alpha * 255));
    tex.draw(cropOffX, cropOffY, videoSize.x, videoSize.y);
    ofPopMatrix();

    if (useShader) shaderLib->get(effect).end();
}

void Quadrant::drawDebugHUD(const std::string& phaseStr) const {
    using State = ShaderSlot::State;
    static const char* stateStr[] = { "IDLE", "FADE_IN", "ACTIVE", "FADE_OUT" };

    const float PAD       = 8.f;
    const float LH        = 14.f;
    const float PW        = 224.f;
    const int   lineCount = 2 + (int)slots.size();  // header + slots + settings
    const float PH        = PAD * 2.f + LH * lineCount;

    // Position panel in the outer corner of the quadrant (away from the crosshair centre)
    float px, py;
    switch (id) {
        case 0: px = region.x + 6.f;                     py = region.y + 6.f;                      break;
        case 1: px = region.x + region.width  - PW - 6.f; py = region.y + 6.f;                     break;
        case 2: px = region.x + 6.f;                     py = region.y + region.height - PH - 6.f; break;
        default:px = region.x + region.width  - PW - 6.f; py = region.y + region.height - PH - 6.f;
    }

    ofEnableAlphaBlending();

    ofFill();
    ofSetColor(0, 0, 0, 160);
    ofDrawRectangle(px, py, PW, PH);

    ofNoFill();
    ofSetColor(255, 255, 255, 220);
    ofSetLineWidth(1.f);
    ofDrawRectangle(px, py, PW, PH);

    ofDisableAlphaBlending();

    ofSetColor(255);
    float tx = px + PAD;
    float ty = py + PAD + 10.f;

    ofDrawBitmapString("Q" + ofToString(id) + "  " + phaseStr, tx, ty);
    ty += LH;

    for (const auto& s : slots) {
        std::string line;
        if (s.state == State::IDLE) {
            line = "  ---  idle";
        } else {
            int pct = (int)(s.drawnAlpha * 100.f + 0.5f);
            line    = "  " + s.name + "  " + stateStr[(int)s.state] + "  " + ofToString(pct) + "%";
            if (s.state == State::ACTIVE) {
                float rem = s.dwellDur - s.dwellAcc;
                line += "  (" + ofToString(rem, 0) + "s)";
            }
        }
        ofDrawBitmapString(line, tx, ty);
        ty += LH;
    }

    // Quadrant parameter snapshot
    ofDrawBitmapString(
        "  thr:" + ofToString(threshold, 2)
      + "  shf:" + ofToString(shift, 3)
      + "  px:"  + ofToString((int)maxPixelation),
        tx, ty
    );
}

void Quadrant::resetState() {
    for (auto& slot : slots) slot.clear();
    resetErosion();
}

void Quadrant::resetErosion() {
    fbo_read.begin();  ofClear(0, 0, 0, 255); fbo_read.end();
    fbo_write.begin(); ofClear(0, 0, 0, 255); fbo_write.end();
}

void Quadrant::resize(int w, int h) {
    ofFbo::Settings s;
    s.width          = w;
    s.height         = h;
    s.internalformat = GL_RGBA;
    s.useDepth       = false;
    fbo_read.allocate(s);
    fbo_write.allocate(s);
    fbo_read.begin();  ofClear(0, 0, 0, 255); fbo_read.end();
    fbo_write.begin(); ofClear(0, 0, 0, 255); fbo_write.end();
}

void Quadrant::setDitherParams(float arc, float px) {
    using State = ShaderSlot::State;
    for (auto& slot : slots) {
        if (slot.name == "dither" &&
            (slot.state == State::FADE_IN || slot.state == State::ACTIVE)) {
            slot.ditherArc = arc;
            slot.ditherPx  = px;
            return;
        }
    }
}

void Quadrant::setHueRotateParams(float offset, float speed) {
    using State = ShaderSlot::State;
    for (auto& slot : slots) {
        if (slot.name == "hue_rotate" &&
            (slot.state == State::FADE_IN || slot.state == State::ACTIVE)) {
            slot.hueOffset = offset;
            slot.hueSpeed  = speed;
            return;
        }
    }
}

void Quadrant::bindUniforms(ofShader& sh) {
    sh.setUniform3f("tint",      tint);
    sh.setUniform1f("threshold", threshold);
    sh.setUniform1f("shift",     shift);
}

void Quadrant::initRidgelineParams(const ofPixels* px) {
    RidgelineRenderer::Params rp;
    rp.numLines       = 80;
    rp.samplesPerLine = 128;
    rp.amplitude      = ofRandom(60.f, 255.f);
    rp.spacingPct     = 0.020f;
    rp.centerYPct     = 0.470f;
    rp.marginXPct     = -0.020f;
    rp.overlayMode    = (ofRandom(1.f) < 0.5f);
    rp.flipX          = false;
    rp.flipY          = true;
    ridgelineRenderer.setParams(rp);
    ridgelineW = 0;
    ridgelineH = 0;
}

} // namespace quadrantcrosshair
