#pragma once

#include "MediaImportScreen.h"

// Draws Admin > Media Management > Import Media in the 1280x720 composition canvas. Pure presentation of the
// import service's record; the focus cursor comes from the model. `maintenance` changes only the wording.
void drawMediaImportScreen(const mediaimport::Model& model, const mediaimport::Status& st, bool processRunning, bool everStarted, bool maintenance);
