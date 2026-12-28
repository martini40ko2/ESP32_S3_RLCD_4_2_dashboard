#include "ui_primitives.h"
#include "board_config.h"
#include <math.h>

static const uint8_t digitData[10] = {
  0b00111111, // 0
  0b00000110, // 1
  0b01011011, // 2
  0b01001111, // 3
  0b01100110, // 4
  0b01101101, // 5
  0b01111101, // 6
  0b00000111, // 7
  0b01111111, // 8
  0b01101111  // 9
};

void drawHSeg(int x, int y, int l, int t) {
  int t2 = t / 2;
  display.drawBox(x + t2, y - t2, l - 2 * t2, t);
  display.drawTriangle(x,         y, x + t2,          y - t2, x + t2,          y - t2 + t - 1);
  display.drawTriangle(x + l - 1, y, x + l - 1 - t2,  y - t2, x + l - 1 - t2,  y - t2 + t - 1);
}

void drawVSeg(int x, int y, int l, int t) {
  int t2 = t / 2;
  display.drawBox(x - t2, y + t2, t, l - 2 * t2);
  display.drawTriangle(x, y,         x - t2, y + t2,          x - t2 + t - 1, y + t2);
  display.drawTriangle(x, y + l - 1, x - t2, y + l - 1 - t2,  x - t2 + t - 1, y + l - 1 - t2);
}

void drawDigit(int x, int y, int d, int w, int h, int t) {
  if (d < 0 || d > 9) return;   // digitData[10]; poza zakresem to UB
  uint8_t seg = digitData[d];
  int gap = 2;
  display.setDrawColor(1);
  if (seg & 0x01) drawHSeg(x + gap, y,               w - 2*gap, t); // Top
  if (seg & 0x02) drawVSeg(x + w,   y + gap,          h/2 - gap - gap/2, t); // Top-right
  if (seg & 0x04) drawVSeg(x + w,   y + h/2 + gap/2,  h/2 - gap - gap/2, t); // Bot-right
  if (seg & 0x08) drawHSeg(x + gap, y + h,            w - 2*gap, t); // Bottom
  if (seg & 0x10) drawVSeg(x,       y + h/2 + gap/2,  h/2 - gap - gap/2, t); // Bot-left
  if (seg & 0x20) drawVSeg(x,       y + gap,          h/2 - gap - gap/2, t);  // Top-left
  if (seg & 0x40) drawHSeg(x + gap, y + h/2,          w - 2*gap, t); // Middle
}

// Wypisuje tekst wyśrodkowany w poziomie na całej szerokości ekranu.
// Font musi ustawić wywołujący — getStrWidth() zależy od aktywnego fontu.
void drawCenteredText(int baselineY, const char* text) {
  display.setCursor((DISPLAY_W - display.getStrWidth(text)) / 2, baselineY);
  display.print(text);
}

void setTempFont(const char* text, int maxWidth, int& outWidth) {
  static const uint8_t* const candidates[] = {
    u8g2_font_logisoso46_tn, u8g2_font_logisoso38_tn, u8g2_font_logisoso30_tn
  };
  for (uint8_t i = 0; i < 3; i++) {
    display.setFont(candidates[i]);
    outWidth = display.getStrWidth(text);
    if (outWidth + 28 <= maxWidth) return;
  }
}

// Strzałka wiatru: deg = kierunek, Z KTÓREGO wieje (OWM), grot w stronę deg+180.
void drawWindArrow(int cx, int cy, int r, int windDeg) {
  const float a = (windDeg + 180.0f) * DEG_TO_RAD;
  const int dx = (int)lroundf(sinf(a) * r);
  const int dy = (int)lroundf(-cosf(a) * r);
  display.setDrawColor(1);
  display.drawLine(cx - dx / 2, cy - dy / 2, cx + dx / 2, cy + dy / 2);
  const float h1 = a + 2.6f, h2 = a - 2.6f;
  const int tipX = cx + dx / 2, tipY = cy + dy / 2;
  display.drawLine(tipX, tipY, tipX - (int)lroundf(sinf(h1) * 6), tipY + (int)lroundf(cosf(h1) * 6));
  display.drawLine(tipX, tipY, tipX - (int)lroundf(sinf(h2) * 6), tipY + (int)lroundf(cosf(h2) * 6));
}

// -----------------------------------------------------------------------------
// DRAW: PANEL NAGŁÓWKA (wspólny dla trybu serwisowego i konfiguracji)
// -----------------------------------------------------------------------------
void drawInfoPanelHeader(const char* title, int iconY, int titleY) {
  display.setDrawColor(1);
  display.drawFrame(10, 10, 380, 280);
  display.drawFrame(12, 12, 376, 276);

  display.setFont(u8g2_font_open_iconic_embedded_6x_t);
  int iconW = display.getStrWidth("C");
  display.setCursor((DISPLAY_W - iconW) / 2, iconY);
  display.print("C");

  display.setFont(u8g2_font_helvB18_tf);
  display.setCursor((DISPLAY_W - display.getStrWidth(title)) / 2, titleY);
  display.print(title);
}

void drawExitHint(int y) {
  display.setFont(u8g2_font_helvB08_tf);
  drawCenteredText(y, "[ Press KEY to return ]");
}
