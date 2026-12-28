# AGENTS.md — ESP32-S3 RLCD 4.2 Dashboard

Project guide for AI agents. Read this before touching any file.
All instructions below are verified against the current firmware.

---

## 1. What this project is

Firmware for a **Waveshare ESP32-S3-RLCD 4.2"** reflective-LCD dashboard (400×300)
that shows a clock, two calendars, indoor temperature/humidity (SHTC3) and a weather
board from OpenWeatherMap. It runs on a Li-ion cell, light-sleeps between redraws,
and exposes a **phone-based configuration page** over its own Wi-Fi access point.

| Item | Value |
|---|---|
| MCU | ESP32-S3, 8 MB flash, no PSRAM |
| Framework | Arduino (PlatformIO `espressif32`) |
| Board id | `esp32-s3-devkitc-1` |
| Display | U8g2, `U8G2_ST7305_300X400_F_4W_HW_SPI`, rotation `U8G2_R1` |
| Sensor | Adafruit SHTC3 over I²C |
| Serial | 115200 baud (native USB-CDC) |

---

## 2. Repository layout

```
platformio.ini            board, framework, lib_deps, lib_extra_dirs
include/board_config.h      pins, display size, battery calibration, `extern display`
include/app_types.h         `enum class View`, Weather/Forecast, domain constants
include/config.h            AppConfig + loadConfig()/saveConfig()  (NVS / Preferences)
include/owm_ca_cert.h       Sectigo CA cert for api.openweathermap.org (valid to 2036)
src/main.cpp                setup(), loop(), state machine only (~170 lines)
src/ui_views.cpp/.h         the four views + WX_* geometry static_asserts
src/ui_primitives.*         ­7-segment digits, centred text, wind arrow, headers
src/hw_peripherals.*        button debounce, battery gauge, SHTC3, light sleep
src/net_weather.*           OWM client (HTTPClient) + Wi-Fi/NTP sync
src/config_portal.*         SoftAP + WebServer + PROGMEM HTML form
src/domain_math.*           pure logic (calendar/moon/wind/forecast slot), host-testable
src/weather_icons.h         paletted PROGMEM bitmap decoder + drawWeatherSymbol()
src/weathericons.h          PROGMEM icon data (100×100 and 50×50), ~430 KB of flash
src/moonphases.h            moon-phase font/bitmaps + drawMoonSymbol()
test/test_domain/           Unity tests for domain_math (`pio test -e native`)
```

Git: the project **is** a git repository (`main`), pushed to
`https://github.com/martini40ko2/ESP32_S3_RLCD_4_2_dashboard.git`.
The GitHub repo uses **SHA-256 object format** — create any fresh clone/working copy with
`git init --object-format=sha256`, otherwise fetch/push fails with
`fatal: mismatched algorithms: client sha1; server sha256`. `.pio/` is gitignored.

Commit before large edits instead of making `.bak` copies:

```bash
git add src/main.cpp src/ui_views.cpp include/app_types.h    # stage explicit paths only!
git commit -m "…" && git push                                # auth via Git Credential Manager
```

Do **not** use `git add -A`: `platformio.ini` carries local `monitor_port` and `.hermes/`
holds uncommitted working notes.

Commits are **signed with SSH** (`gpg.format=ssh`, key `~/.ssh/id_ed25519`,
`commit.gpgsign=true`). Local verification needs
`gpg.ssh.allowedSignersFile=~/.ssh/allowed_signers`; without it `git log --show-signature`
reports "No signature". In this SHA-256 repo the signature header is `gpgsig-sha256`,
not `gpgsig` — check it with `git cat-file commit HEAD | head -6`.

---

## 3. Build, flash, debug

`pio` is **not** on PATH. Use the PlatformIO venv interpreter directly
(quote the native path; MSYS mangles unquoted backslashes):

```bash
"C:\Users\Marcin\.platformio\penv\Scripts\python.exe" -m platformio run            # build
"C:\Users\Marcin\.platformio\penv\Scripts\python.exe" -m platformio run -t upload  # flash (auto-detects COM port)
"C:\Users\Marcin\.platformio\penv\Scripts\python.exe" -m platformio run -t erase   # wipe flash+NVS (first-boot tests)
```

Upload pitfalls:

- If the sketch light-sleeps (views 0 and 2), native USB-CDC is suspended and esptool
  can report `Failed to connect … No serial data received`. Fix: hold **BOOT**, tap
  **RST**, release **BOOT**, upload again — or first switch the device to view 1 or 3
  (neither sleeps).
- `PermissionError` / "port busy" means a Serial Monitor still holds the port. Close it.
- A sketch stuck in a boot loop usually flashes fine; do not blame the sketch for
  upload errors.
- `Python version mismatch` → recreate `C:\Users\Marcin\.platformio\penv` from
  `C:\Python314\python.exe`, then `pip install platformio` inside it.

Serial / crash debugging:

```bash
xtensa-esp32s3-elf-addr2line -pfiaC -e .pio/build/esp32_s3/firmware.elf <PC> <backtrace…>
```

`LoadProhibited` + `EXCVADDR: 0x0` = null-pointer dereference in the top frame.

---

## 4. Runtime architecture (views)

`currentView` is a plain global; `loop()` is a state machine. Button is `KEY_PIN` (GPIO 18,
`INPUT_PULLUP`, active LOW, debounce `delay(50)` + re-check, always wait for release).

| View | Name | Sleep | Button → |
|---|---|---|---|
| 0 | Dashboard (battery, 7-seg clock, calendars, sensor) | light sleep until next full second; GPIO wake on KEY | 2 |
| 2 | Weather board (current + 3-day forecast, sun/moon, sensor) | light sleep 60 s; GPIO wake on KEY | 1 |
| 1 | Service mode (USB stays alive) | **none** | 3 |
| 3 | Config mode (SoftAP + HTTP config page) | **none** | 0 |

Cycle: `0 → 2 → 1 → 3 → 0`.
At boot, if `wifi_ssid` is empty, `setup()` sets `currentView = 3`, so an unconfigured
device starts straight in Config mode (no button juggling).

View 2 is laid out as a poster, and its geometry is pinned by `WX_*` constants plus
`static_assert`s in `src/ui_views.cpp` (a wrong rectangle fails the build, not the panel):
inverted header band `0..21`; left column = hero (icon 100×100 centred at `(58,94)`,
temperature in `logisoso46_tn` auto-fitted to 46/38/30 px, description, metrics strip);
sun arc `cx=113, cy=236, Rx=98, Ry=46` with the moon row below it; right rail
`x=230, w=164` holding three forecast cards (`h=66`, gap 4) plus the indoor card at
`y=236`; footer from `y=280`. Card headings (the three forecast cards and the indoor
card) are black bands with inverted text — `drawBox()` + `setDrawColor(0)` — because the
ST7305 is 1-bit. Pure geometry/calendar/moon math lives in `src/domain_math.cpp` and is
covered by host tests (`pio test -e native`, needs a host gcc/g++). `fontDotSelfTest()`
(called at the end of `setup()`) prints `[FONT-SELFTEST] dot=1 -> OK` when the `logisoso`
decimal point exists — that check needs the real panel font, so it stays on-device.

Time-dependent drawing must use a **non-blocking** read:

```cpp
time_t nowTs = time(nullptr);
if (nowTs < MIN_VALID_TIME) tmNow = {0,0,0,1,0,69,4,0,0};   // not synced yet
else localtime_r(&nowTs, &tmNow);
```

Never call `getLocalTime(&tm)` (default 5000 ms timeout) inside `loop()` — it stalls the
whole UI/HTTP whenever the clock has no NTP sync.

---

## 5. Configuration storage (NVS, `Preferences`)

Namespace: **`appcfg`** — one key per field. `loadConfig()` copies `DEFAULT_CONFIG`
first, then overlays NVS; `saveConfig()` writes and `end()`s. Both open read-write
(`begin(ns, false)`) so the namespace is created silently on first boot.

| Key | Field | Default |
|---|---|---|
| `wifi_ssid` | Wi-Fi STA SSID | `""` (empty ⇒ Config mode at boot) |
| `wifi_pass` | Wi-Fi STA password | `""` |
| `ntp` | NTP server | `pool.ntp.org` |
| `owm_key` | OpenWeatherMap API key | `""` |
| `owm_city` | OWM city id | `7530951` |
| `city` | name shown on the boards | `Ruda Slaska` |
| `lang` | OWM language (`en`,`pl`,`de`,…) | `en` |
| `ap_ssid` | SoftAP name | `ESP32-Konf` |
| `ap_pass` | SoftAP password (≥ 8 chars) | `esp32konfig` |
| `sync_h` | time/weather sync interval, hours | `6` (valid 1–168) |

**Never** persist config with raw EEPROM pointers: `deserializeJson(doc,(const char*)0,SIZE)`
dereferences NULL and boot-loops with `LoadProhibited, EXCVADDR 0x0`. `EEPROM.begin()`
is mandatory on ESP32 — prefer NVS and stay away from EEPROM entirely.

---

## 6. Config mode (SoftAP + HTTP)

AP start order matters (modem sleep = clients associate but TCP times out):

```cpp
WiFi.persistent(false);
WiFi.mode(WIFI_OFF);  delay(50);
WiFi.mode(WIFI_AP);
WiFi.setSleep(false); delay(50);
WiFi.softAPConfig(IP(192,168,4,1), IP(192,168,4,1), IP(255,255,255,0));
WiFi.softAP(ap_ssid, ap_pass, /*channel*/1, /*hidden*/0, /*maxConn*/4);
delay(100);                       // let the DHCP server start
httpServer.on(...); httpServer.begin();
```

| Route | Method | Behaviour |
|---|---|---|
| `/` | GET | HTML form (PROGMEM fragments `CFG_HTML_HEAD/FOOT` + `htmlField()`), prefilled from `g_cfg` |
| `/save` | POST | validates `sync_h` ∈ 1…168 (else redirect `/` with `saveStatusMsg`), copies args into `g_cfg`, `saveConfig()`, sends 200 "Zapisano", `delay(1500)`, `ESP.restart()` |
| other | any | 404 |

Loop in view 3: `httpServer.handleClient(); delay(2);` and redraw the e-ink screen at
most once per second — a full-buffer refresh otherwise starves the TCP stack.

Screen text is **English**; AP password/IP/clients are read live (`g_cfg.ap_password`,
`WiFi.softAPIP()`, `WiFi.softAPgetStationNum()`).

---

## 7. Network behaviour

- `syncTimeNTP()` — STA connect (40×500 ms), `configTime(gmtOffset=3600, daylightOffset=3600, g_cfg.ntp_server)`, then fetch weather + forecast, then Wi-Fi off.
  Runs at boot and every `syncInterval` (from `sync_h`).
- `refreshWeatherOverWifi()` — weather-only refresh every `WEATHER_UPD = 10 min` when
  `weather.valid`.
- Both are skipped when `inConfigMode` is true or `wifi_ssid` is empty.
- OWM endpoints: `/data/2.5/weather` and `/data/2.5/forecast`, TLS with
  `include/owm_ca_cert.h` (`WiFiClientSecure.setCACert`).
- Forecast: 3 columns, one per future day, slot closest to `FORECAST_HOUR = 13`;
  today's slots are skipped.

---

## 8. Battery gauge

```cpp
static const float BATT_DIVIDER = 3.0f;   // divider on BAT_PIN (GPIO 4)
static const float BATT_EMPTY_V = 3.55f;  // 0 % — device browns out at ~3.58 V under load
static const float BATT_FULL_V  = 4.20f;  // 100 %
static const int   BATT_SAMPLES = 8;      // averaged, 2 ms apart
```

The original 3.0–4.2 V mapping showed ~48 % exactly when the device died. If the gauge
still reaches 0 % too early/late, tune `BATT_EMPTY_V` (±0.05 V) — do not touch the
divider unless the hardware changes.

---

## 9. Hard invariants — do not break

1. **Views 1 and 3 must never call `esp_light_sleep_start()` / deep sleep.** USB must stay
   alive for firmware uploads.
2. Keep the display instance verbatim:
   `U8G2_ST7305_300X400_F_4W_HW_SPI display(U8G2_R1, PIN_CS, PIN_DC, PIN_RST);`
   Any other U8g2 class compiles clean and yields a black screen (e.g. ST7586S 240×128).
3. Keep every existing helper (`drawDigit`, `drawClock`, `drawCalendars`, `drawWeatherBoard`,
   localization arrays, `windDirLabel`, `formatTime`). Removing one surfaces as
   "not declared in this scope" far from the real cause.
4. No blocking time calls in `loop()` (see §4).
5. Framework libraries (`WiFi`, `WebServer`, `Preferences`, `EEPROM`, `SPI`, `Wire`) come
   from the framework itself — **no `lib_deps` entries**, they are resolved via
   `lib_extra_dirs` in `platformio.ini`. Never invent registry names.
6. Config writes go through `saveConfig()` (NVS) only.

---

## 10. Known C++ pitfalls in this codebase

| Symptom | Cause / fix |
|---|---|
| `invalid operands … operator+`, `const __FlashStringHelper*` | Building strings with `"literal" + charArray` or `F("…") + x`. Append one fragment per `+=`; wrap C strings/char arrays in `String(...)`. |
| `_S redefined` warning | `<ctype.h>` already defines `_S`; helper macros are prefixed `_CFG_S`. |
| `WebServer has no member redirectTo` | `sendHeader("Location","/",true); send(302,"text/plain","");` |
| `\x1B`-style escapes eaten | Escape `%` as `%%` inside `printf`/`snprintf`. |
| AP visible, HTTP times out | modem sleep on, or display refresh starving `handleClient()` (see §6). |
| Black screen, build clean | wrong U8g2 constructor/rotation (see §9). |
| Boot loop after a refactor | something from the working sketch was dropped, or a config-load null deref. |

U8g2 note: `getStrWidth()` requires `setFont()` first; centering is done with
`(DISPLAY_W - display.getStrWidth(s)) / 2` throughout.

---

## 11. How to make changes safely

1. Read `src/main.cpp` (≈1200 lines) end-to-end before editing; the file is ordered
   primitives → utilities → drawing → weather → network → config view → setup → loop.
2. Work with **targeted `patch` edits** on the existing file. A wholesale rewrite already
   once replaced the display constructor and dropped `drawDigit` — both broke the device.
3. Commit the working state (`git add -A && git commit`) before a large refactor, so a bad
   change can be reverted with `git restore`/`git revert`.
4. After editing: build (`-t upload` also builds), then verify with a short serial read
   (115200) that the banner `=== ESP32-S3 RLCD dashboard boot ===` appears and no
   `Guru Meditation` / `Rebooting` repeats.
5. Hardware verification is manual: dashboard, weather board, service screen, and the
   config page at `http://192.168.4.1` after joining `ESP32-Konf`.
