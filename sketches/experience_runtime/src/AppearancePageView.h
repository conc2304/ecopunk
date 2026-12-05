#pragma once

#include "AppearancePage.h"

// Draws the Admin > Appearance page (gallery, or the larger-preview detail) full screen at the
// 1280x720 canvas. The page model owns all state; thumbnails are loaded lazily, only for the tiles
// of the visible page (see AppearancePageView.cpp).
void drawAppearancePage(const appearance::Page& page);
// Releases every cached preview texture (call when the page closes).
void releaseAppearancePreviews();
