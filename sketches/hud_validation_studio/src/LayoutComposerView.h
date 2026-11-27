#pragma once

// ============================================================================
// LayoutComposerView — Validation Studio ONLY, experimental HUD Layout
// Composer UI (toggle with 'l').
//
// Tooling-only. It never calls any HudWireframeRenderer mutator, never draws
// through the production HUD path, and never writes any file outside
// tools/hud-layout-composer/experiments/ (and captures/ for screenshots). It
// renders a lightweight, scaled design visualization (rectangles on a 2D view
// transform) — NO FBO sized to the target surface is ever allocated. All
// input handling lives here and is only reachable from the Studio's ofApp.
// ============================================================================

#include "HudLayoutComposer.h"
#include "HudLayoutProfile.h"
#include "ofMain.h"

#include <functional>

#include <string>
#include <vector>

class LayoutComposerView {
public:
	// Footprints come from the canonical catalog (width/height + canonical x/y at 1280x720).
	void setup(std::vector<hudlayout::Footprint> footprints, const std::string& sourceLabel);

	void draw();
	bool mousePressed(int x, int y, int button);
	bool mouseDragged(int x, int y, int button);
	bool mouseReleased(int x, int y, int button);
	bool mouseScrolled(int x, int y, float scrollY);
	// Returns true when the key was consumed (always, except the composer-toggle key handled by the caller).
	bool keyPressed(int key);
	bool textFieldFocused() const { return focus_ != FieldId::None; }

	hudlayout::LayoutModel& model() { return model_; }
	const hudlayout::LayoutModel& model() const { return model_; }
	void fitView();
	void select(const std::string& id) { selected_ = id; }
	std::pair<double, double> surfaceToScreen(double sx, double sy) const { return view_.toScreen(sx, sy); }
	double viewScale() const { return view_.scale(); }
	void zoomAt(double factor, double px, double py) { view_.zoomAt(factor, px, py); }

	// Persistence (files under tools/hud-layout-composer/experiments/).
	bool saveCurrent();                       // <sanitized profileName>.json
	bool loadFile(const std::string& fileName); // fileName only, no directories
	std::string experimentsDir() const;
	// Experiment -> production profile conversion (validated through hudpresent::parseLayoutProfile).
	void setCatalog(const hudpresent::HudRegionCatalog* catalog) { catalog_ = catalog; }
	bool exportProductionProfile();           // assets/hud/layout-profiles/<id>.json
	void restoreLastSession();                // reload the last saved/loaded experiment, if any

	std::string screenshotFileName() const;   // captures/layout_composer_<profile>_<W>x<H>.png

	static constexpr double kSafeMargin = 12.0;

private:
	enum class FieldId { None, Profile, SurfW, SurfH, PosX, PosY };
	struct Button {
		std::string label;
		ofRectangle rect;
		std::function<void()> action;
		bool enabled = true;
	};

	// layout
	static ofRectangle sidebarRect() { return {0, 0, 250, 720}; }
	static ofRectangle inspectorRect() { return {930, 0, 350, 720}; }
	static ofRectangle viewRect() { return {250, 24, 680, 586}; }
	static ofRectangle issueRect() { return {250, 610, 680, 110}; }

	void syncFields();
	void commitField();
	void cancelField();
	void applySurface(int w, int h);
	void refreshFileList();
	void setMessage(const std::string& m, bool error);

	void drawView(const std::vector<hudlayout::Issue>& issues);
	void drawSidebar(const std::vector<hudlayout::Issue>& issues);
	void drawInspector(const std::vector<hudlayout::Issue>& issues);
	void drawIssueStrip(const std::vector<hudlayout::Issue>& issues);
	void drawField(FieldId id, float x, float y, float w, const std::string& label);
	void addButton(const std::string& label, float x, float y, float w, std::function<void()> action, bool enabled = true);
	void drawDashedRect(const ofRectangle& r, float dash);

	hudlayout::LayoutModel model_;
	hudlayout::SurfaceLimits limits_;
	hudlayout::ViewTransform view_;
	bool viewFitted_ = false;
	hudlayout::Size fittedFor_;

	std::string selected_; // region ID, kShellRow, or ""
	static const char* kShellRow;

	// drag state
	bool dragging_ = false;
	bool panning_ = false;
	double grabDX_ = 0, grabDY_ = 0;
	int lastMouseX_ = 0, lastMouseY_ = 0;

	// text fields
	FieldId focus_ = FieldId::None;
	std::string fieldText_[6];
	bool fieldFresh_ = false; // first keystroke replaces the whole field

	std::vector<Button> buttons_;
	std::vector<std::pair<ofRectangle, std::string>> rowHits_;
	std::vector<std::pair<ofRectangle, FieldId>> fieldHits_;

	std::vector<std::string> files_;
	int fileIndex_ = -1;

	const hudpresent::HudRegionCatalog* catalog_ = nullptr;
	std::string sourceLabel_;
	std::string message_;
	bool messageError_ = false;
	bool restored_ = false;
};
