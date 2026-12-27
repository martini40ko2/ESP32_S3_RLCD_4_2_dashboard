# Plan: redesign wizualny planszy pogody (widok 2) — "poster" 1-bit

Data: 2026-12-27 23:04
Plik docelowy: `src/main.cpp` (jedyne źródło), opcjonalnie `AGENTS.md` na końcu.

---

## 1. Goal

Podnieść atrakcyjność wizualną planszy pogody (widok 2) bez zmiany sprzętu, danych i logiki sieciowej: silna hierarchia typograficzna, czarna wstęga nagłówka, wielka temperatura, łuk dnia słońca, karty prognozy na szynie i rastrowe (dither) separatory — wszystko w 1-bitowej grafice 400×300.

---

## 2. Current context / assumptions

### 2.1 Sprzęt i ograniczenia (nie do ruszenia)

- Panel: Waveshare ESP32-S3-RLCD 4.2", **ST7305, 400×300, 1 bit** (czerń/biel, brak szarości, bez podświetlenia — RLCD).
- Instancja wyświetlacza MUSI pozostać:
  `U8G2_ST7305_300X400_F_4W_HW_SPI display(U8G2_R1, PIN_CS, PIN_DC, PIN_RST);` (`src/main.cpp:84`).
  To pełny framebuffer 15 000 B; każdy redraw to `clearBuffer()` → rysowanie → `sendBuffer()`.
- Widok 2 (`handleWeatherView`, `src/main.cpp:1178`) rysuje raz i idzie w light sleep 60 s. **Brak animacji, brak kosztu klatki** — liczy się wyłącznie statyczny układ. Zmiana nie może dodać wywołań sieciowych ani blokować snu.
- U8g2 dostępne prymitywy: `drawBox`, `drawFrame`, `drawRFrame`, `drawCircle`, `drawDisc`, `drawLine`, `drawHLine`, `drawVLine`, `drawPixel`, `setDrawColor(0/1)`.

### 2.2 Co jest teraz (stan faktyczny w repo, commit `68d7efb`)

Cała plansza pogody to 7 funkcji w `src/main.cpp`, sekcja "DRAW: WEATHER BOARD (VIEW 2)" (linie ok. 419–636):

| Funkcja | Linia | Co robi dziś |
|---|---|---|
| `drawWeatherTopBar(const struct tm&)` | 427 | miasto (helvB10) + data (helvB10) + godzina (helvB12) na białym tle, kreska na y=15 |
| `drawCurrentWeatherBlock()` | 449 | ikona 100×100 @ (50,38), temperatura helvB24 @ (90,60), opis @ (2,90), wiatr/wilg./ciśn. helvB08 w kolumnie |
| `drawForecastBlock()` | 489 | 3 kolumny po 66 px (x 203, 269, 335), ikona mini 50×50, temp, opad |
| `moonPhaseName(time_t)` | 533 | nazwa fazy Księżyca (zostaje bez zmian) |
| `drawAstronomyBlock()` | 545 | "Wschod:/Zachod:" + `drawMoonSymbol` @ (170,185) |
| `drawSensorBlock()` | 572 | SHTC3 w prawym dolnym rogu (x 226) |
| `drawWeatherFooter()` | 590 | "Akt. HH:MM" + "< widok" na y=295 |
| `drawWeatherBoard(time_t)` | 610 | kompozycja + 3 linie podziału (x=199, y=161, x=220) |

Pomocnicze, których **nie wolno usuwać** (AGENTS.md §9 pkt 3): `drawDigit`, `drawClock`, `drawCalendars`, `drawEnvironment`, `drawBatteryInfo`, `drawCenteredText`, `formatTime`, `windDirLabel`, `weatherIconLabel`, tablice lokalizacji, `drawWeatherSymbol`, `drawMoonPhase`/`drawMoonSymbol`, `weatherIconBitmap`.

Funkcje z `src/weather_icons.h`:

```cpp
inline void drawWeatherSymbol(U8G2 &display, int cx, int cy, const String &icon, int r);
```
**Uwaga krytyczna:** parametr `r` to tylko selektor rozmiaru, **nie skaluje**. `r <= 30` → bitmapa mini 50×50, `r > 30` → bitmapa pełna 100×100. Rysowanie jest wyśrodkowane w `(cx, cy)`. Jeśli podasz `r=100`, dostaniesz dokładnie 100×100 px.

```cpp
inline void drawMoonSymbol(U8G2 &display, int cx, int cy, int r, time_t now);
```
Rysuje okrąg + wypełnioną część oświetloną o promieniu `r`.

### 2.3 Dane dostępne w globalach (bez zmian w logice)

```cpp
struct Weather { String description; String icon; float temp, feelsLike, wind;
                 uint16_t pressure, windDeg; uint8_t humidity;
                 time_t sunrise, sunset; bool valid; } weather;
struct Forecast { time_t timestamp; float temp, rain; uint8_t humidity; String icon; }
                forecasts[FORECAST_COUNT];   // FORECAST_COUNT = 3
bool hasSensor;                              // SHTC3
unsigned long lastWeatherMillis;
```

### 2.4 Fonty — co realnie istnieje w używanym U8g2 2.36.18

Sprawdzone w `.pio/libdeps/esp32_s3/U8g2/src/clib/u8g2.h`: dostępne są m.in.
`u8g2_font_logisoso30_tn`, `u8g2_font_logisoso38_tn`, `u8g2_font_logisoso46_tn`,
`u8g2_font_helvB08/10/12/14_tf`, `u8g2_font_fub14/17/20_tf`.

Sufiks `_tn` = tylko cyfry i kilka znaków interpunkcyjnych — **kropka dziesiętna i minus mogą nie istnieć**. Dlatego krok T1 zawiera automatyczny test szerokości `"21.4"` vs `"214"`; jeśli kropka nie jest obsługiwana, plan B jest w T3.

Fonty `helvB*_tf` są ASCII-only: **żadnych polskich znaków diakrytycznych** — etykiety piszemy bez ogonków (tak jak dziś: "Wschod:", "Wilg:").

### 2.5 Environment (zweryfikowany w tej sesji)

- Repo: `C:\Users\Marcin\Documents\PlatformIO\Projects\ESP32_S3_RLCD_4_2_dashboard`, branch `main`, drzewo czyste.
- `pio` NIE jest na PATH. Zawsze:
  `"C:\Users\Marcin\.platformio\penv\Scripts\python.exe" -m platformio run`
- Shell to git-bash (MSYS); ścieżki natywne podawaj w formie `C:/...` z ukośnikami.
- **Brak kompilatora hosta** (sprawdzone: `g++`, `clang++`, `cl` nie istnieją). Nie da się uruchomić testów jednostkowych na PC — patrz §5 (strategia walidacji).
- `AGENTS.md`: tekst na ekranie konfiguracji jest po angielsku, ale plansza pogody jest po polsku (ASCII). Ten plan zachowuje polski ASCII na planszy pogody, żeby nie robić dwóch języków na jednym urządzeniu.

---

## 3. Architecture / proposed approach

Zamiast dodawać nowy kod obok istniejącego, **podmieniamy ciała 7 istniejących funkcji** (`drawWeatherTopBar`, `drawCurrentWeatherBlock`, `drawForecastBlock`, `drawAstronomyBlock`, `drawSensorBlock`, `drawWeatherFooter`, `drawWeatherBoard`) na nowy układ — zero nowych funkcji-widoków, zero martwego kodu, brak ryzyka "not declared in this scope". Dochodzą tylko 5 małych helperów rysunkowych + blok stałych układu z `static_assert` (błędy geometrii wywalają build, a nie ekran).

Nowa kompozycja: **czarna wstęga nagłówka** (miasto/data/godzina inwersją), **lewa kolumna** = bohater dnia (ikona 100×100 + największa liczba na ekranie + opis + pasek metryk) i pod nim **łuk dnia** (wschód → zachód słońca z pozycją Słońca "teraz") oraz wiersz Księżyca, **prawa szyna** = trzy karty prognozy z paskami temperatur + karta wnętrza, **dolna stopka** = podpowiedź + czas aktualizacji. Separatory to rastrowe linie zamiast ciężkich kresek.

---

## 4. Projekt wizualny (specyfikacja — implementuj DOSŁOWNIE)

### 4.1 Mapa ekranu 400×300

```
 y=0   +======================================================+
       | #Ruda Slaska#      #Sun 27.12.2026#          #23:04#  |  <- czarna wstega, bialy tekst (0..21)
 y=22  +------------------------------------------------------+
       | TERAZ (6,40)          .--------------------------.    |
 y=24  |                       | karta dnia 0        Pn 28 |    |
       |      .--------.  21.4 |  [ikona]  3C              |    |
       |      |  ikona  |   oC |           1.2 mm         |    |
       |      | 100x100 | odcz.|  [========------]         |    |
       |      |  (58,94)| 18.6 |                           |    |
       |      '--------'       '--------------------------'    |
       |  Zachmurzenie umiarkowane       | karta dnia 1 |     |
       |  [>] 4.2 m/s SW . 78% . 1012hPa | karta dnia 2 |     |
 y=186 +-------------------.------------+------------------+   |
       |     .--~--o--~--.  |  WEWNATRZ              |   |   |
       |   /               \|  21.4C      43%       |   |   |
 y=190 |  wsch 06:12  zach 15:52                       |   |   |
       | (moon) Pelnia                                 |   |   |
 y=280 +------------------------------------------------------+
       | < widok                                   akt. 23:04|
 y=300 +======================================================+
```

### 4.2 Tabela współrzędnych (źródło prawdy)

| Element | Font | x | baseline y | Uwagi |
|---|---|---|---|---|
| Wstęga nagłówka | — | 0 | 0 | `drawBox(0,0,400,22)`, kolor 1, potem `setDrawColor(0)` |
| Miasto | `u8g2_font_helvB10_tf` | 6 | 15 | `g_cfg.display_city` |
| Data | `u8g2_font_helvB08_tf` | wyśrodkowana | 15 | format `"%a %d.%m.%Y"` |
| Godzina | `u8g2_font_helvB12_tf` | 394 - szerokość | 16 | format `"%H:%M"` |
| "TERAZ" | `helvB08_tf` | 6 | 40 | |
| Ikona bieżąca 100×100 | — | środek 58 | środek 94 | `drawWeatherSymbol(display, 58, 94, weather.icon, 100)` |
| Temperatura | `logisoso46_tn` (auto 46/38/30) | 116 | 100 | tekst `"%.1f"`, auto-dopasowanie szerokości |
| Znacznik stopni | — | 116 + szerokość + 9 | 72 (środek) | `drawCircle(x, 72, 4)` |
| "C" | `helvB14_tf` | 116 + szerokość + 15 | 86 | |
| "odcz. NN.N°C" | `helvB08_tf` | 116 | 118 | `"%s"` z `\xB0` |
| Opis pogody | `helvB12_tf` | 6 | 164 | pierwsza litera wielka, przycięte do 388 px |
| Metryki | `helvB08_tf` | 6 | 180 | strzałka wiatru @ (12,176) + tekst od x=26 |
| Łuk dnia | `drawPixel` co 2° | cx=113, cy=236, Rx=98, Ry=46 | — | y 190…236 |
| Horyzont | `drawHLine` | 15 | 236 | szerokość 196 |
| Pozycja Słońca | `drawDisc` r=5 + `drawCircle` r=8 | na łuku | — | tylko gdy `dayProgress() >= 0` |
| "wsch HH:MM" | `helvB08_tf` | 15 | 248 | |
| "zach HH:MM" | `helvB08_tf` | 211 - szerokość | 248 | |
| Księżyc | `drawMoonSymbol` | środek 22 | środek 265 | r=11 |
| Nazwa fazy | `helvB08_tf` | 40 | 269 | |
| Separator kolumn | `drawDitherBox` | 228 | 24 | 2 × 252 px, wzór 2 |
| Karty prognozy 0/1/2 | `drawRFrame` | 230 | 24 / 94 / 164 | 164 × 66, promień 5 |
| Etykieta dnia | `helvB10_tf` | 238 | kartaY+12 | `"%a %d"` |
| Ikona mini 50×50 | — | środek 276 | środek kartaY+40 | `drawWeatherSymbol(..., 50)` |
| Temp prognozy | `helvB14_tf` | 308 | kartaY+30 | `"%.0f\xB0"` `"C"` |
| Opad | `helvB08_tf` | 308 | kartaY+42 | `"%.1f mm"` |
| Pasek temp | `drawFrame`/`drawBox` | 308 | kartaY+50 | 78 × 7 |
| Karta "WEWNATRZ" | `drawRFrame` | 230 | 236 | 164 × 40 |
| Etykieta wnętrza | `helvB08_tf` | 238 | 247 | |
| Temp wnętrza | `helvB14_tf` | 240 | 269 | |
| Wilg. wnętrza | `helvB14_tf` | 384 - szerokość | 269 | |
| Linia stopki | `drawHLine` | 0 | 276 | pełna szerokość |
| "< widok" | `helvB08_tf` | 6 | 290 | |
| "akt. HH:MM" | `helvB08_tf` | 394 - szerokość | 290 | |

### 4.3 Kolejność rysowania (ma znaczenie — U8g2 maluje w kolejności wywołań)

`drawWeatherTopBar` → separator → `drawCurrentWeatherBlock` → `drawForecastBlock` → `drawAstronomyBlock` → `drawSensorBlock` → `drawWeatherFooter`.

---

## 5. Strategia walidacji (TDD — dostosowana do embedded)

Na tej maszynie **nie ma kompilatora hosta**, więc klasycznych testów jednostkowych nie będzie. Cykl RED→GREEN realizujemy trzema realnymi, wykonywalnymi bramkami:

1. **`static_assert` na geometrii** — napisane *przed* implementacją układu; zły prostokąt wywala build (`error: static assertion failed: ...`). To jest RED, który widać w kompilatorze.
2. **Selftest na sprzęcie** — `wxSelfTest()` w `setup()` wypisuje po serialu wynik testów czystej matematyki (`dayProgress`, dostępność kropki dziesiętnej w `logisoso`). Oczekiwana linia: `[WX-SELFTEST] mid=1 inv=1 clamp=1 dot=1 -> OK`. To jest GREEN.
3. **Checklista wizualna po flashu** — dokładne pozycje/teksty do potwierdzenia okiem (§6, zadanie T10).

Jednostką pracy jest jedno zadanie = jedna kompilacja + jeden commit. Nie łącz dwóch zadań w jednym commicie — przy regresji `git revert` musi być chirurgiczny.

---

## 6. Step-by-step tasks

> **Zasada dla każdego zadania:** edytuj **tylko** `src/main.cpp`. Nie ruszaj `display(...)`, nie usuwaj żadnej funkcji, nie zmieniaj `loop()`, `setup()` (poza jawnym wywołaniem `wxSelfTest()`), ani widoków 0/1/3. Numery linii przesuwają się po każdej edycji — szukaj po nazwie funkcji, nie po numerze.

---

### T0 — Baseline: zbuduj i zapisz punkt odniesienia

```bash
cd "C:/Users/Marcin/Documents/PlatformIO/Projects/ESP32_S3_RLCD_4_2_dashboard"
git status --porcelain          # oczekiwane: brak outputu (drzewo czyste)
"C:\Users\Marcin\.platformio\penv\Scripts\python.exe" -m platformio run
```

Oczekiwany koniec outputu:

```
RAM:   [==        ]  ...% (used NNNNN bytes from 327680 bytes)
Flash: [==        ]  ...% (used NNNNNN bytes from 8388608 bytes)
========== [SUCCESS] Took N.NN seconds ==========
```

Zapisz oba numery (`NNNNN` RAM, `NNNNNN` Flash) — będą potrzebne w T10 do porównania.

Commit: brak (nic nie zmieniono).

---

### T1 — RED: selftest + stałe układu (build ma się WYWALIĆ)

Wklej ten blok **przed** komentarzem `// DRAW: WEATHER BOARD (VIEW 2)` w `src/main.cpp` (czyli nad funkcją `drawWeatherTopBar`), po ostatniej funkcji sekcji DRAW:

```cpp
// -----------------------------------------------------------------------------
// DRAW: WEATHER BOARD — GEOMETRIA I POMOCNIKI WIZUALNE
// -----------------------------------------------------------------------------
// Układ 400x300 (patrz AGENTS.md / plan): wstęga 0..21, bohater 24..186,
// łuk dnia 190..252, szyna kart 24..230 + karta wnętrza 236..276, stopka 280..299.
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
static_assert(WX_HERO_Y0 + WX_HERO_H <= 186, "bohater za wysoko");
static_assert(WX_INDOOR_Y + WX_INDOOR_H <= WX_FOOT_Y - 4, "wnętrze nachodzi na stopkę");
static_assert(WX_FOOT_Y + 20 <= DISPLAY_H, "stopka poza ekranem");

// Rastrowanie 1-bitowej grafiki: symulacja szarości bez szarości.
// pattern 1 = 6 % (rzadkie kropki), 2 = 50 % (szachownica), 3 = 75 % (siatka).
static void drawDitherBox(int x, int y, int w, int h, uint8_t pattern) {
  if (w <= 0 || h <= 0) return;
  display.setDrawColor(1);
  for (int j = 0; j < h; j++) {
    for (int i = 0; i < w; i++) {
      bool on = false;
      if (pattern == 1)      on = ((i & 3) == 0) && ((j & 3) == 0);
      else if (pattern == 2) on = ((i + j) & 1) == 0;
      else if (pattern == 3) on = ((i & 1) == 0) || ((j & 1) == 0);
      if (on) display.drawPixel(x + i, y + j);
    }
  }
}

// Największy font temperatury, który zmieści liczbę + znacznik stopni w maxWidth.
// Ustawia font w display i zwraca zmierzoną szerokość tekstu w outWidth.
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

// Strzałka wiatru: deg = kierunek, Z KTÓREGO wieje (tak podaje OWM),
// więc grot rysujemy w stronę deg+180. (cx,cy) środek, r długość ramienia.
static void drawWindArrow(int cx, int cy, int r, uint16_t deg) {
  const float a = (deg + 180.0f) * DEG_TO_RAD;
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
  display.setFont(u8g2_font_log2font_placeholder);   // ← CELOWO ZŁE, patrz krok niżej
  const int dotW = display.getStrWidth("dot");
  Serial.printf("[WX-SELFTEST] mid=%d inv=%d clamp=%d dot=%d -> %s\n",
                okMid, okInv, okClamp, dotW,
                (okMid && okInv && okClamp && dotW) ? "OK" : "FAIL");
}
```

**Celowo zepsuta linia:** `u8g2_font_log2font_placeholder` nie istnieje. To jest RED — build musi się wywalić.

```bash
"C:\Users\Marcin\.platformio\penv\Scripts\python.exe" -m platformio run
```

Oczekiwany output (fragment):

```
src/main.cpp:NNN:11: error: 'u8g2_font_log2font_placeholder' was not declared in this scope
```

Commit: brak (build czerwony — nie commitujemy).

---

### T2 — GREEN: napraw selftest, build zielony

Podmień w `wxSelfTest()` dwie wadliwe linie:

```cpp
  display.setFont(u8g2_font_log2font_placeholder);   // ← CELOWO ZŁE, patrz krok niżej
  const int dotW = display.getStrWidth("dot");
```

na:

```cpp
  display.setFont(u8g2_font_logisoso46_tn);
  const int wDot = display.getStrWidth("21.4");
  const int wInt = display.getStrWidth("214");
  const bool okDot = (wDot > wInt);   // kropka dziesiętna istnieje w foncie
```

oraz w `Serial.printf` argument `dotW` → `okDot` (pełna, poprawna postać funkcji po T2 — podmień całość dla pewności):

```cpp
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
```

Dodaj wywołanie na końcu `setup()` (po `currentView = 3;` / po bloku `else`, ale **przed** zamykającym `}` funkcji `setup()`):

```cpp
  wxSelfTest();   // test geometrii i fontów — usuń dopiero, gdy przestanie być potrzebny
```

```bash
"C:\Users\Marcin\.platformio\penv\Scripts\python.exe" -m platformio run
```

Oczekiwane: `========== [SUCCESS] Took N.NN seconds ==========`

Commit:

```bash
git add -A && git commit -m "weather board: layout constants, dither/arrow helpers, boot self-test"
```

---

### T3 — Weryfikacja selftestu na sprzęcie

```bash
"C:\Users\Marcin\.platformio\penv\Scripts\python.exe" -m platformio run -t upload
"C:\Users\Marcin\.platformio\penv\Scripts\python.exe" -m platformio device monitor -b 115200
```

Jeśli upload zgłosi `Failed to connect ... No serial data received`: przytrzymaj **BOOT**, stuknij **RST**, puść **BOOT** i powtórz upload (urządzenie śpi w widoku 0/2 i usypia USB-CDC).

Oczekiwany output serial (po resecie):

```
=== ESP32-S3 RLCD dashboard boot ===
[Cfg] ssid='...' city='...' ...
[WX-SELFTEST] mid=1 inv=1 clamp=1 dot=1 -> OK
```

- `dot=0` → font `logisoso46_tn` **nie ma kropki dziesiętnej**. Wtedy w T5 zamiast `"%.1f"` rysuj: część całkowitą przez `logisoso46_tn`, a `.N` przez `helvB10_tf` 6 px dalej i o 12 px wyżej (kod zapasowy w T5).
- `-> FAIL` → nie idź dalej; popraw `dayProgress` / fonty.

Zamknij monitor (`Ctrl+]` lub `q`) przed kolejnym uploadem — inaczej port jest zajęty (`PermissionError`).

Commit: brak.

---

### T4 — Czarna wstęga nagłówka (`drawWeatherTopBar`)

Podmień całe ciało funkcji `drawWeatherTopBar` na:

```cpp
static void drawWeatherTopBar(const struct tm& t) {
  char dateStr[32], timeStr[10];
  strftime(dateStr, sizeof(dateStr), "%a %d.%m.%Y", &t);
  strftime(timeStr, sizeof(timeStr), "%H:%M", &t);

  // Wstęga: pełna czerń na górze ekranu, tekst inwersją (kolor 0).
  display.setDrawColor(1);
  display.drawBox(0, 0, DISPLAY_W, WX_BAND_H);
  display.setDrawColor(0);

  display.setFont(u8g2_font_helvB10_tf);
  display.setCursor(WX_MARGIN, 15);
  display.print(g_cfg.display_city);

  display.setFont(u8g2_font_helvB08_tf);
  const int dateW = display.getStrWidth(dateStr);
  display.setCursor((DISPLAY_W - dateW) / 2, 15);
  display.print(dateStr);

  display.setFont(u8g2_font_helvB12_tf);
  const int timeW = display.getStrWidth(timeStr);
  display.setCursor(DISPLAY_W - timeW - WX_MARGIN, 16);
  display.print(timeStr);

  display.setDrawColor(1);
  display.drawHLine(0, WX_BAND_H, DISPLAY_W);
}
```

Uwaga: `display.print()` z kolorem 0 pisze "białe" piksele na czarnym tle — to jedyny sposób inwersji przy fontach `_tf` (tło przezroczyste).

```bash
"C:\Users\Marcin\.platformio\penv\Scripts\python.exe" -m platformio run
```

Oczekiwane: `[SUCCESS]`. Commit:

```bash
git add -A && git commit -m "weather board: inverted header band"
```

---

### T5 — Bohater: ikona + wielka temperatura (`drawCurrentWeatherBlock`)

Podmień całe ciało `drawCurrentWeatherBlock()` (dziś ~linia 449–486, kończy się przed komentarzem `// Prawa połowa: prognoza 3-dniowa`) na:

```cpp
// Lewa kolumna (0..225, y 24..185): ikona 100x100 + największa liczba na ekranie.
static void drawCurrentWeatherBlock() {
  const int top = WX_HERO_Y0;   // 24

  display.setDrawColor(1);
  display.setFont(u8g2_font_helvB08_tf);
  display.setCursor(WX_MARGIN, top + 16);     // baseline 40
  display.print("TERAZ");

  // Ikona pełna 100x100: r > 30 wybiera bitmapę 100x100 (r nie skaluje!).
  drawWeatherSymbol(display, 58, top + 70, weather.icon, 100);   // środek (58, 94)

  char tempStr[12];
  snprintf(tempStr, sizeof(tempStr), "%.1f", weather.temp);

  const int tx = 116;
  int tw = 0;
  setTempFont(tempStr, WX_HERO_W - tx - 8, tw);        // max 102 px
  display.setDrawColor(1);
  display.setCursor(tx, top + 76);                     // baseline 100
  display.print(tempStr);

  // Znacznik stopni + "C" obok liczby (logisoso nie ma glyphu stopnia).
  display.drawCircle(tx + tw + 9, top + 48, 4);        // środek (tx+tw+9, 72)
  display.setFont(u8g2_font_helvB14_tf);
  display.setCursor(tx + tw + 15, top + 62);           // baseline 86
  display.print("C");

  // Odczuwalna (pod liczbą).
  display.setFont(u8g2_font_helvB08_tf);
  char feels[24];
  snprintf(feels, sizeof(feels), "odcz. %.1f\xB0""C", weather.feelsLike);
  display.setCursor(tx, top + 94);                     // baseline 118
  display.print(feels);

  // Opis pogody — OWM zwraca małe litery, pierwsza litera wielka.
  char desc[34];
  snprintf(desc, sizeof(desc), "%s", weather.description.c_str());
  if (desc[0] >= 'a' && desc[0] <= 'z') desc[0] = (char)(desc[0] - 32);
  display.setFont(u8g2_font_helvB12_tf);
  if (display.getStrWidth(desc) > WX_HERO_W - 2 * WX_MARGIN) {
    desc[22] = '\0';                                   // twarde przycięcie, bez wielokropka
  }
  display.setCursor(WX_MARGIN, top + 140);             // baseline 164
  display.print(desc);

  // Pasek metryk: strzałka wiatru + wiatr, wilgotność, ciśnienie.
  drawWindArrow(12, top + 152, 9, weather.windDeg);    // środek (12, 176)
  char metrics[40];
  snprintf(metrics, sizeof(metrics), "%.1f m/s %s . %u%% . %u hPa",
           weather.wind, windDirLabel(weather.windDeg),
           (unsigned)weather.humidity, (unsigned)weather.pressure);
  display.setFont(u8g2_font_helvB08_tf);
  display.setCursor(26, top + 156);                    // baseline 180
  display.print(metrics);
}
```

Jeśli w T3 wyszło `dot=0`, podmień blok temperatury na wariant zapasowy:

```cpp
  const int tx = 116;
  char whole[8], frac[8];
  snprintf(whole, sizeof(whole), "%d", (int)weather.temp);
  snprintf(frac, sizeof(frac), ".%d", abs((int)lroundf((weather.temp - (int)weather.temp) * 10.0f)));
  display.setFont(u8g2_font_logisoso46_tn);
  display.setCursor(tx, top + 76);
  display.print(whole);
  const int tw = display.getStrWidth(whole);
  display.setFont(u8g2_font_helvB10_tf);
  display.setCursor(tx + tw + 2, top + 62);
  display.print(frac);
  display.drawCircle(tx + tw + 8, top + 48, 4);
  display.setFont(u8g2_font_helvB14_tf);
  display.setCursor(tx + tw + 14, top + 62);
  display.print("C");
```

```bash
"C:\Users\Marcin\.platformio\penv\Scripts\python.exe" -m platformio run
```

Oczekiwane: `[SUCCESS]`. Commit:

```bash
git add -A && git commit -m "weather board: hero block with oversized temperature"
```

---

### T6 — Karty prognozy na szynie (`drawForecastBlock`)

Podmień całe ciało `drawForecastBlock()` na:

```cpp
// Prawa szyna: 3 karty dni (x 230..393, po 66 px wysokości) z paskiem temperatury.
static void drawForecastBlock() {
  // Wspólny zakres dla pasków: 0 = najzimniejszy dzień, pełna szerokość = najcieplejszy.
  float tMin = 999.0f, tMax = -999.0f;
  for (uint8_t i = 0; i < FORECAST_COUNT; i++) {
    if (!forecasts[i].timestamp) continue;
    if (forecasts[i].temp < tMin) tMin = forecasts[i].temp;
    if (forecasts[i].temp > tMax) tMax = forecasts[i].temp;
  }
  if (tMax - tMin < 4.0f) tMax = tMin + 4.0f;   // nie rozciągaj paska przy 1-2 stopniach różnicy

  for (uint8_t i = 0; i < FORECAST_COUNT; i++) {
    const int cx = WX_RAIL_X;
    const int cy = WX_CARD_Y0 + i * (WX_CARD_H + WX_CARD_GAP);

    display.setDrawColor(1);
    display.drawRFrame(cx, cy, WX_RAIL_W, WX_CARD_H, 5);
    drawDitherBox(cx + 1, cy + 1, WX_RAIL_W - 2, 12, 1);   // rastrowy pasek pod etykietą dnia

    if (!forecasts[i].timestamp) continue;                  // pusta karta: tylko ramka

    struct tm fl;
    localtime_r(&forecasts[i].timestamp, &fl);
    char label[10];
    strftime(label, sizeof(label), "%a %d", &fl);

    display.setFont(u8g2_font_helvB10_tf);
    display.setCursor(cx + 8, cy + 12);
    display.print(label);

    drawWeatherSymbol(display, cx + 46, cy + 40, forecasts[i].icon, 50);   // mini 50x50

    display.setFont(u8g2_font_helvB14_tf);
    char ft[10];
    snprintf(ft, sizeof(ft), "%.0f\xB0""C", forecasts[i].temp);
    display.setCursor(cx + 78, cy + 30);
    display.print(ft);

    display.setFont(u8g2_font_helvB08_tf);
    char fr[12];
    snprintf(fr, sizeof(fr), "%.1f mm", forecasts[i].rain);
    display.setCursor(cx + 78, cy + 42);
    display.print(fr);

    // Pasek temperatury: ramka 78x7 + wypełnienie proporcjonalne do tMin..tMax.
    const int barX = cx + 78, barY = cy + 50, barW = 78, barH = 7;
    display.drawFrame(barX, barY, barW, barH);
    float r = (forecasts[i].temp - tMin) / (tMax - tMin);
    if (r < 0.0f) r = 0.0f;
    if (r > 1.0f) r = 1.0f;
    const int fill = (int)(r * (barW - 2));
    if (fill > 0) display.drawBox(barX + 1, barY + 1, fill, barH - 2);
  }
}
```

```bash
"C:\Users\Marcin\.platformio\penv\Scripts\python.exe" -m platformio run
```

Oczekiwane: `[SUCCESS]`. Commit:

```bash
git add -A && git commit -m "weather board: forecast cards with temperature bars"
```

---

### T7 — Łuk dnia + Księżyc (`drawAstronomyBlock`)

Podmień całe ciało `drawAstronomyBlock()` na:

```cpp
// Łuk dnia (190..236) z pozycją Słońca "teraz" + wiersz Księżyca (254..276).
static void drawAstronomyBlock() {
  const int cx = 113, cy = 236, Rx = 98, Ry = 46;
  const time_t now = time(nullptr);

  display.setDrawColor(1);
  // Łuk jako linia kropkowana (co 2 stopnie) — lżejszy wizualnie niż ciągła krzywa.
  for (int a = 0; a <= 180; a += 2) {
    const float rad = a * DEG_TO_RAD;
    const int x = cx - (int)lroundf(cosf(rad) * Rx);   // a=0 -> lewa strona (wschód)
    const int y = cy - (int)lroundf(sinf(rad) * Ry);
    display.drawPixel(x, y);
  }
  display.drawHLine(cx - Rx, cy, 2 * Rx);              // horyzont

  const float p = dayProgress(weather.sunrise, weather.sunset, now);
  if (p >= 0.0f) {
    const float rad = p * PI;
    const int sx = cx - (int)lroundf(cosf(rad) * Rx);
    const int sy = cy - (int)lroundf(sinf(rad) * Ry);
    display.drawDisc(sx, sy, 5);
    display.drawCircle(sx, sy, 8);                     // aureola
  }

  display.setFont(u8g2_font_helvB08_tf);
  char s[24];
  snprintf(s, sizeof(s), "wsch %s", formatTime(weather.sunrise).c_str());
  display.setCursor(cx - Rx, cy + 12);                 // (15, 248)
  display.print(s);

  snprintf(s, sizeof(s), "zach %s", formatTime(weather.sunset).c_str());
  const int sw = display.getStrWidth(s);
  display.setCursor(cx + Rx - sw, cy + 12);            // prawa krawędź łuku
  display.print(s);

  // Księżyc pod łukiem (lewy dolny róg).
  if (now >= MIN_VALID_TIME) {
    drawMoonSymbol(display, 22, 265, 11, now);
    display.setFont(u8g2_font_helvB08_tf);
    display.setCursor(40, 269);
    display.print(moonPhaseName(now));
  }
}
```

```bash
"C:\Users\Marcin\.platformio\penv\Scripts\python.exe" -m platformio run
```

Oczekiwane: `[SUCCESS]`. Commit:

```bash
git add -A && git commit -m "weather board: sun arc timeline with moon row"
```

---

### T8 — Karta wnętrza (`drawSensorBlock`)

Podmień całe ciało `drawSensorBlock()` na:

```cpp
// Prawa strona, pas 236..276: karta z odczytem SHTC3.
static void drawSensorBlock() {
  display.setDrawColor(1);
  display.drawRFrame(WX_RAIL_X, WX_INDOOR_Y, WX_RAIL_W, WX_INDOOR_H, 5);
  drawDitherBox(WX_RAIL_X + 1, WX_INDOOR_Y + 1, WX_RAIL_W - 2, 11, 1);

  display.setFont(u8g2_font_helvB08_tf);
  display.setCursor(WX_RAIL_X + 8, WX_INDOOR_Y + 11);  // (238, 247)
  display.print("WEWNATRZ");

  if (!hasSensor) return;

  sensors_event_t hum, tmp;
  shtc3.getEvent(&hum, &tmp);

  char s1[20], s2[16];
  snprintf(s1, sizeof(s1), "%.1f\xB0""C", tmp.temperature);
  snprintf(s2, sizeof(s2), "%.0f%%", hum.relative_humidity);

  display.setFont(u8g2_font_helvB14_tf);
  display.setCursor(WX_RAIL_X + 10, WX_INDOOR_Y + 33);  // (240, 269)
  display.print(s1);

  const int w2 = display.getStrWidth(s2);
  display.setCursor(WX_RAIL_X + WX_RAIL_W - w2 - 10, WX_INDOOR_Y + 33);
  display.print(s2);
}
```

Kolejność argumentów `shtc3.getEvent(&hum, &tmp)` (wilgotność, temperatura) jest **identyczna z obecnym kodem** — nie zamieniaj.

```bash
"C:\Users\Marcin\.platformio\penv\Scripts\python.exe" -m platformio run
```

Oczekiwane: `[SUCCESS]`. Commit:

```bash
git add -A && git commit -m "weather board: indoor sensor card"
```

---

### T9 — Stopka (`drawWeatherFooter`)

Podmień całe ciało `drawWeatherFooter()` na:

```cpp
// Stopka: podpowiedź przycisku + czas ostatniej aktualizacji pogody.
static void drawWeatherFooter() {
  char updStr[30];
  const time_t lastUpd = lastWeatherMillis
      ? (time(nullptr) - (millis() - lastWeatherMillis) / 1000)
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
```

```bash
"C:\Users\Marcin\.platformio\penv\Scripts\python.exe" -m platformio run
```

Oczekiwane: `[SUCCESS]`. Commit:

```bash
git add -A && git commit -m "weather board: footer with update time"
```

---

### T10 — Kompozycja planszy (`drawWeatherBoard`)

Podmień całe ciało `drawWeatherBoard(struct tm timeinfo)` na:

```cpp
void drawWeatherBoard(struct tm timeinfo) {
  drawWeatherTopBar(timeinfo);

  if (!weather.valid) {
    // Stan bez danych: nie rysujemy pustych ramek, tylko komunikat + stopka.
    display.setFont(u8g2_font_helvB14_tf);
    drawCenteredText(150, "Brak danych pogody");
    display.setFont(u8g2_font_helvB08_tf);
    drawCenteredText(172, "polacz Wi-Fi i ustaw klucz OWM");
    drawWeatherFooter();
    return;
  }

  // Rastrowy separator lewej kolumny i prawej szyny (y 24..276).
  drawDitherBox(228, WX_CARD_Y0, 2, WX_FOOT_Y - 4 - WX_CARD_Y0, 2);

  drawCurrentWeatherBlock();   // lewa góra: bohater
  drawForecastBlock();         // prawa szyna: 3 karty dni
  drawAstronomyBlock();        // lewa dół: łuk dnia + Księżyc
  drawSensorBlock();           // prawa dół: karta wnętrza
  drawWeatherFooter();         // stopka
}
```

`drawCenteredText()` wymaga ustawionego fontu **przed** wywołaniem (używa `getStrWidth`) — w kodzie wyżej font jest ustawiany jawnie. Nie usuwaj tych `setFont`.

```bash
"C:\Users\Marcin\.platformio\penv\Scripts\python.exe" -m platformio run
```

Oczekiwane: `[SUCCESS]`. Commit:

```bash
git add -A && git commit -m "weather board: compose new 400x300 poster layout"
```

---

### T11 — Flash, checklista wizualna, porównanie rozmiarów

```bash
"C:\Users\Marcin\.platformio\penv\Scripts\python.exe" -m platformio run -t upload
```

(przy `Failed to connect`: BOOT + RST, patrz T3.)

Przełącz na widok 2 przyciskiem (cykl 0 → 2) i sprawdź **dokładnie** te punkty:

1. Wstęga 0..21 jest **czarna**, tekst biały: miasto po lewej, data po środku, godzina po prawej, nic nie wystaje poza wstęgę.
2. `TERAZ` widoczne nad ikoną, przy x≈6.
3. Ikona pogody to **pełne 100×100** (nie mini 50×50), lewy górny róg ≈ (8, 44).
4. Temperatura jest największym elementem ekranu; kropka dziesiętna **widoczna**; znacznik stopni to małe kółko na prawo od liczby; `C` obok kółka.
5. Opis pogody zaczyna się wielką literą, mieści się w jednej linii do x≈394 i nie wchodzi na szynę kart.
6. Pod opisem: strzałka wiatru + `X.X m/s KIER . NN% . NNNN hPa` — wszystko w jednej linii, bez nachodzenia na siebie.
7. Łuk dnia: kropkowana krzywa od (15,236) do (211,236), pozioma linia horyzontu, dysk Słońca z aureolą **między** końcami łuku (w dzień), brak Słońca przy `dayProgress() < 0`.
8. `wsch HH:MM` i `zach HH:MM` pod łukiem, wyrównane do jego końców.
9. Trzy karty dni po prawej: ramka z zaokrąglonymi narożnikami, rastrowy pasek pod etykietą, ikona mini, temperatura, opad, pasek temperatury — **żaden element nie wychodzi poza ramkę**.
10. Karta `WEWNATRZ` pod kartami dni, temperatura po lewej, wilgotność wyrównana do prawej krawędzi.
11. Stopka: `< widok` po lewej, `akt. HH:MM` po prawej, linia nad stopką.
12. Po 60 s ekran odświeża się bez artefaktów (brak "duchów" po starym układzie — framebuffer jest czyszczony w `handleWeatherView`).

Sprawdź też, że serial po resecie nadal pokazuje `-> OK` i nie ma `Guru Meditation`.

Porównanie zużycia (powinno wzrosnąć tylko Flash — dodane fonty):

```bash
"C:\Users\Marcin\.platformio\penv\Scripts\python.exe" -m platformio run | tail -5
```

Oczekiwane: `RAM: ... used ~NNNNN bytes` — **praktycznie bez zmian** (nowe stałe i pętle nie alokują pamięci), `Flash` wyższy o ~10–20 kB (`logisoso38/46`).

---

### T12 — Dokumentacja i push

Dopisz w `AGENTS.md`, w §4 (tabela widoków) pod tabelą, krótki akapit:

```markdown
Widok 2 (plansza pogody) ma układ "poster": czarna wstęga nagłówka (0..21),
lewa kolumna = bohater (ikona 100×100 @ (58,94), temperatura `logisoso46_tn`,
opis, pasek metryk) + łuk dnia (cx=113, cy=236, Rx=98, Ry=46) + wiersz Księżyca,
prawa szyna (x 230, szer. 164) = 3 karty dni (h 66, odstęp 4) + karta wnętrza,
stopka od y=280. Geometria jest pilnowana przez `static_assert` w `src/main.cpp`
— zmiana stałych `WX_*` bez aktualizacji assertów wywala build.
```

```bash
git add -A && git commit -m "AGENTS.md: document weather board poster layout"
git push
```

Push działa bez interakcji (Git Credential Manager ma zapisane dane). Oczekiwane: `main -> main` i `branch 'main' set up to track 'origin/main'` lub `Everything up-to-date` przy powtórzeniu.

---

## 7. Tests / validation — podsumowanie bramek

| Bramka | Komenda | Warunek zaliczenia |
|---|---|---|
| Kompilacja | `python.exe -m platformio run` | `[SUCCESS]`, brak `error:` |
| Geometria | ta sama komenda | wszystkie `static_assert` przechodzą (T1) |
| Matematyka + font | serial 115200 po resecie | `[WX-SELFTEST] mid=1 inv=1 clamp=1 dot=1 -> OK` |
| Brak paniki | serial, 30 s | brak `Guru Meditation` / `Rebooting` |
| Wizualne | oko, widok 2 | 12 punktów z T11 |
| Budżet pamięci | `-m platformio run` | RAM bez istotnych zmian, Flash < +25 kB |

Nie twierdź, że zadanie jest gotowe, jeśli nie masz outputu `[SUCCESS]` i nie widziałeś ekranu (zdjęcie lub bezpośrednio).

---

## 8. Risks, tradeoffs, open questions

### Ryzyka

1. **Brak szarości na ST7305.** Rastrowanie 1/16 i szachownica mogą na RLCD wyglądać jak brud, a nie jak cień. Jeśli po flashu pasek rastrowy pod etykietami kart jest "ziarnisty", zmniejsz go do `pattern 1` na 6 px wysokości albo usuń (`drawDitherBox` w T6/T8). Decyzja jest wizualna, nie kodowa — jedna linia.
2. **Kropka dziesiętna w `logisoso*_tn`.** Rozwiązane bramką `dot=1` w selftestcie; wariant zapasowy w T5.
3. **Szerokość opisu pogody.** OWM potrafi zwrócić "zachmurzenie umiarkowane" (23 znaki). Przy `helvB12` to ~140 px, mieści się; przy dłuższych opisach kod twardo przycina do 22 znaków — brzydkie, ale przewidywalne. Alternatywa: `helvB10` (więcej miejsca) — do decyzji po zdjęciu.
4. **Czarna wstęga 400×22 = 8800 px pełnej czerni.** Na RLCD bez podświetlenia to nie kosztuje energii (brak Backlight), ale zwiększa czas `sendBuffer` o kilka ms — bez znaczenia przy odświeżaniu co 60 s.
5. **Odstępy w karcie prognozy.** Mini-ikona 50×50 w karcie 66 px wysokości zostawia tylko 8 px zapasu; jeśli bitmapy mają wewnętrzny margines, ikona będzie optycznie mała. Poprawka jednolinijkowa: `drawWeatherSymbol(display, cx + 46, cy + 38, ...)`.
6. **Regresja przy podmianie ciał funkcji.** `patch` z nieaktualnym fragmentem nie zadziała — po każdej edycji czytaj plik ponownie (`read_file`) przed następnym `patch`. Nie rób `write_file` całego `main.cpp` (raz już skończyło się to podmianą konstruktora wyświetlacza).

### Kompromisy

- Nie dodajemy animacji ani przewijania — widok śpi 60 s, każda klatka to pełny refresh panelu.
- Zostajemy przy jednej planszy; brak przełączania wariantów układu (YAGNI).
- Etykiety pozostają polskie w ASCII (spójność z obecną planszą), mimo że ekran konfiguracji jest po angielsku.

### Pytania otwarte (do decyzji użytkownika, nie blokują implementacji)

1. Czy w wstędze nagłówka pokazywać też poziom baterii (ikona jak w `drawBatteryInfo`)? Dziś bateria jest tylko na dashboardzie.
2. Czy prognoza ma pokazywać min/max doby (wymaga zmian w `fetchForecast` — poza zakresem tego planu) zamiast pojedynczego slotu 13:00?
3. Czy `TERAZ` / `WEWNATRZ` mają zostać po polsku, czy ujednolicić całe urządzenie na angielski (AGENTS.md §6 mówi o angielskim dla ekranu konfiguracji)?

---

## 9. Rollback

Każde zadanie to osobny commit, więc:

```bash
git revert <sha>          # cofnięcie pojedynczego kroku
git reset --hard 68d7efb  # powrót do stanu sprzed całego redesignu
```

Stan wyjściowy: commit `68d7efb` ("main.cpp: reorganise into sections, extract shared helpers").
