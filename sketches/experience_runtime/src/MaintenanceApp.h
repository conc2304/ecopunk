#pragma once

#include "InputRouter.h"
#include "MediaImportScreen.h"
#include "MediaPortalSession.h"
#include "MediaUploadScreen.h"

#include "ofMain.h"

// Maintenance shell: the SAME binary, started by tools/supervisor/ecopunk_supervisor.sh with
// EXPERIENCE_RUNTIME_MAINTENANCE=1 while the experience is NOT running. It builds no ExperienceRuntime, no
// scenes, no video decoders, no shaders - the operating system has already taken all of those back when the
// experience exited - and hosts exactly one job screen, chosen by the marker file the experience left behind:
//   "import"  Import Media: processes the clips staged from a USB drive (tools/media-import, --mode process)
//   otherwise the upload portal (tools/media-portal, --pipeline publish)
// Exiting it ends the process; the supervisor then starts the experience, which reads the catalog fresh.
// Nothing in the frozen scene/runtime contracts is touched.
class MaintenanceApp : public ofBaseApp {
public:
	void setup() override;
	void update() override;
	void draw() override;
	void keyPressed(int key) override;
	void exit() override;

private:
	void finish(int code);
	bool importMode_ = false;

	// upload portal
	mediaportal::Session portal_;
	uploadscreen::Model screen_;
	mediaportal::Status startFailure_;
	// media import
	mediaimport::Model importScreen_;
	mediaimport::Status importStatus_;

	InputRouter input_;
	bool everStarted_ = false;
	bool finishing_ = false;
	double closeRequestedAt_ = -1.0;
	double lastOkAt_ = -1.0;
};
