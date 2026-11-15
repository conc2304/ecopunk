#include "ofMain.h"
#include "ofApp.h"
#include <cstdlib>

int main() {
	ofGLWindowSettings settings;
	int w = 1280, h = 720;
	if (const char* s = std::getenv("OL_SIZE")) std::sscanf(s, "%dx%d", &w, &h);
	settings.setSize(w, h);
	settings.windowMode = OF_WINDOW;
	ofCreateWindow(settings);
	return ofRunApp(new ofApp());
}
