#pragma once
#include <U8g2lib.h>
#include <Arduino.h>
#include <time.h>

// Include PROGMEM assets copied from ESP32-C3-weather-station
#include "weathericons.h"
#include "moonphases.h"

// ──────────────────────────────────────────────────────────────
// Paletted bitmap decoder (ThingPulse/Squix78 format)
// Header: version(1), bitdepth(1), width_hi, width_lo, height_hi, height_lo
// Data: packed 2-bit pixels (left→right as MSB pairs)
// ──────────────────────────────────────────────────────────────
inline void drawPalettedBitmap(U8G2 &display, int x, int y, const char *bmp) {
  const uint8_t version = pgm_read_byte(bmp);
  const uint8_t bitdepth = pgm_read_byte(bmp + 1);
  if (version != 1 || bitdepth != 2) return;

  const uint16_t w = (pgm_read_byte(bmp + 2) << 8) | pgm_read_byte(bmp + 3);
  const uint16_t h = (pgm_read_byte(bmp + 4) << 8) | pgm_read_byte(bmp + 5);
  const int bytesPerRow = (w + 3) / 4;

  for (int row = 0; row < h; row++) {
    for (int col = 0; col < w; col++) {
      const int byteIdx = 6 + row * bytesPerRow + col / 4;
      const int shift = 6 - 2 * (col % 4);
      const uint8_t pixel = (pgm_read_byte(bmp + byteIdx) >> shift) & 0x03;
      if (pixel != 0) {
        display.drawPixel(x + col, y + row);
      }
    }
  }
}

// ──────────────────────────────────────────────────────────────
// Weather icon lookup → PROGMEM paletted bitmap pointer
// Returns full-size icon (100x100) or mini (50x50) depending on `mini`
// Supports OWM numeric codes (01, 02...) AND textual names
// ──────────────────────────────────────────────────────────────
inline const char *weatherIconBitmap(const String &icon, bool mini) {
  // OWM numeric codes (primary mapping)
  if (icon.startsWith("01"))        return mini ? minisunny         : sunny;
  if (icon.startsWith("02"))        return mini ? minipartlysunny   : partlysunny;
  if (icon.startsWith("03"))        return mini ? minipartlycloudy  : partlycloudy;
  if (icon.startsWith("04"))        return mini ? minimostlycloudy  : mostlycloudy;
  if (icon.startsWith("09"))        return mini ? minichancerain    : chancerain;   // drizzle
  if (icon.startsWith("10"))        return mini ? minirain          : rain;         // light rain
  if (icon.startsWith("11"))        return mini ? minitstorms       : tstorms;
  if (icon.startsWith("13"))        return mini ? minisleet         : snow;
  if (icon.startsWith("50"))        return mini ? minifog           : fog;
  
  // OWM textual fallback (when description or icon string contains specific text)
  if (icon.startsWith("chancerain"))      return mini ? minichancerain      : chancerain;
  if (icon.startsWith("chancesleet"))     return mini ? minichancesleet     : chancesleet;
  if (icon.startsWith("chancesnow"))      return mini ? minichancesnow      : chancesnow;
  if (icon.startsWith("chancestorms"))    return mini ? minichancestorms    : chancestorms;
  if (icon.startsWith("chanceflurries"))  return mini ? minichanceflurries  : chanceflurries;
  
  // Alternative names (if OWM description or custom code uses these)
  if (icon.startsWith("clear"))           return mini ? miniclear           : clear;
  if (icon.startsWith("cloudy"))          return mini ? minicloudy          : cloudy;
  if (icon.startsWith("hazy"))            return mini ? minihazy            : hazy;
  if (icon.startsWith("flurries"))        return mini ? miniflurries        : flurries;
  if (icon.startsWith("sleet"))           return mini ? minisleet           : sleet;
  if (icon.startsWith("snow"))            return mini ? minisnow            : snow;
  
  return mini ? miniunknown : unknown;
}

// ──────────────────────────────────────────────────────────────
// Get bitmap dimensions from PROGMEM header
// ──────────────────────────────────────────────────────────────
inline void getBitmapSize(const char *bmp, int &w, int &h) {
  w = (pgm_read_byte(bmp + 2) << 8) | pgm_read_byte(bmp + 3);
  h = (pgm_read_byte(bmp + 4) << 8) | pgm_read_byte(bmp + 5);
}

// ──────────────────────────────────────────────────────────────
// Draw weather icon centered at (cx, cy)
// If r ≤ 30 → uses mini (50x50) icon, otherwise full (100x100)
// ──────────────────────────────────────────────────────────────
inline void drawWeatherSymbol(U8G2 &display, int cx, int cy, const String &icon, int r) {
  if (icon.isEmpty()) return;

  bool useMini = (r <= 30);
  const char *bmp = weatherIconBitmap(icon, useMini);

  int w, h;
  getBitmapSize(bmp, w, h);

  int x = cx - w / 2;
  int y = cy - h / 2;

  drawPalettedBitmap(display, x, y, bmp);
}

// ──────────────────────────────────────────────────────────────
// Font decoder (Squix78 font format, used by MoonPhases_Regular_36)
// Header: width(1), height(1), firstChar(1), numChars(1)
// Jump table: numChars × 4 bytes (offsetHi, offsetLo, byteLen, glyphWidth)
// Data starts at 4 + numChars*4, column-major vertical stripe encoding
// ──────────────────────────────────────────────────────────────
inline void drawGlyph(U8G2 &display, int x, int y, const char *font, uint8_t ch) {
  const uint8_t glyphH   = pgm_read_byte(font + 1);
  const uint8_t firstChr = pgm_read_byte(font + 2);
  const uint8_t numChars = pgm_read_byte(font + 3);

  if (ch < firstChr || ch >= firstChr + numChars) return;

  const int jumpBase = (ch - firstChr) * 4 + 4;
  const uint16_t offset = (pgm_read_byte(font + jumpBase) << 8) |
                          pgm_read_byte(font + jumpBase + 1);
  const uint8_t glyphW    = pgm_read_byte(font + jumpBase + 3);

  if (offset == 0xFFFF) return;

  const int dataStart = 4 + numChars * 4;
  const int bytesPerCol = (glyphH + 7) / 8;

  for (int col = 0; col < glyphW; col++) {
    for (int byteIdx = 0; byteIdx < bytesPerCol; byteIdx++) {
      const uint8_t bits = pgm_read_byte(font + dataStart + offset + col * bytesPerCol + byteIdx);
      for (int bit = 0; bit < 8 && (byteIdx * 8 + bit) < glyphH; bit++) {
        if (bits & (1 << bit)) {
          display.drawPixel(x + col, y + byteIdx * 8 + bit);
        }
      }
    }
  }
}

// ──────────────────────────────────────────────────────────────
// Draw moon phase as flat 2-tone icon
// age = 0 (new, all dark), 7.38 (first quarter, right half lit),
// 14.77 (full, all lit), 22.15 (last quarter, left half lit), 29.53 (new again)
// Waxing: light comes from RIGHT, Waning: light comes from LEFT
// ──────────────────────────────────────────────────────────────
inline void drawMoonSymbol(U8G2 &display, int cx, int cy, int r, time_t now) {
  double age = fmod(difftime(now, 947182440) / 86400.0, 29.53058867);
  if (age < 0) age += 29.53058867;

  const double halfCycle = 29.53058867 / 2.0;
  const bool waxing      = (age < halfCycle);
  const float ill        = waxing ? (float)(age / halfCycle)
                                  : (float)(1.0f - (age - halfCycle) / halfCycle);

  // Outline of moon disc
  display.setDrawColor(1);
  display.drawCircle(cx, cy, r);

  // Illuminated region (filled): depends on either right (waxing) or left (waning)
  for (int y = cy - r; y <= cy + r; y++) {
    int dy = (int)sqrt(max(0, r*r - (y - cy)*(y - cy)));
    if (dy == 0) continue;

    int leftX  = cx - dy;
    int rightX = cx + dy;

    if (waxing) {
      // Terminator moves LEFT as moon waxes (light grows from right edge)
      int termX = leftX + (int)(2 * dy * (1.0f - ill));
      for (int x = termX + 1; x <= rightX; x++) {
        display.drawPixel(x, y);
      }
    } else {
      // Terminator moves LEFT as moon wanes (darkness grows from right edge)
      int termX = leftX + (int)(2 * dy * ill);
      for (int x = leftX; x < termX; x++) {
        display.drawPixel(x, y);
      }
    }
  }
}
