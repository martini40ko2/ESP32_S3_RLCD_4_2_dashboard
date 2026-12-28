// ESP32-S3 RLCD 4.2 Dashboard — firmware
// Waveshare ESP32-S3-RLCD-4.2 (ST7305, 400x300, U8g2 R1)
//
// Układ pliku (kolejność definicji = kolejność zależności, patrz AGENTS.md par. 11):
//   1. includes + piny sprzętowe
//   2. stałe wyświetlacza, czasu i pogody
//   3. stan aplikacji (globalne) + obiekty (display, czujnik)
//   4. modele danych (Weather, Forecast)
//   5. lokalizacja + etykiety kierunku wiatru
//   6. dane 7-segmentowe
//   7. pomocnicze rysowanie (segmenty, tekst wyśrodkowany)
//   8. narzędzia (czas, kalendarz, przycisk, bateria)
//   9. rysowanie widoków
//  10. OpenWeatherMap (pobieranie)
//  11. Wi-Fi / NTP
//  12. tryb konfiguracyjny (SoftAP + HTTP)
//  13. obsługa widoków
//  14. setup()
//  15. loop()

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
// 1. HARDWARE CONFIGURATION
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
// 2. DISPLAY, TIME & WEATHER CONSTANTS
// -----------------------------------------------------------------------------
static const int DISPLAY_W = 400;
static const int DISPLAY_H = 300;

// Reguła POSIX dla Polski: CET/CEST, start ostatnia niedziela marca,
// koniec ostatnia niedziela października o 03:00 UTC.
static const char* TZ_RULE_PL = "CET-1CEST,M3.5.0,M10.5.0/3";

static const constexpr time_t  MIN_VALID_TIME    = 1700000000;
static const constexpr uint8_t FORECAST_COUNT    = 3;
static const constexpr int8_t  FORECAST_HOUR     = 13;
static const constexpr unsigned long WEATHER_UPD = 10UL * 60UL * 1000UL; // 10 min

static const constexpr unsigned long DEFAULT_SYNC_INTERVAL = 6UL * 60UL * 60UL * 1000UL; // 6 h

// Jedno uśpienie widoku pogody; dashboard śpi do najbliższej pełnej sekundy.
static const constexpr uint64_t WEATHER_SLEEP_US = 60ULL * 1000000ULL;

// Faza Księżyca: czas referencyjnego nowiu i długość miesiąca synodycznego.
static const constexpr time_t MOON_EPOCH_S       = 947182440;
static const constexpr double SYNODIC_MONTH_DAYS = 29.53058867;

// -----------------------------------------------------------------------------
// 3. STATE
// -----------------------------------------------------------------------------
AppConfig g_cfg;                             // konfiguracja z NVS

// Stany widoków — koniec z magicznymi 0/1/2/3.
enum class View : uint8_t { Dashboard, Service, Weather, Config };
static View currentView = View::Dashboard;

// Cykl przycisku: Dashboard -> Weather -> Service -> Config -> Dashboard
static View nextView(View v) {
  switch (v) {
    case View::Dashboard: return View::Weather;
    case View::Weather:   return View::Service;
    case View::Service:   return View::Config;
    case View::Config:    return View::Dashboard;
  }
  return View::Dashboard;
}

unsigned long lastSyncMillis    = 0;
unsigned long lastWeatherMillis = 0;
unsigned long lastWeatherAttemptMillis = 0;  // ostatnia PRÓBA (nie sukces)
unsigned long syncInterval      = DEFAULT_SYNC_INTERVAL; // nadpisywane z NVS w setup()

// DISPLAY & SENSOR OBJECTS
U8G2_ST7305_300X400_F_4W_HW_SPI display(U8G2_R1, PIN_CS, PIN_DC, PIN_RST);
Adafruit_SHTC3 shtc3;
bool hasSensor = false;

// -----------------------------------------------------------------------------
// 4. WEATHER DATA STRUCTURES
// -----------------------------------------------------------------------------
struct Weather {
  char description[48] = "Brak danych";
  char icon[8]         = "";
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
  char    icon[8]   = "";
} forecasts[FORECAST_COUNT];

// -----------------------------------------------------------------------------
// 5. LOCALIZATION (POLISH)
// -----------------------------------------------------------------------------
const char* plMonths[] = {
  "Styczen", "Luty",     "Marzec",    "Kwiecien", "Maj",      "Czerwiec",
  "Lipiec",  "Sierpien", "Wrzesien",  "Pazdziernik", "Listopad", "Grudzien"
};
const char* weekDays[]     = { "Pn", "Wt", "Sr", "Cz", "Pt", "Sb", "Nd" };
// Pełne nazwy dni (ASCII) do nagłówków kart prognozy.
const char* fullWeekDays[] = { "Poniedzialek", "Wtorek", "Sroda", "Czwartek",
                               "Piatek", "Sobota", "Niedziela" };
const char* miniWeekDays[] = { "P",  "W",  "S",  "C",  "P",  "S",  "N"  };

// Wind direction abbreviations (N/NE/E/SE/S/SW/W/NW in 8 steps of 45 deg)
const char* windDirLabel(uint16_t deg) {
  static const char* dirs[] = { "N","NE","E","SE","S","SW","W","NW" };
  return dirs[((deg + 22) % 360) / 45];
}

// -----------------------------------------------------------------------------
// 6. 7-SEGMENT DIGIT DATA (0-9)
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
// 7. DRAWING PRIMITIVES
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
static void drawCenteredText(int baselineY, const char* text) {
  display.setCursor((DISPLAY_W - display.getStrWidth(text)) / 2, baselineY);
  display.print(text);
}

// -----------------------------------------------------------------------------
// 8. UTILITIES
// -----------------------------------------------------------------------------

// time_t -> "HH:MM"
String formatTime(time_t v) {
  if (!v) return "--:--";
  struct tm l;
  localtime_r(&v, &l);
  char s[6];
  strftime(s, sizeof(s), "%H:%M", &l);
  return String(s);
}

// Kopiuje C-string do bufora o stałym rozmiarze, zawsze kończy '\0'.
static void copyCStr(char* dst, size_t cap, const char* src) {
  strncpy(dst, src ? src : "", cap - 1);
  dst[cap - 1] = '\0';
}

int daysInMonth(int month, int year) {
  if (month == 2)
    return ((year % 4 == 0 && year % 100 != 0) || (year % 400 == 0)) ? 29 : 28;
  if (month == 4 || month == 6 || month == 9 || month == 11) return 30;
  return 31;
}

bool buttonPressed() {
  return digitalRead(KEY_PIN) == LOW;
}

// Odbicie styków: pierwsze zbocze + kontrola po 50 ms (blokujące, jak w oryginale).
static bool buttonPressedDebounced() {
  if (!buttonPressed()) return false;
  delay(50);
  return buttonPressed();
}

// Czeka na zwolnienie przycisku — zapobiega wielokrotnemu przełączeniu widoku.
static void waitForButtonRelease() {
  while (buttonPressed()) { delay(10); }
}

// Uśpienie lekkie: wybudzenie timerem albo zboczem LOW na przycisku.
// WOLNO wołać tylko w widokach 0 i 2 — widoki 1 i 3 muszą trzymać USB przy życiu.
static void lightSleep(uint64_t wakeUs) {
  esp_sleep_enable_timer_wakeup(wakeUs);
  gpio_wakeup_enable((gpio_num_t)KEY_PIN, GPIO_INTR_LOW_LEVEL);
  esp_sleep_enable_gpio_wakeup();
  esp_light_sleep_start();
}

// Czy wybudził nas przycisk (z krótkim odbiciem styków)?
static bool wokeByButton() {
  if (esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_GPIO) return false;
  delay(50);
  return buttonPressed();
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
  snprintf(monthHeader, sizeof(monthHeader), "%s %04d", plMonths[month], year);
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
  snprintf(monthHeader, sizeof(monthHeader), "%s %04d", plMonths[nextMonth], nextYear);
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
  snprintf(envStr, sizeof(envStr), "%.1f\xB0""C  %.1f%%", temp.temperature, humidity.relative_humidity);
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
// WEATHER BOARD: GEOMETRIA I POMOCNIKI WIZUALNE
// -----------------------------------------------------------------------------
// Układ 400x300: wstęga 0..21, hero 24..186, łuk dnia 190..252,
// szyna kart 24..230 + karta wnętrza 236..276, footer 276..300.
static constexpr int WX_MARGIN   = 6;    // margines boczny
static constexpr int WX_BAND_H   = 22;   // wysokość czarnej wstęgi nagłówka
static constexpr int WX_HERO_X0  = 0;    // lewa kolumna
static constexpr int WX_HERO_Y0  = 24;
static constexpr int WX_HERO_W   = 226;
static constexpr int WX_HERO_H   = 162;
static constexpr int WX_RAIL_X   = 230;  // prawa szyna kart
static constexpr int WX_RAIL_W   = 164;
static constexpr int WX_CARD_Y0  = 24;
static constexpr int WX_CARD_H   = 66;
static constexpr int WX_CARD_GAP = 4;
static constexpr int WX_INDOOR_Y = 236;  // karta wnętrza
static constexpr int WX_INDOOR_H = 40;
static constexpr int WX_FOOT_Y   = 280;

// Bramki geometrii: zły układ nie wejdzie na urządzenie (błąd kompilacji).
static_assert(WX_HERO_X0 + WX_HERO_W < WX_RAIL_X, "hero nachodzi na szynę");
static_assert(WX_RAIL_X + WX_RAIL_W <= DISPLAY_W - WX_MARGIN, "szyna poza ekranem");
static_assert(WX_CARD_Y0 + FORECAST_COUNT * WX_CARD_H +
              (FORECAST_COUNT - 1) * WX_CARD_GAP <= WX_INDOOR_Y, "karty nachodzą na wnętrze");
static_assert(WX_HERO_Y0 + WX_HERO_H <= 186, "hero za wysoko");
static_assert(WX_INDOOR_Y + WX_INDOOR_H <= WX_FOOT_Y - 4, "wnętrze nachodzi na stopkę");
static_assert(WX_FOOT_Y + 20 <= DISPLAY_H, "footer poza ekranem");

// Największy font temperatury mieszczący liczbę + znacznik stopni w maxWidth.
// Ustawia font i zwraca zmierzoną szerokość tekstu w outWidth.
static void setTempFont(const char* text, int maxWidth, int& outWidth) {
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
static void drawWindArrow(int cx, int cy, int r, int windDeg) {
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

// Postęp dnia 0..1 między wschodem i zachodem; -1 gdy brak danych.
static float dayProgress(time_t sunrise, time_t sunset, time_t now) {
  if (sunrise < MIN_VALID_TIME || sunset <= sunrise) return -1.0f;
  float p = (float)(now - sunrise) / (float)(sunset - sunrise);
  if (p < 0.0f) p = 0.0f;
  if (p > 1.0f) p = 1.0f;
  return p;
}

// Test przy starcie: czysta matematyka + dostępność kropki dziesiętnej w logisoso.
static void wxSelfTest() {
  const bool okMid   = fabsf(dayProgress(1700000000, 1700043200, 1700021600) - 0.5f) < 0.001f;
  const bool okInv   = dayProgress(0, 0, 1700000000) < 0.0f;
  const bool okClamp = fabsf(dayProgress(1700000000, 1700043200, 1700050000) - 1.0f) < 0.001f;
  display.setFont(u8g2_font_logisoso46_tn);
  const bool okDot   = display.getStrWidth("21.4") > display.getStrWidth("214");
  Serial.printf("[WX-SELFTEST] mid=%d inv=%d clamp=%d dot=%d -> %s\n",
                okMid, okInv, okClamp, okDot,
                (okMid && okInv && okClamp && okDot) ? "OK" : "FAIL");
}

// -----------------------------------------------------------------------------
// DRAW: WEATHER BOARD (VIEW 2)
// Układ "poster" (400x300):
//   Wstęga  (y 0..21):               miasto + data + godzina, inwersja
//   Hero    (x 0..225,  y 24..185):  ikona 100x100, duża temperatura, opis, wskaźniki
//   Łuk     (x 0..226,  y 186..252): wschód/zachód + pozycja słońca, księżyc
//   Szyna   (x 230..393, y 24..230): 3 karty prognozy; karta wnętrza 236..276
//   Stopka  (y 276..299):            "< widok" + czas aktualizacji
// -----------------------------------------------------------------------------
static void drawWeatherTopBar(const struct tm& t) {
  char dateStr[32], timeStr[10];
  strftime(dateStr, sizeof(dateStr), "%a %d.%m.%Y", &t);
  strftime(timeStr, sizeof(timeStr), "%H:%M", &t);

  // Czarna wstęga + tekst inwersją (kolor 0 pisze "białe" piksele na czerni).
  display.setDrawColor(1);
  display.drawBox(0, 0, DISPLAY_W, WX_BAND_H);
  display.setDrawColor(0);

  display.setFont(u8g2_font_helvB10_tf);
  display.setCursor(WX_MARGIN, 15);
  display.print(g_cfg.display_city);

  display.setFont(u8g2_font_helvB08_tf);
  int dateW = display.getStrWidth(dateStr);
  display.setCursor((DISPLAY_W - dateW) / 2, 15);
  display.print(dateStr);

  display.setFont(u8g2_font_helvB12_tf);
  int timeW = display.getStrWidth(timeStr);
  display.setCursor(DISPLAY_W - timeW - WX_MARGIN, 16);
  display.print(timeStr);

  display.setDrawColor(1);
  display.drawHLine(0, WX_BAND_H, DISPLAY_W);
}

// Lewa kolumna (0..225, y 24..185): ikona 100x100 + największa liczba na ekranie.
static void drawCurrentWeatherBlock() {
  const int top = WX_HERO_Y0;   // 24

  display.setDrawColor(1);
  display.setFont(u8g2_font_helvB08_tf);
  display.setCursor(WX_MARGIN, top + 16);              // (6, 40)
  display.print("TERAZ");

  // Ikona pełna 100x100 (r > 30 wybiera bitmapę 100x100 — r NIE skaluje).
  drawWeatherSymbol(display, 58, top + 70, weather.icon, 100);   // środek (58, 94)

  // Część całkowita dużym fontem (logisoso ma tylko cyfry), ułamek i "C" małym —
  // dzięki temu wygląd nie zależy od tego, czy font zawiera kropkę dziesiętną.
  char tempStr[12];
  snprintf(tempStr, sizeof(tempStr), "%.1f", weather.temp);
  char* dot = strchr(tempStr, '.');
  const char* fracPart = dot ? dot : "";
  if (dot) *dot = '\0';

  const int tx = 116;
  int tw = 0;
  setTempFont(tempStr, WX_HERO_W - tx - 44, tw);       // rezerwa na ".N" + "°C"
  display.setCursor(tx, top + 76);                     // baseline 100
  display.print(tempStr);

  display.setFont(u8g2_font_helvB10_tf);
  display.setCursor(tx + tw + 1, top + 76);
  display.print(fracPart);
  const int fw = display.getStrWidth(fracPart);

  // Znacznik stopni + "C" (logisoso nie ma glyphu stopnia).
  display.drawCircle(tx + tw + fw + 7, top + 48, 4);   // środek (…, 72)
  display.setFont(u8g2_font_helvB14_tf);
  display.setCursor(tx + tw + fw + 13, top + 62);      // baseline 86
  display.print("C");

  // Odczuwalna.
  display.setFont(u8g2_font_helvB08_tf);
  char feelsStr[24];
  snprintf(feelsStr, sizeof(feelsStr), "odcz. %.1f\xB0""C", weather.feelsLike);
  display.setCursor(tx, top + 94);                     // baseline 118
  display.print(feelsStr);

  // Opis pogody: OWM zwraca małe litery — pierwsza wielka, przycięcie do szerokości.
  char desc[40];
  snprintf(desc, sizeof(desc), "%s", weather.description);
  if (desc[0] >= 'a' && desc[0] <= 'z') desc[0] = (char)(desc[0] - 32);
  display.setFont(u8g2_font_helvB12_tf);
  for (size_t len = strlen(desc); len > 3 && display.getStrWidth(desc) > WX_HERO_W - 2 * WX_MARGIN; len--)
    desc[len - 1] = '\0';
  display.setCursor(WX_MARGIN, top + 140);             // baseline 164
  display.print(desc);

  // Pasek wskaźników: strzałka wiatru + wiatr . wilgotność . ciśnienie.
  drawWindArrow(12, top + 152, 9, weather.windDeg);    // środek (12, 176)
  char metrics[40];
  snprintf(metrics, sizeof(metrics), "%.1f m/s %s . %u%% . %u hPa",
           weather.wind, windDirLabel(weather.windDeg),
           (unsigned)weather.humidity, (unsigned)weather.pressure);
  display.setFont(u8g2_font_helvB08_tf);
  display.setCursor(26, top + 156);                    // baseline 180
  display.print(metrics);
}

// Prawa szyna (x 230..393, y 24..230): 3 karty prognozy z paskiem opadu.
static void drawForecastBlock() {
  // Pasek w karcie = opad. Skala: 0..maxRain, ale nie mniej niz 3 mm,
  // zeby mzawka rysowala krotki slupek zamiast pelnego paska.
  float maxRain = 0.0f;
  for (uint8_t i = 0; i < FORECAST_COUNT; i++) {
    if (!forecasts[i].timestamp) continue;
    if (forecasts[i].rain > maxRain) maxRain = forecasts[i].rain;
  }
  if (maxRain < 3.0f) maxRain = 3.0f;

  for (uint8_t i = 0; i < FORECAST_COUNT; i++) {
    const int fx = WX_RAIL_X;
    const int fy = WX_CARD_Y0 + i * (WX_CARD_H + WX_CARD_GAP);

    display.setDrawColor(1);
    display.drawRFrame(fx, fy, WX_RAIL_W, WX_CARD_H, 4);

    if (!forecasts[i].timestamp) continue;                 // pusta karta: tylko ramka

    struct tm fl;
    localtime_r(&forecasts[i].timestamp, &fl);
    const int wd = (fl.tm_wday == 0) ? 6 : fl.tm_wday - 1;   // 0 = poniedzialek
    char label[24];
    snprintf(label, sizeof(label), "%s %d", fullWeekDays[wd], fl.tm_mday);

    // Nagłówek karty: czarna wstęga + biały tekst (jak pasek miasta na dashboardzie).
    display.setDrawColor(1);
    display.drawBox(fx + 1, fy + 1, WX_RAIL_W - 2, 13);
    display.setDrawColor(0);
    display.setFont(u8g2_font_helvB10_tf);
    display.setCursor(fx + 8, fy + 12);
    display.print(label);
    display.setDrawColor(1);

    // Ikona mini 50x50: r <= 30 wybiera bitmapę 50 px (r NIE skaluje!).
    drawWeatherSymbol(display, fx + 42, fy + 39, forecasts[i].icon, 25);

    display.setFont(u8g2_font_helvB14_tf);
    char ft[10];
    snprintf(ft, sizeof(ft), "%.0f\xB0" "C", forecasts[i].temp);
    display.setCursor(fx + 80, fy + 31);
    display.print(ft);

    display.setFont(u8g2_font_helvB08_tf);
    char fr[12];
    snprintf(fr, sizeof(fr), "%.1f mm", forecasts[i].rain);
    display.setCursor(fx + 80, fy + 43);
    display.print(fr);

    // Pasek opadu: ramka 68x7 + wypełnienie proporcjonalne do 0..maxRain (legenda: "mm" wyżej).
    const int barX = fx + 80, barY = fy + 50, barW = 68, barH = 7;
    display.drawFrame(barX, barY, barW, barH);
    float r = forecasts[i].rain / maxRain;
    if (r < 0.0f) r = 0.0f;
    if (r > 1.0f) r = 1.0f;
    const int fill = (int)(r * (barW - 2));
    if (fill > 0) display.drawBox(barX + 1, barY + 1, fill, barH - 2);
  }
}

// Nazwa fazy Księżyca dla podanego czasu (wiek w dniach liczony od znanego nowiu)
static const char* moonPhaseName(time_t now) {
  double age = fmod(difftime(now, MOON_EPOCH_S) / 86400.0, SYNODIC_MONTH_DAYS);
  if (age < 0) age += SYNODIC_MONTH_DAYS;
  if (age < 1.85)  return "Now";
  if (age < 7.38)  return "Przebywa";
  if (age < 14.77) return "Pierwsza kw.";
  if (age < 16.61) return "Pelnia";
  if (age < 23.15) return "Ostatnia kw.";
  return "Zanika";
}

// Łuk dnia (y 190..236) z pozycją Słońca "teraz" i fazą Księżyca pod nim.
static void drawAstronomyBlock() {
  const int cx = 113, cy = 236, Rx = 98, Ry = 46;
  const time_t now = time(nullptr);

  display.setDrawColor(1);
  for (int a = 0; a <= 180; a += 2) {
    const float rad = a * DEG_TO_RAD;
    const int px = cx - (int)lroundf(cosf(rad) * Rx);   // a=0 -> lewa strona (wschód)
    const int py = cy - (int)lroundf(sinf(rad) * Ry);
    display.drawPixel(px, py);
  }
  display.drawHLine(cx - Rx, cy, 2 * Rx);              // horyzont

  const float p = dayProgress(weather.sunrise, weather.sunset, now);
  if (p >= 0.0f) {
    const float rad = p * PI;
    const int sx = cx - (int)lroundf(cosf(rad) * Rx);
    const int sy = cy - (int)lroundf(sinf(rad) * Ry);
    display.drawCircle(sx, sy, 6);
    display.drawDisc(sx, sy, 3);
  }

  display.setFont(u8g2_font_helvB08_tf);
  char s[24];
  snprintf(s, sizeof(s), "wsch %s", formatTime(weather.sunrise).c_str());
  display.setCursor(cx - Rx, cy + 12);                 // (15, 248)
  display.print(s);

  snprintf(s, sizeof(s), "zach %s", formatTime(weather.sunset).c_str());
  const int sw = display.getStrWidth(s);
  display.setCursor(cx + Rx - sw, cy + 12);
  display.print(s);

  if (now >= MIN_VALID_TIME) {
    drawMoonSymbol(display, 22, 262, 10, now);
    display.setFont(u8g2_font_helvB08_tf);
    display.setCursor(40, 266);
    display.print(moonPhaseName(now));
  }
}

// Prawa strona, pas 236..276: karta z odczytem SHTC3.
static void drawSensorBlock() {
  display.setDrawColor(1);
  display.drawRFrame(WX_RAIL_X, WX_INDOOR_Y, WX_RAIL_W, WX_INDOOR_H, 4);

  // Nagłówek karty: czarna wstęga + biały tekst (jak w kartach pogody).
  display.drawBox(WX_RAIL_X + 1, WX_INDOOR_Y + 1, WX_RAIL_W - 2, 13);
  display.setDrawColor(0);
  display.setFont(u8g2_font_helvB10_tf);
  display.setCursor(WX_RAIL_X + 8, WX_INDOOR_Y + 12);
  display.print("Wewnatrz");
  display.setDrawColor(1);

  if (!hasSensor) return;

  sensors_event_t hum, tmp;
  shtc3.getEvent(&hum, &tmp);

  char s1[20], s2[16];
  snprintf(s1, sizeof(s1), "%.1f\xB0" "C", tmp.temperature);
  snprintf(s2, sizeof(s2), "%.0f%%", hum.relative_humidity);

  display.setFont(u8g2_font_helvB14_tf);
  display.setCursor(WX_RAIL_X + 10, WX_INDOOR_Y + 33);  // (240, 269)
  display.print(s1);

  const int w2 = display.getStrWidth(s2);
  display.setCursor(WX_RAIL_X + WX_RAIL_W - w2 - 10, WX_INDOOR_Y + 33);
  display.print(s2);
}

// Stopka (y 276..299): podpowiedź przycisku + czas ostatniej aktualizacji.
static void drawWeatherFooter() {
  char updStr[30];
  const time_t lastUpd = lastWeatherMillis
      ? (time(nullptr) - (time_t)((millis() - lastWeatherMillis) / 1000))
      : 0;
  if (lastUpd > 0) {
    struct tm updTm;
    localtime_r(&lastUpd, &updTm);
    strftime(updStr, sizeof(updStr), "akt. %H:%M", &updTm);
  } else {
    strcpy(updStr, "akt. --:--");
  }

  display.setDrawColor(1);
  display.drawHLine(0, WX_FOOT_Y - 4, DISPLAY_W);      // linia na y=276

  display.setFont(u8g2_font_helvB08_tf);
  display.setCursor(WX_MARGIN, WX_FOOT_Y + 10);        // (6, 290)
  display.print("< widok");

  const int uw = display.getStrWidth(updStr);
  display.setCursor(DISPLAY_W - uw - WX_MARGIN, WX_FOOT_Y + 10);
  display.print(updStr);
}

void drawWeatherBoard(struct tm timeinfo) {
  drawWeatherTopBar(timeinfo);

  if (!weather.valid) {
    // Stan bez danych: sam komunikat + stopka (bez pustych ramek kart).
    display.setFont(u8g2_font_helvB14_tf);
    drawCenteredText(150, "Brak danych pogody");
    display.setFont(u8g2_font_helvB08_tf);
    drawCenteredText(172, "polacz Wi-Fi i ustaw klucz OWM");
    drawWeatherFooter();
    return;
  }

  drawCurrentWeatherBlock();   // lewa góra: bohater dnia
  drawForecastBlock();         // prawa szyna: 3 karty prognozy
  drawAstronomyBlock();        // lewy dół: łuk dnia + Księżyc
  drawSensorBlock();           // prawy dół: karta wnętrza
  drawWeatherFooter();         // stopka
}

// -----------------------------------------------------------------------------
// DRAW: PANEL NAGŁÓWKA (wspólny dla trybu serwisowego i konfiguracji)
// -----------------------------------------------------------------------------
static void drawInfoPanelHeader(const char* title, int iconY, int titleY) {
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

static void drawExitHint(int y) {
  display.setFont(u8g2_font_helvB08_tf);
  drawCenteredText(y, "[ Press KEY to return ]");
}

// -----------------------------------------------------------------------------
// DRAW: SERVICE MODE
// -----------------------------------------------------------------------------
void drawServiceMode(struct tm timeinfo) {
  drawInfoPanelHeader("SERVICE MODE", 90, 140);

  display.setFont(u8g2_font_helvB12_tf);
  drawCenteredText(180, "USB port is now active.");
  drawCenteredText(205, "You can safely upload code.");

  display.setFont(u8g2_font_helvB08_tf);
  char timeStr[24];
  snprintf(timeStr, sizeof(timeStr), "System time: %02d:%02d:%02d",
           timeinfo.tm_hour, timeinfo.tm_min, timeinfo.tm_sec);
  drawCenteredText(250, timeStr);

  drawExitHint(270);
}

// -----------------------------------------------------------------------------
// 10. OPENWEATHERMAP: HTTP HELPERS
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
// 10. OPENWEATHERMAP: FETCH
// -----------------------------------------------------------------------------
void fetchWeather() {
  WiFiClientSecure c;
  c.setCACert(OWM_CA_CERT);
  if (!c.connect("api.openweathermap.org", 443)) return;
  if (!sendOwmGet(c, owmPath("weather"))) { c.stop(); return; }

  // Filtr deserializacji: tylko pola, których faktycznie używamy.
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
  copyCStr(weather.description, sizeof(weather.description),
           d["weather"][0]["description"] | "");
  copyCStr(weather.icon, sizeof(weather.icon),
           d["weather"][0]["icon"] | "");
  weather.valid       = true;
  lastWeatherMillis   = millis();
}

void fetchForecast() {
  WiFiClientSecure c;
  c.setCACert(OWM_CA_CERT);
  if (!c.connect("api.openweathermap.org", 443)) return;
  if (!sendOwmGet(c, owmPath("forecast"))) { c.stop(); return; }

  // Filtr deserializacji: 40 slotów 3-godzinnych, tylko potrzebne pola.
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
          forecasts[selected - 1].temp      = a["main"]["temp"]     | 0.0f;
          forecasts[selected - 1].humidity  = a["main"]["humidity"] | 0;
          forecasts[selected - 1].rain      = a["rain"]["3h"]       | 0.0f;
          copyCStr(forecasts[selected - 1].icon,
                   sizeof(forecasts[selected - 1].icon),
                   a["weather"][0]["icon"] | "");
        }
        continue;
      }
    }

    forecasts[selected].timestamp = ts;
    forecasts[selected].temp      = a["main"]["temp"]     | 0.0f;
    forecasts[selected].humidity  = a["main"]["humidity"] | 0;
    forecasts[selected].rain      = a["rain"]["3h"]       | 0.0f;
    copyCStr(forecasts[selected].icon, sizeof(forecasts[selected].icon),
             a["weather"][0]["icon"] | "");
    if (++selected == FORECAST_COUNT) break;
  }
}

// -----------------------------------------------------------------------------
// 11. WIFI & NTP SYNCHRONIZATION
// -----------------------------------------------------------------------------
// Ekran "Connecting..." — kropki pokazują postęp prób łączenia.
static void drawConnectingScreen(int attempts) {
  display.clearBuffer();
  display.setFont(u8g2_font_open_iconic_www_6x_t);
  int iconW = display.getStrWidth("Q");
  display.setCursor((DISPLAY_W - iconW) / 2, 140);
  display.print("Q");

  display.setFont(u8g2_font_helvB14_tf);
  char connStr[20];
  snprintf(connStr, sizeof(connStr), "Connecting%.*s", attempts % 4, "...");
  drawCenteredText(180, connStr);
  display.sendBuffer();
}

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
    drawConnectingScreen(attempts);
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
    drawCenteredText(180, "Connected!");
    display.sendBuffer();

    Serial.println("\nConnected! Syncing time...");
    configTzTime(TZ_RULE_PL, g_cfg.ntp_server);
    struct tm timeinfo;
    if (getLocalTime(&timeinfo, 10000))
      Serial.println("Time synced!");
    delay(1000);

    // Fetch weather while WiFi is up
    display.clearBuffer();
    display.setFont(u8g2_font_helvB14_tf);
    drawCenteredText(160, "Pobieranie pogody...");
    display.sendBuffer();
    fetchWeather();
    fetchForecast();
    delay(500);
  } else {
    Serial.println("\nNo Wi-Fi.");
    display.setFont(u8g2_font_helvB14_tf);
    drawCenteredText(160, "Wi-Fi Error!");
    display.sendBuffer();
    delay(3000);
  }

  lastWeatherAttemptMillis = millis();
  lastSyncMillis = millis();
  WiFi.disconnect(true);
  WiFi.mode(WIFI_OFF);
  Serial.println("Wi-Fi off.");
}

// Connect WiFi only for a weather update (without NTP)
void refreshWeatherOverWifi() {
  if (strlen(g_cfg.wifi_ssid) == 0) return;
  lastWeatherAttemptMillis = millis();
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
// 12. CONFIG MODE (VIEW 3) – SoftAP + serwer HTTP z formularzem konfiguracji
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

// Escapowanie tekstu do kontekstu atrybutu HTML (value="...").
static void htmlEscape(String& out, const char* s) {
  if (!s) return;
  for (const char* p = s; *p; ++p) {
    switch (*p) {
      case '&':  out += "&amp;";  break;
      case '<':  out += "&lt;";   break;
      case '>':  out += "&gt;";   break;
      case '"':  out += "&quot;"; break;
      case '\'': out += "&#39;";  break;
      default:   out += *p;       break;
    }
  }
}

// dopisz pole tekstowe do HTML
static void htmlField(String &h, const char* label, const char* name,
                      const char* value, bool password = false) {
  h += "<label>"; h += label; h += "</label>\n";
  h += "<input type=\""; h += (password ? "password" : "text");
  h += "\" name=\""; h += name;
  h += "\" value=\"";
  if (!password) htmlEscape(h, value);   // sekretów nigdy nie odsyłamy do klienta
  h += "\"";
  if (password) h += " placeholder=\"pozostaw puste, aby nie zmieniac\"";
  h += ">\n";
}

static void handleConfigRoot() {
  Serial.printf("[Config] GET / od %s\n", httpServer.client().remoteIP().toString().c_str());
  String h = FPSTR(CFG_HTML_HEAD);

  htmlField(h, "SSID sieci Wi-Fi",  "wifi_ssid",     g_cfg.wifi_ssid);
  htmlField(h, "Hasło (wpisz nowe, aby zmienić)", "wifi_password", "", true);
  htmlField(h, "Serwer NTP",        "ntp_server",    g_cfg.ntp_server);
  htmlField(h, "OWM API Key (wpisz nowy, aby zmienić)", "owm_api_key", "", true);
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
    h += "<div class=\"err\">";
    htmlEscape(h, saveStatusMsg.c_str());
    h += "</div>\n";
    saveStatusMsg = "";
  }
  h += FPSTR(CFG_HTML_FOOT);
  httpServer.send(200, "text/html; charset=utf-8", h);
}

// Przekierowanie 302 (WebServer nie ma setRedirect/redirect)
static void sendRedirect(const char* location) {
  httpServer.sendHeader("Location", location, true);
  httpServer.send(302, "text/plain", "");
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
    sendRedirect("/");
    return;
  }

  auto copyField = [](char* dst, size_t cap, const String& v) {
    strncpy(dst, v.c_str(), cap - 1);
    dst[cap - 1] = '\0';
  };
  copyField(g_cfg.wifi_ssid, sizeof(g_cfg.wifi_ssid), sSsid);
  // Puste pole hasła/klucza = "nie zmieniaj" (formularz nie odsyła sekretów).
  if (sPass.length())
    copyField(g_cfg.wifi_password, sizeof(g_cfg.wifi_password), sPass);
  copyField(g_cfg.ntp_server, sizeof(g_cfg.ntp_server),
            sNtp.length() ? sNtp : "pool.ntp.org");
  if (sKey.length())
    copyField(g_cfg.owm_api_key, sizeof(g_cfg.owm_api_key), sKey);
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
  (void)timeinfo;   // ekran nie zależy od czasu

  drawInfoPanelHeader("CONFIG MODE", 80, 125);

  display.setFont(u8g2_font_helvB12_tf);
  drawCenteredText(152, "Network (AP):");
  drawCenteredText(172, g_cfg.ap_ssid);

  String passStr = "Password: ";
  passStr += g_cfg.ap_password;
  drawCenteredText(196, passStr.c_str());

  String ipStr = "http://" + WiFi.softAPIP().toString();
  drawCenteredText(222, ipStr.c_str());

  display.setFont(u8g2_font_helvB08_tf);
  char stStr[32];
  snprintf(stStr, sizeof(stStr), "Clients connected: %d", (int)WiFi.softAPgetStationNum());
  drawCenteredText(238, stStr);

  drawCenteredText(252, "Connect your phone to this network and open the URL.");
  drawExitHint(270);
}

// -----------------------------------------------------------------------------
// 13. VIEW HANDLERS
// -----------------------------------------------------------------------------

// Okresowa synchronizacja czasu i pogody (poza trybem konfiguracyjnym).
static void handlePeriodicSync() {
  // W trybie CONFIG (AP aktywny) nie dotykamy WiFi STA!
  if (inConfigMode) return;
  if (strlen(g_cfg.wifi_ssid) == 0) return;

  // Okresowy re-sync czasu (sieć podnoszona tylko na czas synchronizacji).
  if (millis() - lastSyncMillis > syncInterval)
    syncTimeNTP();

  // Pogoda: ponawiaj także po błędzie (weather.valid == false).
  const bool stale = !weather.valid ||
                     (millis() - lastWeatherMillis > WEATHER_UPD);
  if (stale && millis() - lastWeatherAttemptMillis > WEATHER_UPD) {
    lastWeatherAttemptMillis = millis();
    refreshWeatherOverWifi();
  }
}

// Nieblokujący odczyt czasu lokalnego.
// getLocalTime() blokuje do 5 s, gdy czas nie jest zsynchronizowany (rok <= 2016)
// -> przycisk "nie reaguje"; dlatego czytamy time()/localtime_r() bez czekania.
static struct tm readLocalTime() {
  struct tm tmNow{};
  time_t nowTs = time(nullptr);
  if (nowTs < MIN_VALID_TIME) {
    struct tm zero = { 0, 0, 0, 1, 0, 69, 4, 0, 0 };
    tmNow = zero;
  } else {
    localtime_r(&nowTs, &tmNow);
  }
  return tmNow;
}

// VIEW 0: DASHBOARD — clock, calendars, sensor; light sleep do pełnej sekundy.
static void handleDashboardView(struct tm timeinfo) {
  display.clearBuffer();
  drawBatteryInfo();
  drawClock(timeinfo);
  drawCalendars(timeinfo);
  drawEnvironment();
  display.sendBuffer();

  struct timeval tv;
  gettimeofday(&tv, NULL);
  uint64_t sleepUs = 1000000ULL - tv.tv_usec;
  lightSleep(sleepUs);

  if (wokeByButton()) {
    currentView = nextView(currentView);
    waitForButtonRelease();
  }
}

// VIEW 1: SERVICE MODE — bez uśpienia, port USB aktywny.
static void handleServiceView(struct tm timeinfo) {
  if (buttonPressedDebounced()) {
    currentView = nextView(currentView);
    waitForButtonRelease();
  }
  if (currentView == View::Service) {
    display.clearBuffer();
    drawServiceMode(timeinfo);
    display.sendBuffer();
    delay(100);
  }
}

// VIEW 2: WEATHER BOARD — light sleep 60 s lub wybudzenie przyciskiem.
static void handleWeatherView(struct tm timeinfo) {
  display.clearBuffer();
  drawWeatherBoard(timeinfo);
  display.sendBuffer();

  lightSleep(WEATHER_SLEEP_US);

  if (wokeByButton()) {
    currentView = nextView(currentView);
    waitForButtonRelease();
  }
}

// VIEW 3: CONFIG MODE (SoftAP + HTTP) — BEZ UŚPIENIA!
// Port USB musi pozostać aktywny (wgrywanie firmware).
static void handleConfigView(struct tm timeinfo) {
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

  if (buttonPressedDebounced()) {
    stopConfigAP();
    currentView = View::Dashboard;
    waitForButtonRelease();
  }
}

// -----------------------------------------------------------------------------
// 14. SETUP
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
    currentView = View::Config;
  }

  wxSelfTest();  // self-test układu/geometrii — wynik na serialu
}

// -----------------------------------------------------------------------------
// 15. MAIN LOOP
// VIEW 0: Dashboard (calendar + clock + sensor)
// VIEW 1: Service mode (USB upload)
// VIEW 2: Weather board (current + 3-day forecast)
// VIEW 3: Config mode (SoftAP + HTTP)
// Button: short press cycles Dashboard -> Weather -> Service -> Config -> Dashboard
// -----------------------------------------------------------------------------
void loop() {
  handlePeriodicSync();

  struct tm timeinfo = readLocalTime();

  switch (currentView) {
    case View::Dashboard: handleDashboardView(timeinfo); break;
    case View::Service:   handleServiceView(timeinfo);   break;
    case View::Weather:   handleWeatherView(timeinfo);   break;
    case View::Config:    handleConfigView(timeinfo);    break;
  }
}
