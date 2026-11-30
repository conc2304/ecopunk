#pragma once
#include "VideoEffectParameters.h"
#include "ofMain.h"
#include "Quadrant.h"
#include "ShaderLibrary.h"
#include "TriggerBus.h"
#include "LFOBank.h"
#include <array>
#include <utility>
#include <vector>
#include <string>

namespace quadrantcrosshair {

class QuadrantManager {
public:
    // Composition style - what the quadrants play and how they relate, independent of where the
    // crosshair is. All/Independent is the original behaviour (the standalone sketch never changes it).
    //   Linework: the shader deck is restricted to line-art effects.
    //   Relay:    one baton - a single quadrant at a time takes a shader, handing on to the next
    //             quadrant (0,1,3,2: clockwise) every few seconds; trigger re-deals are ignored.
    enum class Theme { All, Linework };
    enum class Behavior { Independent, Relay };
    void setStyle(Theme theme, Behavior behavior);
    Theme theme() const { return theme_; }
    Behavior behavior() const { return behavior_; }

    void setup(ShaderLibrary* lib);
    // Fresh composition without reallocating the quadrants' FBOs: idle
    // slots, cleared erosion, re-shuffled decks, staggered silences, new
    // scale ranges, no contraction or pending trigger effects. setup() ends
    // with this.
    void resetComposition();
    void update(float dt, const CrosshairState& state,
                const LFOBank& lfo, ofTexture& gridTex,
                ofTexture& motionTex, ofTexture& motionDelayedTex);
    // Once per frame, after update() and before draw(), outside any bound FBO.
    void accumulateErosion(const ofTexture& videoTex) { for (auto& q : quads) q.accumulateErosion(videoTex); }
    void draw(const ofTexture& videoTex, glm::vec2 videoSize);
    void drawHUD();
    void setVideoBrightness(float b) { videoBrightness = b; }
    void resetErosion() { for (auto& q : quads) q.resetErosion(); }
    void resize(int w, int h) { for (auto& q : quads) q.resize(w, h); }
    void onTrigger(const TriggerEvent& e);
    void setVideoPixels(const ofPixels* px);

    // Expansion contraction crossfade — called by ofApp when TRAVEL_BACK begins
    void beginContraction(int quadrantID);

    struct QuadrantTelemetry {
        std::string phase;        // "ONLINE", "QUIET PHASE", "STANDBY"
        std::string activeShader; // current shader name, or ""
        float dwellProgress;      // 0–1
    };
    QuadrantTelemetry getTelemetry(int quadId) const;

private:
    std::array<Quadrant, 4> quads;

    std::vector<std::string> shaderPool = {
        "desaturate", "invert", "recolor", "threshold",
        "dither", "solarize", "scanlines", "channelshift", "motion_effect",
        "hue_rotate", "ascii_solarpunk",
        // nature pack (temporal_trails excluded — needs per-quadrant FBO)
        "bioluminescence", "chromatic_aberration", "edge_glow",
        "ink_outlines", "pixel_drift", "water_refraction", // pixel_sorting demoted 2026-11-30
        // cpu-side effects
        "ridgeline"
    };

    // Full pool (above) vs the themed subset; shaderPool is whichever is active.
    const std::vector<std::string> fullPool = shaderPool;
    Theme    theme_    = Theme::All;
    Behavior behavior_ = Behavior::Independent;
    int      relayHead  = 0;     // next quadrant to take the baton
    float    relayTimer = 0.f;   // seconds until the baton passes

    enum class CyclePhase { PLAYING, SILENCING, READY };

    struct CycleState {
        CyclePhase               phase            = CyclePhase::READY;
        float                    silenceAcc       = 0.f;
        float                    silenceDur       = 0.f;
        std::string              lastShader;
        std::vector<std::string> deck;             // shuffled queue — pop from back
        std::string              savedShader;      // shader interrupted by a trigger
        float                    savedDwellRemain = 0.f;
        bool                     resumePending    = false;
    };
    std::array<CycleState, 4> cycleStates;

    bool  velHighActive    = false;
    float videoBrightness  = 0.5f;
    const ofPixels* currentVideoPixels = nullptr; // non-owning; updated each frame via setVideoPixels

    // Expansion contraction crossfade state
    float contractionT        = 0.f;
    float contractionDuration = 3.f;
    bool  contracting         = false;
    int   expandedQuadrant    = -1;

    struct PendingEffect {
        float        delay;
        int          quadId;
        TriggerID    triggerId;
        bool         triggerActive;
        float        intensity;
        int          quadrantHint;
    };
    std::vector<PendingEffect> pending;

    std::array<float, 4>       scaleChangeAcc = {};
    std::array<float, 4>       scaleChangeDur = {};

    std::vector<int>           selectQuads(int primary);
    void                       scheduleEffect(const std::vector<int>& quads, const TriggerEvent& e);
    void                       applyTriggerToQuad(int quadId, const TriggerEvent& e);
    // fade/dwell < 0 -> the normal random fade 15-30 s / dwell 54-72 s.
    void                    kickRandomShader(int quadId, float fadeSecs = -1.f, float dwellSecs = -1.f);
    std::string             pickNextShader(int quadId);
    float                   computeSilenceDuration(int quadId);
    std::pair<float,float>  chooseDitherParams();
    videoeffects::VideoEffectParameters chosenHueSettings; // from the last chooseHueRotateParams()
    std::pair<float,float>  chooseHueRotateParams();
    std::pair<float,float>  pickScaleRange();
};

} // namespace quadrantcrosshair
