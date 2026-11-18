#pragma once

#include "MediaPortalSession.h"
#include "MediaUploadScreen.h"

// Draws the upload screen in the 1280x720 composition canvas (same space as the Settings page): a scannable
// QR, the same address as text, the portal's job state and an Exit button. Pure presentation.
void drawMediaUploadScreen(const uploadscreen::Model& model, const mediaportal::Status& st, bool processRunning, bool everStarted, bool maintenance = false);
