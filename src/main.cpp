// ESP32 S3 RLCD 4.2 Dashboard
// Waveshare ESP32-S3-RLCD-4.2 (7", 1920x1280, ST7305)

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <time.h>
#include <SPI.h>
#include <Wire.h>
#include <Adafruit_SHTC3.h>
#include <U8g2lib.h>
#include <driver/gpio.h>
#include "owm_ca_cert.h"
#include "weather_icons.h"
#include <WebServer.h>
#include "config.h"

// -----------------------------------------------------------------------------
// HARDWARE CONFIGURATION
// -----------------------------------------------------------------------------
#define PIN_SCK   11    // SPI clock
#define PIN_MOSI  12    // SPI data
#define PIN_CS    40    // Chip select (U8G2)
#define PIN_DC     5    // Data/Command (U8G2)
#define PIN_RST   41    // Reset (U8G2)
#define BAT_PIN    4    // Battery voltage monitor (~3.0V on ADC1)
#define KEY_PIN   18    // Button for mode switching

#define I2C_SDA   13
#define I2C_SCL   14

// -----------------------------------------------------------------------------
// DISPLAY CONFIGURATION
// -----------------------------------------------------------------------------
static const int DISPLAY_W = 400;
static const int DISPLAY_H = 300;

// -----------------------------------------------------------------------------
// WIFI & NTP CONFIGURATION (wartości pochodzą z NVS, patrz config.h)
// -----------------------------------------------------------------------------
AppConfig g_cfg;                             // konfiguracja z NVS
const long  gmtOffset      = 3600;           // UTC+1 (Poland)
const int   daylightOffset = 3600;           // DST offset

// -----------------------------------------------------------------------------
// OPENWEATHERMAP CONFIGURATION (z NVS: g_cfg.owm_api_key itd.)
// -----------------------------------------------------------------------------

static const constexpr time_t  MIN_VALID_TIME    = 1700000000;
static const constexpr uint8_t FORECAST_COUNT    = 3;
static const constexpr int8_t  FORECAST_HOUR     = 13;
static const constexpr unsigned long WEATHER_UPD = 10UL * 60UL * 1000UL; // 10 min

// -----------------------------------------------------------------------------
// STATE
// -----------------------------------------------------------------------------
int currentView = 0;

unsigned long lastSyncMillis   = 0;
unsigned long lastWeatherMillis = 0;
unsigned long syncInterval = 6UL * 60 * 60 * 1000; // 6 h (nadpisywane z NVS w setup())

// -----------------------------------------------------------------------------
// DISPLAY & SENSOR OBJECTS
// -----------------------------------------------------------------------------
U8G2_ST7305_300X400_F_4W_HW_SPI display(U8G2_R1, PIN_CS, PIN_DC, PIN_RST);
Adafruit_SHTC3 shtc3;
bool hasSensor = false;

// -----------------------------------------------------------------------------
// LOCALIZATION (POLISH)
// -----------------------------------------------------------------------------
const char* plMonths[] = {
  "Styczen", "Luty",     "Marzec",    "Kwiecien", "Maj",      "Czerwiec",
  "Lipiec",  "Sierpien", "Wrzesien",  "Pazdziernik", "Listopad", "Grudzien"
};
const char* weekDays[]     = { "Pn", "Wt", "Sr", "Cz", "Pt", "Sb", "Nd" };
const char* miniWeekDays[] = { "P",  "W",  "S",  "C",  "P",  "S",  "N"  };

// Wind direction abbreviations (N/NE/E/SE/S/SW/W/NW in 8 steps of 45 deg)
const char* windDirLabel(uint16_t deg) {
  static const char* dirs[] = { "N","NE","E","SE","S","SW","W","NW" };
  return dirs[((deg + 22) % 360) / 45];
}

// -----------------------------------------------------------------------------
// 7-SEGMENT DIGIT DATA (0-9)
// Bits: 0=Top  1=Top-right  2=Bot-right  3=Bottom
//       4=Bot-left  5=Top-left  6=Middle
// -----------------------------------------------------------------------------
const uint8_t digitData[10] = {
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

// -----------------------------------------------------------------------------
// WEATHER DATA STRUCTURES
// -----------------------------------------------------------------------------
struct Weather {
  String description = "Brak danych";
  String icon;
  float  temp      = 0, feelsLike = 0, wind = 0;
  uint16_t pressure = 0, windDeg  = 0;
  uint8_t  humidity = 0;
  time_t   sunrise  = 0, sunset   = 0;
  bool     valid    = false;
} weather;

struct Forecast {
  time_t  timestamp = 0;
  float   temp      = 0, rain = 0;
  uint8_t humidity  = 0;
  String  icon;
} forecasts[FORECAST_COUNT];

// -----------------------------------------------------------------------------
// DRAWING PRIMITIVES
// -----------------------------------------------------------------------------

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

// Weather icon: maps OWM icon code to a short ASCII label for U8g2 display
// Returns a 3-5 char label drawn with a small monospace font
const char* weatherIconLabel(const String& icon) {
  if (icon.startsWith("01")) return "SUN";
  if (icon.startsWith("02")) return "FEW";
  if (icon.startsWith("03")) return "CLD";
  if (icon.startsWith("04")) return "OVC";
  if (icon.startsWith("09")) return "DRZ";
  if (icon.startsWith("10")) return "RAN";
  if (icon.startsWith("11")) return "THN";
  if (icon.startsWith("13")) return "SNW";
  if (icon.startsWith("50")) return "FOG";
  return "???";
}



// String formatTime (time_t -> "HH:MM")
String formatTime(time_t v) {
  if (!v) return "--:--";
  struct tm l;
  localtime_r(&v, &l);
  char s[6];
  strftime(s, sizeof(s), "%H:%M", &l);
  return String(s);
}

// -----------------------------------------------------------------------------
// UTILITIES
// -----------------------------------------------------------------------------

int daysInMonth(int month, int year) {
  if (month == 2)
    return ((year % 4 == 0 && year % 100 != 0) || (year % 400 == 0)) ? 29 : 28;
  if (month == 4 || month == 6 || month == 9 || month == 11) return 30;
  return 31;
}

bool buttonPressed() {
  return digitalRead(KEY_PIN) == LOW;
}

// --- Kalibracja wskazania baterii -----------------------------------------
// BAT_PIN mierzy napięcie za dzielnikiem; BATT_DIVIDER przelicza na napięcie ogniwa.
// BATT_EMPTY_V: napięcie, przy którym urządzenie realnie się wyłącza (spadek pod
// obciążeniem) — poniżej tej wartości wskaźnik pokazuje 0%.
// BATT_FULL_V : napięcie pełnego naładowania (100%).
// Wcześniejsze mapowanie 3.0–4.2 V dawało ~48-50% w chwili wyłączenia urządzenia.
static const float BATT_DIVIDER = 3.0f;
static const float BATT_EMPTY_V = 3.55f;
static const float BATT_FULL_V  = 4.20f;
static const int   BATT_SAMPLES = 8;

static int readBatteryMillivolts() {
  long sum = 0;
  for (int i = 0; i < BATT_SAMPLES; i++) {
    sum += analogReadMilliVolts(BAT_PIN);
    delay(2);
  }
  return (int)(sum / BATT_SAMPLES);
}

int getBatteryPercent() {
  float v = (readBatteryMillivolts() * BATT_DIVIDER) / 1000.0f;
  if (v <= BATT_EMPTY_V) return 0;
  if (v >= BATT_FULL_V)  return 100;
  return (int)(((v - BATT_EMPTY_V) / (BATT_FULL_V - BATT_EMPTY_V)) * 100.0f + 0.5f);
}

// -----------------------------------------------------------------------------
// DRAW: CLOCK (7-SEGMENT)
// -----------------------------------------------------------------------------
void drawClock(struct tm timeinfo) {
  const int digitW = 32, digitH = 58, thick = 8, space = 14, colonW = 6;
  const int totalWidth = (6 * digitW) + (2 * colonW) + (7 * space);
  int x    = (DISPLAY_W - totalWidth) / 2;
  int yPos = 38;

  int h10 = timeinfo.tm_hour / 10, h1 = timeinfo.tm_hour % 10;
  int m10 = timeinfo.tm_min  / 10, m1 = timeinfo.tm_min  % 10;
  int s10 = timeinfo.tm_sec  / 10, s1 = timeinfo.tm_sec  % 10;

  drawDigit(x, yPos, h10, digitW, digitH, thick); x += digitW + space;
  drawDigit(x, yPos, h1,  digitW, digitH, thick); x += digitW + space;
  display.drawBox(x, yPos +   digitH/3 - colonW/2, colonW, colonW);
  display.drawBox(x, yPos + 2*digitH/3 - colonW/2, colonW, colonW);
  x += colonW + space;
  drawDigit(x, yPos, m10, digitW, digitH, thick); x += digitW + space;
  drawDigit(x, yPos, m1,  digitW, digitH, thick); x += digitW + space;
  display.drawBox(x, yPos +   digitH/3 - colonW/2, colonW, colonW);
  display.drawBox(x, yPos + 2*digitH/3 - colonW/2, colonW, colonW);
  x += colonW + space;
  drawDigit(x, yPos, s10, digitW, digitH, thick); x += digitW + space;
  drawDigit(x, yPos, s1,  digitW, digitH, thick);
}

// -----------------------------------------------------------------------------
// DRAW: CALENDARS (CURRENT & NEXT MONTH)
// -----------------------------------------------------------------------------
void drawCalendars(struct tm timeinfo) {
  const int startY = 120;
  int month    = timeinfo.tm_mon;
  int year     = timeinfo.tm_year + 1900;
  int today    = timeinfo.tm_mday;
  int daysCurr = daysInMonth(month + 1, year);

  int currentWday   = (timeinfo.tm_wday == 0) ? 6 : timeinfo.tm_wday - 1;
  int firstWdayCurr = (currentWday - (today - 1)) % 7;
  if (firstWdayCurr < 0) firstWdayCurr += 7;

  int nextMonth     = (month + 1) % 12;
  int nextYear      = (nextMonth == 0) ? year + 1 : year;
  int daysNext      = daysInMonth(nextMonth + 1, nextYear);
  int firstWdayNext = (firstWdayCurr + daysCurr) % 7;

  const int mainX = 5, cellW = 35, cellH = 24, gridY = startY + 25;
  char monthHeader[40];
  sprintf(monthHeader, "%s %04d", plMonths[month], year);
  display.setFont(u8g2_font_helvB14_tf);
  display.setCursor(mainX + 5, startY);
  display.print(monthHeader);
  display.drawRFrame(mainX + 5 * cellW + 2, gridY - 14, 2 * cellW - 4, 6 * cellH + 22, 4);

  display.setFont(u8g2_font_helvB10_tf);
  for (int i = 0; i < 7; i++) {
    display.setCursor(mainX + i * cellW + 9, gridY);
    display.print(weekDays[i]);
  }

  int currRow = 1;
  display.setFont(u8g2_font_helvB12_tf);
  for (int d = 1; d <= daysCurr; d++) {
    int col    = (firstWdayCurr + d - 1) % 7;
    int offset = (d < 10) ? 13 : 9;
    int x = mainX + col * cellW + offset;
    int y = gridY + currRow * cellH;
    if (d == today) {
      display.setDrawColor(1);
      display.drawBox(mainX + col * cellW + 2, y - 13, 31, 18);
      display.setDrawColor(0);
      display.setCursor(x, y);
      display.print(d);
      display.setDrawColor(1);
    } else {
      display.setCursor(x, y);
      display.print(d);
    }
    if (col == 6) currRow++;
  }

  display.drawVLine(256, startY - 15, 195);

  const int miniX = 265, miniCellW = 18, miniCellH = 18, miniGridY = startY + 22;
  sprintf(monthHeader, "%s %04d", plMonths[nextMonth], nextYear);
  display.setFont(u8g2_font_helvB10_tf);
  display.setCursor(miniX + 5, startY);
  display.print(monthHeader);
  display.drawRFrame(miniX + 5 * miniCellW + 1, miniGridY - 11, 2 * miniCellW - 2, 6 * miniCellH + 16, 3);

  display.setFont(u8g2_font_helvB08_tf);
  for (int i = 0; i < 7; i++) {
    display.setCursor(miniX + i * miniCellW + 6, miniGridY);
    display.print(miniWeekDays[i]);
  }

  currRow = 1;
  for (int d = 1; d <= daysNext; d++) {
    int col    = (firstWdayNext + d - 1) % 7;
    int offset = (d < 10) ? 6 : 3;
    int x = miniX + col * miniCellW + offset;
    int y = miniGridY + currRow * miniCellH;
    display.setCursor(x, y);
    display.print(d);
    if (col == 6) currRow++;
  }
}

// -----------------------------------------------------------------------------
// DRAW: ENVIRONMENT (SHTC3 SENSOR)
// -----------------------------------------------------------------------------
void drawEnvironment() {
  if (!hasSensor) return;
  sensors_event_t humidity, temp;
  shtc3.getEvent(&humidity, &temp);
  const int lineY = 258;
  display.setDrawColor(1);
  display.drawHLine(256, lineY, 144);
  display.setFont(u8g2_font_helvB12_tf);
  char envStr[30];
  sprintf(envStr, "%.1f\xB0""C  %.1f%%", temp.temperature, humidity.relative_humidity);
  int textW   = display.getStrWidth(envStr);
  int centerX = 256 + (144 - textW) / 2;
  display.setCursor(centerX, lineY + 28);
  display.print(envStr);
}

// -----------------------------------------------------------------------------
// DRAW: BATTERY INDICATOR
// -----------------------------------------------------------------------------
void drawBatteryInfo() {
  const int x = 350, y = 10;
  int percent = getBatteryPercent();
  display.setDrawColor(1);
  display.drawFrame(x, y, 30, 15);
  display.drawBox(x + 30, y + 4, 3, 7);
  int fillW = (percent * 26) / 100;
  if (fillW > 0) display.drawBox(x + 2, y + 2, fillW, 11);
  display.setFont(u8g2_font_helvB08_tf);
  display.setCursor(x - 30, y + 12);
  display.print(percent);
  display.print("%");
}

// -----------------------------------------------------------------------------
// DRAW: WEATHER BOARD (VIEW 2)
// Layout (400x300):
//   Top bar  (y 0..19):  city name + date + time
//   Left col (x 0..199, y 20..159): current weather
//   Right col(x 200..399, y 20..159): 3-day forecast
//   Bottom   (y 160..299): astronomy (sunrise/sunset/moon) + sensor
// -----------------------------------------------------------------------------
void drawWeatherBoard(struct tm timeinfo) {
  // ---- TOP BAR ----
  char dateStr[32], timeStr[10];
  strftime(dateStr, sizeof(dateStr), "%a %d.%m.%Y", &timeinfo);
  strftime(timeStr, sizeof(timeStr), "%H:%M", &timeinfo);

  display.setFont(u8g2_font_helvB10_tf);
  display.setCursor(2, 12);
  display.print(g_cfg.display_city);

  display.setFont(u8g2_font_helvB10_tf);
  int dateW = display.getStrWidth(dateStr);
  display.setCursor((DISPLAY_W - dateW) / 2, 12);
  display.print(dateStr);

  display.setFont(u8g2_font_helvB12_tf);
  int timeW = display.getStrWidth(timeStr);
  display.setCursor(DISPLAY_W - timeW - 2, 12);
  display.print(timeStr);

  display.drawHLine(0, 15, DISPLAY_W);

  if (!weather.valid) {
    display.setFont(u8g2_font_helvB12_tf);
    const char* msg = "Brak danych pogody";
    display.setCursor((DISPLAY_W - display.getStrWidth(msg)) / 2, 150);
    display.print(msg);
    return;
  }

  // ---- CURRENT WEATHER (left half) ----
  // Big weather symbol (moved up to align with temperature, avoid description overlap)
  drawWeatherSymbol(display, 50, 38, weather.icon, 28);

  // Temperature (big)
  display.setFont(u8g2_font_helvB24_tf);
  char tempStr[12];
  sprintf(tempStr, "%.1f\xB0""C", weather.temp);
  display.setCursor(90, 60);
  display.print(tempStr);

  // Feels like
  display.setFont(u8g2_font_helvB10_tf);
  char feelsStr[20];
  sprintf(feelsStr, "odcz. %.1f\xB0""C", weather.feelsLike);
  display.setCursor(90, 74);
  display.print(feelsStr);

  // Description
  display.setFont(u8g2_font_helvB10_tf);
  display.setCursor(2, 90);
  display.print(weather.description.c_str());

  // Wind
  char windStr[24];
  sprintf(windStr, "Wiatr: %.1fm/s %s", weather.wind, windDirLabel(weather.windDeg));
  display.setFont(u8g2_font_helvB08_tf);
  display.setCursor(2, 104);
  display.print(windStr);

  // Humidity + pressure
  char humStr[20], presStr[20];
  sprintf(humStr, "Wilg: %u%%", weather.humidity);
  sprintf(presStr, "%u hPa", weather.pressure);
  display.setCursor(2, 116);
  display.print(humStr);
  display.setCursor(2, 128);
  display.print(presStr);

  // Divider
  display.drawVLine(199, 16, 144);

  // ---- FORECAST (right half, 3 columns of ~66px each) ----
  for (uint8_t i = 0; i < FORECAST_COUNT; i++) {
    if (!forecasts[i].timestamp) continue;
    int fx = 203 + i * 66;

    struct tm fl;
    localtime_r(&forecasts[i].timestamp, &fl);
    char label[10];
    strftime(label, sizeof(label), "%a %d", &fl);

    display.setFont(u8g2_font_helvB08_tf);
    int lw = display.getStrWidth(label);
    display.setCursor(fx + (60 - lw) / 2, 30);
    display.print(label);

    // Symbol
    drawWeatherSymbol(display, fx + 30, 70, forecasts[i].icon, 20);

    // Temp
    display.setFont(u8g2_font_helvB10_tf);
    char ft[10];
    sprintf(ft, "%.0f\xB0""C", forecasts[i].temp);
    int fw = display.getStrWidth(ft);
    display.setCursor(fx + (60 - fw) / 2, 108);
    display.print(ft);

    // Rain
    char fr[10];
    sprintf(fr, "%.1fmm", forecasts[i].rain);
    display.setFont(u8g2_font_helvB08_tf);
    int frw = display.getStrWidth(fr);
    display.setCursor(fx + (60 - frw) / 2, 120);
    display.print(fr);

    // Vertical separators between forecast columns
    if (i < FORECAST_COUNT - 1)
      display.drawVLine(fx + 65, 16, 144);
  }

  // ---- BOTTOM: astronomy + sensor ----
  display.drawHLine(0, 161, DISPLAY_W);

  // Sunrise / sunset (times shifted right to avoid label overlap)
  display.setFont(u8g2_font_helvB10_tf);
  display.setCursor(2, 178);
  display.print("Wschod:");
  display.setFont(u8g2_font_helvB12_tf);
  display.setCursor(70, 178);
  display.print(formatTime(weather.sunrise).c_str());

  display.setFont(u8g2_font_helvB10_tf);
  display.setCursor(2, 196);
  display.print("Zachod:");
  display.setFont(u8g2_font_helvB12_tf);
  display.setCursor(70, 196);
  display.print(formatTime(weather.sunset).c_str());

  // Moon
  time_t now = time(nullptr);
  if (now >= MIN_VALID_TIME) {
    drawMoonSymbol(display, 170, 185, 18, now);
    display.setFont(u8g2_font_helvB08_tf);
    // Moon phase name
    double age = fmod(difftime(now, 947182440) / 86400.0, 29.53058867);
    if (age < 0) age += 29.53058867;
    const char* phaseName =
      age < 1.85  ? "Nów"           :
      age < 7.38  ? "Przebywa"      :
      age < 14.77 ? "Pierwsza kw."  :
      age < 16.61 ? "Pelnia"        :
      age < 23.15 ? "Ostatnia kw."  : "Zanika";
    display.setCursor(148, 218);
    display.print(phaseName);
  }

  // Divider before sensor
  display.drawVLine(220, 162, 138);

  // Sensor data (bottom right)
  if (hasSensor) {
    sensors_event_t hum, tmp;
    shtc3.getEvent(&hum, &tmp);
    display.setFont(u8g2_font_helvB10_tf);
    display.setCursor(226, 178);
    display.print("Sensor:");
    display.setFont(u8g2_font_helvB12_tf);
    char s1[20], s2[20];
    sprintf(s1, "%.1f\xB0""C", tmp.temperature);
    sprintf(s2, "%.1f%%", hum.relative_humidity);
    display.setCursor(226, 196);
    display.print(s1);
    display.setCursor(226, 214);
    display.print(s2);
  }

  // Last update time
  display.setFont(u8g2_font_helvB08_tf);
  char updStr[30];
  struct tm updTm;
  time_t lastUpd = lastWeatherMillis ? (time(nullptr) - (millis() - lastWeatherMillis) / 1000) : 0;
  if (lastUpd > 0) {
    localtime_r(&lastUpd, &updTm);
    strftime(updStr, sizeof(updStr), "Akt. %H:%M", &updTm);
  } else {
    strcpy(updStr, "Akt. --:--");
  }
  int uw = display.getStrWidth(updStr);
  display.setCursor(DISPLAY_W - uw - 2, 295);
  display.print(updStr);

  // "Press KEY" hint at bottom left
  display.setCursor(2, 295);
  display.print("< widok");
}

// -----------------------------------------------------------------------------
// DRAW: SERVICE MODE
// -----------------------------------------------------------------------------
void drawServiceMode(struct tm timeinfo) {
  display.setDrawColor(1);
  display.drawFrame(10, 10, 380, 280);
  display.drawFrame(12, 12, 376, 276);

  display.setFont(u8g2_font_open_iconic_embedded_6x_t);
  int iconW = display.getStrWidth("C");
  display.setCursor((DISPLAY_W - iconW) / 2, 90);
  display.print("C");

  display.setFont(u8g2_font_helvB18_tf);
  const char* title = "SERVICE MODE";
  display.setCursor((DISPLAY_W - display.getStrWidth(title)) / 2, 140);
  display.print(title);

  display.setFont(u8g2_font_helvB12_tf);
  const char* info1 = "USB port is now active.";
  const char* info2 = "You can safely upload code.";
  display.setCursor((DISPLAY_W - display.getStrWidth(info1)) / 2, 180);
  display.print(info1);
  display.setCursor((DISPLAY_W - display.getStrWidth(info2)) / 2, 205);
  display.print(info2);

  display.setFont(u8g2_font_helvB08_tf);
  char timeStr[24];
  sprintf(timeStr, "System time: %02d:%02d:%02d",
          timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec);
  display.setCursor((DISPLAY_W - display.getStrWidth(timeStr)) / 2, 250);
  display.print(timeStr);

  const char* exitStr = "[ Press KEY to return ]";
  display.setCursor((DISPLAY_W - display.getStrWidth(exitStr)) / 2, 270);
  display.print(exitStr);
}

// -----------------------------------------------------------------------------
// OPENWEATHERMAP: HTTP HELPERS
// -----------------------------------------------------------------------------
static bool readHttpOk(WiFiClientSecure& client) {
  String statusLine = client.readStringUntil('\n');
  if (!statusLine.startsWith("HTTP/1.1 200") && !statusLine.startsWith("HTTP/1.0 200"))
    return false;
  String headerLine;
  do { headerLine = client.readStringUntil('\n'); } while (headerLine.length() > 1);
  return headerLine.length() == 1;
}

static bool sendOwmGet(WiFiClientSecure& client, const String& path) {
  client.println(String("GET ") + path + " HTTP/1.1");
  client.println("Host: api.openweathermap.org");
  client.println("Connection: close");
  client.println();
  return readHttpOk(client);
}

static String owmPath(const char* endpoint) {
  return String("/data/2.5/") + endpoint
       + "?id=" + g_cfg.owm_city_id
       + "&appid=" + g_cfg.owm_api_key
       + "&units=metric&lang=" + g_cfg.weather_lang;
}

// -----------------------------------------------------------------------------
// OPENWEATHERMAP: FETCH
// -----------------------------------------------------------------------------
void fetchWeather() {
  WiFiClientSecure c;
  c.setCACert(OWM_CA_CERT);
  if (!c.connect("api.openweathermap.org", 443)) return;
  if (!sendOwmGet(c, owmPath("weather"))) { c.stop(); return; }

  JsonDocument f;
  f["main"]["temp"] = f["main"]["feels_like"] = true;
  f["main"]["humidity"] = f["main"]["pressure"] = true;
  f["weather"][0]["description"] = f["weather"][0]["icon"] = true;
  f["wind"]["speed"] = f["wind"]["deg"] = true;
  f["sys"]["sunrise"] = f["sys"]["sunset"] = true;

  JsonDocument d;
  if (deserializeJson(d, c, DeserializationOption::Filter(f))) { c.stop(); return; }
  c.stop();

  weather.temp        = d["main"]["temp"]        | 0.0f;
  weather.feelsLike   = d["main"]["feels_like"]  | 0.0f;
  weather.humidity    = d["main"]["humidity"]    | 0;
  weather.pressure    = d["main"]["pressure"]    | 0;
  weather.wind        = d["wind"]["speed"]       | 0.0f;
  weather.windDeg     = d["wind"]["deg"]         | 0;
  weather.sunrise     = d["sys"]["sunrise"]      | 0;
  weather.sunset      = d["sys"]["sunset"]       | 0;
  weather.description = String((const char*)(d["weather"][0]["description"] | ""));
  weather.icon        = String((const char*)(d["weather"][0]["icon"]        | ""));
  weather.valid       = true;
  lastWeatherMillis   = millis();
}

void fetchForecast() {
  WiFiClientSecure c;
  c.setCACert(OWM_CA_CERT);
  if (!c.connect("api.openweathermap.org", 443)) return;
  if (!sendOwmGet(c, owmPath("forecast"))) { c.stop(); return; }

  JsonDocument f;
  JsonArray list = f["list"].to<JsonArray>();
  for (uint8_t i = 0; i < 40; i++) {
    JsonObject a = list.add<JsonObject>();
    a["dt"] = true;
    a["main"]["temp"] = a["main"]["humidity"] = true;
    a["rain"]["3h"] = true;
    a["weather"][0]["icon"] = true;
  }

  JsonDocument d;
  if (deserializeJson(d, c, DeserializationOption::Filter(f))) { c.stop(); return; }
  c.stop();

  for (Forecast& fc : forecasts) fc = Forecast{};

  // Get today's date to skip today's entries (show forecast from tomorrow)
  time_t now = time(nullptr);
  struct tm todayTm;
  if (now >= MIN_VALID_TIME) {
    localtime_r(&now, &todayTm);
  } else {
    todayTm.tm_yday = 0;  // Default to allow all if time not synced
    todayTm.tm_year = 0;
  }

  uint8_t selected = 0;
  for (JsonObject a : d["list"].as<JsonArray>()) {
    time_t ts = a["dt"] | 0;
    if (!ts) continue;
    struct tm local;
    localtime_r(&ts, &local);

    // Skip today's entries - forecast should start from tomorrow, not today
    if (now >= MIN_VALID_TIME &&
        local.tm_yday == todayTm.tm_yday && local.tm_year == todayTm.tm_year) {
      continue;
    }

    if (selected > 0) {
      struct tm prev;
      localtime_r(&forecasts[selected - 1].timestamp, &prev);
      if (prev.tm_year == local.tm_year && prev.tm_yday == local.tm_yday) {
        // Same day: pick the closest hour to FORECAST_HOUR
        if (abs(local.tm_hour - FORECAST_HOUR) < abs(prev.tm_hour - FORECAST_HOUR)) {
          forecasts[selected - 1].timestamp = ts;
          forecasts[selected - 1].temp      = a["main"]["temp"]      | 0.0f;
          forecasts[selected - 1].humidity  = a["main"]["humidity"]  | 0;
          forecasts[selected - 1].rain      = a["rain"]["3h"]        | 0.0f;
          forecasts[selected - 1].icon      = String((const char*)(a["weather"][0]["icon"] | ""));
        }
        continue;
      }
    }

    forecasts[selected].timestamp = ts;
    forecasts[selected].temp      = a["main"]["temp"]     | 0.0f;
    forecasts[selected].humidity  = a["main"]["humidity"] | 0;
    forecasts[selected].rain      = a["rain"]["3h"]       | 0.0f;
    forecasts[selected].icon      = String((const char*)(a["weather"][0]["icon"] | ""));
    if (++selected == FORECAST_COUNT) break;
  }
}

// -----------------------------------------------------------------------------
// WIFI & NTP SYNCHRONIZATION
// -----------------------------------------------------------------------------
void syncTimeNTP() {
  if (strlen(g_cfg.wifi_ssid) == 0) {   // brak SSID -> nie wisimy 20 s na próbach
    Serial.println("[WiFi] Brak SSID - pomijam synchronizację.");
    lastSyncMillis = millis();
    return;
  }
  Serial.print("Connecting to Wi-Fi...");
  WiFi.mode(WIFI_STA);
  WiFi.begin(g_cfg.wifi_ssid, g_cfg.wifi_password);

  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 40) {
    display.clearBuffer();
    display.setFont(u8g2_font_open_iconic_www_6x_t);
    int iconW = display.getStrWidth("Q");
    display.setCursor((DISPLAY_W - iconW) / 2, 140);
    display.print("Q");
    display.setFont(u8g2_font_helvB14_tf);
    char connStr[20];
    strcpy(connStr, "Connecting");
    for (int i = 0; i < attempts % 4; i++) strcat(connStr, ".");
    display.setCursor((DISPLAY_W - display.getStrWidth(connStr)) / 2, 180);
    display.print(connStr);
    display.sendBuffer();
    delay(500);
    Serial.print(".");
    attempts++;
  }

  display.clearBuffer();

  if (WiFi.status() == WL_CONNECTED) {
    display.setFont(u8g2_font_open_iconic_www_6x_t);
    int iconW = display.getStrWidth("Q");
    display.setCursor((DISPLAY_W - iconW) / 2, 140);
    display.print("Q");
    display.setFont(u8g2_font_helvB14_tf);
    const char* ok = "Connected!";
    display.setCursor((DISPLAY_W - display.getStrWidth(ok)) / 2, 180);
    display.print(ok);
    display.sendBuffer();

    Serial.println("\nConnected! Syncing time...");
    configTime(gmtOffset, daylightOffset, g_cfg.ntp_server);
    struct tm timeinfo;
    if (getLocalTime(&timeinfo, 10000))
      Serial.println("Time synced!");
    delay(1000);

    // Fetch weather while WiFi is up
    display.clearBuffer();
    display.setFont(u8g2_font_helvB14_tf);
    const char* wstr = "Pobieranie pogody...";
    display.setCursor((DISPLAY_W - display.getStrWidth(wstr)) / 2, 160);
    display.print(wstr);
    display.sendBuffer();
    fetchWeather();
    fetchForecast();
    delay(500);
  } else {
    Serial.println("\nNo Wi-Fi.");
    display.setFont(u8g2_font_helvB14_tf);
    const char* err = "Wi-Fi Error!";
    display.setCursor((DISPLAY_W - display.getStrWidth(err)) / 2, 160);
    display.print(err);
    display.sendBuffer();
    delay(3000);
  }

  lastSyncMillis = millis();
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  Serial.println("Wi-Fi off.");
}

// Connect WiFi only for a weather update (without NTP)
void refreshWeatherOverWifi() {
  if (strlen(g_cfg.wifi_ssid) == 0) return;
  WiFi.mode(WIFI_STA);
  WiFi.begin(g_cfg.wifi_ssid, g_cfg.wifi_password);
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 30) {
    delay(500);
    attempts++;
  }
  if (WiFi.status() == WL_CONNECTED) {
    fetchWeather();
    fetchForecast();
  }
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
}


// =============================================================================
// CONFIG MODE (VIEW 3) – SoftAP + serwer HTTP z formularzem konfiguracji
// UWAGA: w tym trybie NIE używamy żadnego uśpienia (port USB musi żyć).
// =============================================================================
static const IPAddress CFG_AP_IP(192, 168, 4, 1);
static WebServer httpServer(80);
static bool   inConfigMode = false;
static String saveStatusMsg;

static const char CFG_HTML_HEAD[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html lang="pl"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP32 Konfiguracja</title>
<style>
body{font-family:sans-serif;background:#0d1117;color:#c9d1d9;margin:0;padding:20px}
h1{text-align:center;color:#58a6ff;margin-bottom:18px;font-size:22px}
form{max-width:520px;margin:0 auto}
label{display:block;margin-top:12px;font-weight:600;font-size:13px;color:#8b949e}
input[type=text],input[type=password],select{width:100%;padding:10px;margin-top:4px;
border:1px solid #30363d;background:#161b22;color:#c9d1d9;border-radius:6px;
box-sizing:border-box;font-size:14px}
input:focus,select:focus{border-color:#58a6ff;outline:none}
.btn-save{margin-top:22px;width:100%;padding:14px;background:#238636;color:#fff;
font-size:16px;font-weight:600;border:none;border-radius:6px;cursor:pointer}
.btn-save:hover{background:#2ea043}
.info{margin-top:16px;text-align:center;font-size:13px;color:#8b949e;line-height:1.6}
.note{margin-top:12px;text-align:center;font-size:11px;color:#6e7681}
.err{margin-top:12px;text-align:center;font-size:14px;color:#f85149;font-weight:600}
</style></head><body>
<h1>&#9881; Konfiguracja ESP32</h1>
<form method="post" action="/save">
)rawliteral";

static const char CFG_HTML_FOOT[] PROGMEM = R"rawliteral(
<button class="btn-save" type="submit">Zapisz i restartuj</button>
</form>
<div class="info">Po zapisie urządzenie zrestartuje się z nową konfiguracją.</div>
<div class="note">Tryb konfiguracyjny nie usypia procesora – port USB pozostaje aktywny
(również do wgrywania nowego oprogramowania).</div>
</body></html>
)rawliteral";

// dopisz pole tekstowe do HTML
static void htmlField(String &h, const char* label, const char* name,
                      const char* value, bool password = false) {
  h += "<label>"; h += label; h += "</label>\n";
  h += "<input type=\""; h += (password ? "password" : "text");
  h += "\" name=\""; h += name;
  h += "\" value=\""; h += String(value ? value : ""); h += "\">\n";
}

static void handleConfigRoot() {
  Serial.printf("[Config] GET / od %s\n", httpServer.client().remoteIP().toString().c_str());
  String h = FPSTR(CFG_HTML_HEAD);

  htmlField(h, "SSID sieci Wi-Fi",  "wifi_ssid",     g_cfg.wifi_ssid);
  htmlField(h, "Hasło Wi-Fi",       "wifi_password", g_cfg.wifi_password, true);
  htmlField(h, "Serwer NTP",        "ntp_server",    g_cfg.ntp_server);
  htmlField(h, "OWM API Key",       "owm_api_key",   g_cfg.owm_api_key, true);
  htmlField(h, "ID miasta (OWM)",   "owm_city_id",   g_cfg.owm_city_id);
  htmlField(h, "Nazwa miasta na wyświetlaczu", "display_city", g_cfg.display_city);

  h += "<label>Język pogody</label>\n<select name=\"weather_lang\">\n";
  struct { const char* code; const char* label; } langs[] = {
    {"en","English"},{"pl","Polski"},{"de","Deutsch"},
    {"es","Español"},{"fr","Français"},{"it","Italiano"}
  };
  for (auto &L : langs) {
    h += "  <option value=\""; h += L.code; h += "\"";
    if (strcmp(L.code, g_cfg.weather_lang) == 0) h += " selected";
    h += ">"; h += L.label; h += "</option>\n";
  }
  h += "</select>\n";

  char syncBuf[12];
  snprintf(syncBuf, sizeof(syncBuf), "%lu", (unsigned long)g_cfg.sync_interval_hours);
  htmlField(h, "Interwał synchronizacji (godziny, 1-168)", "sync_hours", syncBuf);

  if (saveStatusMsg.length()) {
    h += "<div class=\"err\">"; h += saveStatusMsg; h += "</div>\n";
    saveStatusMsg = "";
  }
  h += FPSTR(CFG_HTML_FOOT);
  httpServer.send(200, "text/html; charset=utf-8", h);
}

static void handleConfigSave() {
  auto arg = [](const char* n) -> String {
    return httpServer.hasArg(n) ? httpServer.arg(n) : String();
  };
  String sSsid = arg("wifi_ssid");
  String sPass = arg("wifi_password");
  String sNtp  = arg("ntp_server");
  String sKey  = arg("owm_api_key");
  String sCity = arg("owm_city_id");
  String sName = arg("display_city");
  String sLang = arg("weather_lang");
  String sSync = arg("sync_hours");

  long hours = sSync.toInt();
  if (hours < 1 || hours > 168) {
    saveStatusMsg = "Błąd: interwał musi być w zakresie 1-168 godzin.";
    httpServer.sendHeader("Location", "/", true);
    httpServer.send(302, "text/plain", "");
    return;
  }

  auto copyField = [](char* dst, size_t cap, const String& v) {
    strncpy(dst, v.c_str(), cap - 1);
    dst[cap - 1] = '\0';
  };
  copyField(g_cfg.wifi_ssid,     sizeof(g_cfg.wifi_ssid),     sSsid);
  copyField(g_cfg.wifi_password, sizeof(g_cfg.wifi_password), sPass);
  copyField(g_cfg.ntp_server,    sizeof(g_cfg.ntp_server),    sNtp.length()  ? sNtp  : "pool.ntp.org");
  copyField(g_cfg.owm_api_key,   sizeof(g_cfg.owm_api_key),   sKey);
  copyField(g_cfg.owm_city_id,   sizeof(g_cfg.owm_city_id),   sCity);
  copyField(g_cfg.display_city,  sizeof(g_cfg.display_city),  sName);
  copyField(g_cfg.weather_lang,  sizeof(g_cfg.weather_lang),  sLang.length() ? sLang : "en");
  g_cfg.sync_interval_hours = (uint32_t)hours;

  saveConfig(g_cfg);
  Serial.printf("[Config] Zapisano: ssid='%s' ntp='%s' city='%s' lang='%s' sync=%lu h\n",
                g_cfg.wifi_ssid, g_cfg.ntp_server, g_cfg.display_city,
                g_cfg.weather_lang, (unsigned long)g_cfg.sync_interval_hours);

  httpServer.send(200, "text/html; charset=utf-8",
    "<html><body style='background:#0d1117;color:#3fb950;font-family:sans-serif;"
    "text-align:center;padding-top:80px'><h2>Zapisano &#10003;</h2>"
    "<p style='color:#8b949e'>Urządzenie restartuje się…</p></body></html>");
  delay(1500);
  ESP.restart();
}

static void startConfigAP() {
  if (inConfigMode) return;
  inConfigMode = true;

  // Wyłącz modem-sleep w trybie AP: bez tego klienci łączą się z siecią,
  // ale pakiety (DHCP/TCP) są gubione i przeglądarka zgłasza timeout.
  WiFi.persistent(false);
  WiFi.mode(WIFI_OFF);
  delay(50);
  WiFi.mode(WIFI_AP);
  WiFi.setSleep(false);
  delay(50);

  WiFi.softAPConfig(CFG_AP_IP, CFG_AP_IP, IPAddress(255, 255, 255, 0));
  if (!WiFi.softAP(g_cfg.ap_ssid, g_cfg.ap_password, 1, 0, 4)) {
    Serial.println("[Config] softAP() FAILED");
  }
  delay(100);   // daj czas na start DHCP serwera

  httpServer.on("/", HTTP_GET, handleConfigRoot);
  httpServer.on("/save", HTTP_POST, handleConfigSave);
  httpServer.onNotFound([]() { httpServer.send(404, "text/plain", "Not found"); });
  httpServer.begin();

  Serial.printf("[Config] AP '%s' IP=%s (stations=%d)\n",
                g_cfg.ap_ssid, WiFi.softAPIP().toString().c_str(),
                WiFi.softAPgetStationNum());
}

static void stopConfigAP() {
  httpServer.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_OFF);
  inConfigMode = false;
  Serial.println("[Config] AP zatrzymany.");
}

// ekran trybu konfiguracji
void drawConfigMode(struct tm timeinfo) {
  display.setDrawColor(1);
  display.drawFrame(10, 10, 380, 280);
  display.drawFrame(12, 12, 376, 276);

  display.setFont(u8g2_font_open_iconic_embedded_6x_t);
  int iconW = display.getStrWidth("C");
  display.setCursor((DISPLAY_W - iconW) / 2, 80);
  display.print("C");

  display.setFont(u8g2_font_helvB18_tf);
  const char* title = "CONFIG MODE";
  display.setCursor((DISPLAY_W - display.getStrWidth(title)) / 2, 125);
  display.print(title);

  display.setFont(u8g2_font_helvB12_tf);
  const char* l1 = "Network (AP):";
  display.setCursor((DISPLAY_W - display.getStrWidth(l1)) / 2, 152);
  display.print(l1);
  display.setCursor((DISPLAY_W - display.getStrWidth(g_cfg.ap_ssid)) / 2, 172);
  display.print(g_cfg.ap_ssid);

  String passStr = "Password: ";
  passStr += g_cfg.ap_password;
  display.setCursor((DISPLAY_W - display.getStrWidth(passStr.c_str())) / 2, 196);
  display.print(passStr);

  display.setFont(u8g2_font_helvB12_tf);
  String ipStr = "http://" + WiFi.softAPIP().toString();
  display.setCursor((DISPLAY_W - display.getStrWidth(ipStr.c_str())) / 2, 222);
  display.print(ipStr);

  display.setFont(u8g2_font_helvB08_tf);
  char stStr[32];
  snprintf(stStr, sizeof(stStr), "Clients connected: %d", (int)WiFi.softAPgetStationNum());
  display.setCursor((DISPLAY_W - display.getStrWidth(stStr)) / 2, 238);
  display.print(stStr);

  const char* l4 = "Connect your phone to this network and open the URL.";
  display.setCursor((DISPLAY_W - display.getStrWidth(l4)) / 2, 252);
  display.print(l4);

  const char* exitStr = "[ Press KEY to return ]";
  display.setCursor((DISPLAY_W - display.getStrWidth(exitStr)) / 2, 270);
  display.print(exitStr);
}

// -----------------------------------------------------------------------------
// SETUP
// -----------------------------------------------------------------------------
void setup() {
  Serial.begin(115200);
  Serial.println("\n=== ESP32-S3 RLCD dashboard boot ===");

  // Wczytaj konfigurację z NVS (Preferences)
  loadConfig(g_cfg);
  Serial.printf("[Cfg] ssid='%s' city='%s' lang='%s' sync=%lu h\n",
                g_cfg.wifi_ssid, g_cfg.display_city, g_cfg.weather_lang,
                (unsigned long)g_cfg.sync_interval_hours);
  syncInterval = (unsigned long)g_cfg.sync_interval_hours * 60UL * 60UL * 1000UL;

  pinMode(BAT_PIN, INPUT);
  pinMode(KEY_PIN, INPUT_PULLUP);
  analogSetAttenuation(ADC_11db);

  Wire.begin(I2C_SDA, I2C_SCL);
  if (shtc3.begin()) {
    hasSensor = true;
    Serial.println("SHTC3 OK!");
  }

  SPI.begin(PIN_SCK, -1, PIN_MOSI, PIN_CS);
  display.begin();
  display.setContrast(120);

  if (strlen(g_cfg.wifi_ssid) > 0) {
    syncTimeNTP();
  } else {
    lastSyncMillis = millis();
    Serial.println("[WiFi] Brak SSID - start w CONFIG MODE (AP + web).");
    // Brak konfiguracji -> od razu uruchom tryb konfiguracyjny,
    // żeby nie trzeba było klikać przyciskiem przez kolejne widoki.
    currentView = 3;
  }
}

// -----------------------------------------------------------------------------
// MAIN LOOP
// VIEW 0: Dashboard (calendar + clock + sensor)
// VIEW 1: Service mode (USB upload)
// VIEW 2: Weather board (current + 3-day forecast)
// Button: short press cycles 0 -> 2 -> 1 -> 0
// -----------------------------------------------------------------------------
void loop() {
  // Periodic NTP re-sync (keeps WiFi off normally)
  // W trybie CONFIG (AP aktywny) nie dotykamy WiFi STA!
  if (!inConfigMode) {
    if (strlen(g_cfg.wifi_ssid) > 0 && millis() - lastSyncMillis > syncInterval)
      syncTimeNTP();

    // Periodic weather update (without NTP)
    if (strlen(g_cfg.wifi_ssid) > 0 && weather.valid &&
        millis() - lastWeatherMillis > WEATHER_UPD)
      refreshWeatherOverWifi();
  }

  // UWAGA: getLocalTime() blokuje do 5 s, gdy czas nie jest zsynchronizowany
  // (rok <= 2016) -> przycisk "nie reaguje". Używamy nieblokującego odczytu.
  struct tm tmNow{};
  time_t nowTs = time(nullptr);
  if (nowTs < MIN_VALID_TIME) {
    struct tm zero = { 0, 0, 0, 1, 0, 69, 4, 0, 0 };
    tmNow = zero;
  } else {
    localtime_r(&nowTs, &tmNow);
  }
  struct tm &timeinfo = tmNow;

  // ================================================================
  // VIEW 0: DASHBOARD
  // ================================================================
  if (currentView == 0) {
    display.clearBuffer();
    drawBatteryInfo();
    drawClock(timeinfo);
    drawCalendars(timeinfo);
    drawEnvironment();
    display.sendBuffer();

    struct timeval tv;
    gettimeofday(&tv, NULL);
    uint64_t sleepUs = 1000000ULL - tv.tv_usec;
    esp_sleep_enable_timer_wakeup(sleepUs);
    gpio_wakeup_enable((gpio_num_t)KEY_PIN, GPIO_INTR_LOW_LEVEL);
    esp_sleep_enable_gpio_wakeup();
    esp_light_sleep_start();

    if (esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_GPIO) {
      delay(50);
      if (buttonPressed()) {
        currentView = 2;  // 0 -> weather
        while (buttonPressed()) { delay(10); }
      }
    }
  }

  // ================================================================
  // VIEW 1: SERVICE MODE
  // ================================================================
  else if (currentView == 1) {
    if (buttonPressed()) {
      delay(50);
      if (buttonPressed()) {
        currentView = 3;  // 1 -> config (AP + web)
        while (buttonPressed()) { delay(10); }
      }
    }
    if (currentView == 1) {
      display.clearBuffer();
      drawServiceMode(timeinfo);
      display.sendBuffer();
      delay(100);
    }
  }

  // ================================================================
  // VIEW 2: WEATHER BOARD
  // ================================================================
  else if (currentView == 2) {
    display.clearBuffer();
    drawWeatherBoard(timeinfo);
    display.sendBuffer();

    // Sleep 60s or wake on button
    esp_sleep_enable_timer_wakeup(60ULL * 1000000ULL);
    gpio_wakeup_enable((gpio_num_t)KEY_PIN, GPIO_INTR_LOW_LEVEL);
    esp_sleep_enable_gpio_wakeup();
    esp_light_sleep_start();

    if (esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_GPIO) {
      delay(50);
      if (buttonPressed()) {
        currentView = 1;  // 2 -> service mode
        while (buttonPressed()) { delay(10); }
      }
    }
  }

  // ================================================================
  // VIEW 3: CONFIG MODE (SoftAP + HTTP)  — BEZ UŚPIENIA!
  // Port USB musi pozostać aktywny (wgrywanie firmware).
  // ================================================================
  else if (currentView == 3) {
    if (!inConfigMode) startConfigAP();

    // Priorytet: obsługa HTTP. Ekran odświeżamy raz na sekundę (e-ink jest wolny),
    // dzięki czemu serwer odpowiada natychmiast.
    httpServer.handleClient();

    static unsigned long lastCfgDraw = 0;
    if (millis() - lastCfgDraw > 1000) {
      lastCfgDraw = millis();
      display.clearBuffer();
      drawConfigMode(timeinfo);
      display.sendBuffer();
    }
    delay(2);

    if (buttonPressed()) {
      delay(50);
      if (buttonPressed()) {
        stopConfigAP();
        currentView = 0;   // 3 -> dashboard
        while (buttonPressed()) { delay(10); }
      }
    }
  }
}