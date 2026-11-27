#pragma once

#include "ofMain.h"
#include "ExperienceRuntime.h"

// Thin ofApp: forwards the openFrameworks callback surface into ExperienceRuntime and nothing else.
// Per the implementation prompt: "ofApp may own the openFrameworks callback surface, but it must not become
// the long-term location for scene management, FBO ownership, command routing, or telemetry logic."
class ofApp : public ofBaseApp {
public:
	void setup() override;
	void update() override;
	void draw() override;
	void exit() override;

	void keyPressed(int key) override;
	void mousePressed(int x, int y, int button) override;

private:
	ExperienceRuntime runtime;
};
