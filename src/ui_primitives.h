#pragma once
#include <U8g2lib.h>

void drawDigit(int x, int y, int d, int w, int h, int t);
void drawCenteredText(int baselineY, const char* text);
void drawWindArrow(int cx, int cy, int r, int windDeg);
void setTempFont(const char* text, int maxWidth, int& outWidth);
void drawInfoPanelHeader(const char* title, int iconY, int titleY);
void drawExitHint(int y);
