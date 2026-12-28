#include "ui_views.h"
#include "ui_primitives.h"
#include "board_config.h"
#include "app_types.h"
#include "hw_peripherals.h"
#include "net_weather.h"
#include "weather_icons.h"
#include <math.h>
#include <WiFi.h>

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

// time_t -> "HH:MM"
String formatTime(time_t v) {
  if (!v) return "--:--";
  struct tm l;
  localtime_r(&v, &l);
  char s[6];
  strftime(s, sizeof(s), "%H:%M", &l);
  return String(s);
}


int daysInMonth(int month, int year) {
  if (month == 2)
    return ((year % 4 == 0 && year % 100 != 0) || (year % 400 == 0)) ? 29 : 28;
  if (month == 4 || month == 6 || month == 9 || month == 11) return 30;
  return 31;
}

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

// Postęp dnia 0..1 między wschodem i zachodem; -1 gdy brak danych.
static float dayProgress(time_t sunrise, time_t sunset, time_t now) {
  if (sunrise < MIN_VALID_TIME || sunset <= sunrise) return -1.0f;
  float p = (float)(now - sunrise) / (float)(sunset - sunrise);
  if (p < 0.0f) p = 0.0f;
  if (p > 1.0f) p = 1.0f;
  return p;
}

// Test przy starcie: czysta matematyka + dostępność kropki dziesiętnej w logisoso.
void wxSelfTest() {
  const bool okMid   = fabsf(dayProgress(1700000000, 1700043200, 1700021600) - 0.5f) < 0.001f;
  const bool okInv   = dayProgress(0, 0, 1700000000) < 0.0f;
  const bool okClamp = fabsf(dayProgress(1700000000, 1700043200, 1700050000) - 1.0f) < 0.001f;
  display.setFont(u8g2_font_logisoso46_tn);
  const bool okDot   = display.getStrWidth("21.4") > display.getStrWidth("214");
  Serial.printf("[WX-SELFTEST] mid=%d inv=%d clamp=%d dot=%d -> %s\n",
                okMid, okInv, okClamp, okDot,
                (okMid && okInv && okClamp && okDot) ? "OK" : "FAIL");
}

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

void drawDashboard(struct tm timeinfo) {
  display.clearBuffer();
  drawBatteryInfo();
  drawClock(timeinfo);
  drawCalendars(timeinfo);
  drawEnvironment();
  display.sendBuffer();
}
