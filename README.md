# ESP32-S3 RLCD 4.2" Dashboard

Firmware for a **Waveshare ESP32-S3-RLCD 4.2"** reflective-LCD (400×300, 1-bit) desk
dashboard: a clock with two calendars, indoor temperature/humidity, a full weather board
driven by OpenWeatherMap, and a phone-based configuration page served over the device's
own Wi-Fi access point. It runs on a single Li-ion cell, light-sleeps between redraws and
keeps the USB port alive in the two service modes so firmware can always be uploaded.

```
MCU        ESP32-S3, 8 MB flash, no PSRAM
Framework  Arduino (PlatformIO, espressif32)
Board id   esp32-s3-devkitc-1
Display    U8g2 U8G2_ST7305_300X400_F_4W_HW_SPI, rotation U8G2_R1 (400x300, black/white)
Sensor     Adafruit SHTC3 over I2C
Serial     115200 baud (native USB-CDC)
```

---

## Screens

Four screens are cycled with the on-board button: `dashboard → weather → service → config → dashboard`.

### 1. Dashboard — clock, two calendars, indoor sensor

Battery gauge, 7-segment clock with seconds, current and next month side by side
(today's cell inverted, weekends boxed) and the SHTC3 reading.

<img src="docs/img/view0-dashboard.png" width="520" alt="Dashboard: 7-segment clock, two months, battery and indoor sensor">

### 2. Weather board — current conditions, 3-day outlook, sun and moon

The "poster" layout: city/date/time in an inverted header band, a 100×100 icon with an
oversized temperature (integer part in a condensed display font, fraction and `°C`
smaller), a metrics strip, a dotted sun arc with the sun's current position, the moon
phase, three forecast cards (black day header with the full weekday name, mini icon,
temperature, rain and a rain bar scaled to the wettest of the three days) and an indoor
card. Geometry is pinned by `static_assert`s in `src/main.cpp`, so a broken rectangle
fails the build instead of the panel.

<img src="docs/img/view2-weather.png" width="520" alt="Weather board: header band, big temperature, 3 forecast cards, sun arc, indoor card">

### 3. Service mode — USB stays alive

No sleep in this mode; the USB-CDC port keeps working, so the board can be flashed while
it is already running.

<img src="docs/img/view1-service.png" width="520" alt="Service mode screen">

### 4. Config mode — SoftAP + web page

Starts a Wi-Fi AP (default `ESP32-Konf` / `esp32konfig`), shows the live AP name, password,
IP and client count, and serves the configuration page at `http://192.168.4.1`. Like
service mode, this mode never sleeps.

<img src="docs/img/view3-config.png" width="520" alt="Config mode screen showing AP name, password, IP and client count">

The page itself is generated from PROGMEM fragments in the firmware and is intentionally
minimal so it renders fast on a phone:

<img src="docs/img/config-webpage.png" width="380" alt="Configuration web page served by the device">

---

## Repository layout

```
platformio.ini           board, framework, lib_deps, lib_extra_dirs
include/config.h         AppConfig struct + loadConfig()/saveConfig() (NVS / Preferences)
include/owm_ca_cert.h    Sectigo CA certificate for api.openweathermap.org (valid to 2036)
src/main.cpp             entire firmware: hardware, drawing, weather, views, config AP
src/weather_icons.h      paletted PROGMEM bitmap decoder + drawWeatherSymbol()/drawMoonSymbol()
src/weathericons.h       PROGMEM icon bitmaps (100x100 and 50x50), ~430 KB of flash
src/moonphases.h         moon-phase font data
tools/render_screens.py  host-side renderer that produces the previews in docs/img (not firmware)
docs/img/                screen previews used by this README
```

## Building and flashing

`pio` is not on PATH in this setup; call the PlatformIO venv interpreter directly:

```bash
"C:\Users\Marcin\.platformio\penv\Scripts\python.exe" -m platformio run            # build
"C:\Users\Marcin\.platformio\penv\Scripts\python.exe" -m platformio run -t upload  # flash (auto-detects the port)
"C:\Users\Marcin\.platformio\penv\Scripts\python.exe" -m platformio run -t erase   # wipe flash + NVS
```

Typical size: **RAM ~19.9 % (65 KB), flash ~37 % (1.25 MB)**.

Upload notes:

- Screens 1 and 2 light-sleep, which suspends native USB-CDC and makes esptool report
  `Failed to connect … No serial data received`. Fix: hold **BOOT**, tap **RST**, release
  **BOOT** — or first switch the device to service/config mode (neither sleeps).
- `PermissionError` / "port busy" means a serial monitor still holds the port.
- A sketch stuck in a boot loop usually flashes fine; do not blame the sketch for upload
  errors.
- Serial debug: `xtensa-esp32s3-elf-addr2line -pfiaC -e .pio/build/esp32_s3/firmware.elf <PC> <backtrace…>`.

## Configuration

Everything is stored in NVS via `Preferences` (namespace `appcfg`, one key per field);
`loadConfig()` starts from defaults and overlays whatever NVS holds, so an empty NVS is a
valid configuration. Fields shown on the web page:

| Key | Meaning | Default |
|---|---|---|
| `wifi_ssid` | Wi-Fi station SSID | `""` (empty ⇒ boot straight into config mode) |
| `wifi_pass` | Wi-Fi station password | `""` |
| `ntp` | NTP server | `pool.ntp.org` |
| `owm_key` | OpenWeatherMap API key | `""` |
| `owm_city` | OpenWeatherMap city id | `7530951` |
| `city` | name shown on the screens | `Ruda Slaska` |
| `lang` | OWM language (`en`, `pl`, `de`, …) | `en` |
| `ap_ssid` | SoftAP name | `ESP32-Konf` |
| `ap_pass` | SoftAP password (≥ 8 chars) | `esp32konfig` |
| `sync_h` | time/weather sync interval in hours (1–168) | `6` |

`POST /save` validates `sync_h`, writes NVS, answers `200`, then restarts the board.

## Runtime behaviour

| View | Name | Sleep | Button → |
|---|---|---|---|
| 0 | Dashboard (clock, calendars, sensor, battery) | light sleep until the next full second | 2 |
| 2 | Weather board | light sleep 60 s | 1 |
| 1 | Service mode | **none** | 3 |
| 3 | Config mode (SoftAP + HTTP) | **none** | 0 |

- `syncTimeNTP()` connects to Wi-Fi, sets the clock, fetches current weather **and** the
  3-day forecast, then turns Wi-Fi off again. It runs at boot and every `sync_h` hours.
- `refreshWeatherOverWifi()` re-fetches just the current weather every 10 minutes while
  the data is valid.
- Both are skipped in config mode and when no SSID is configured.
- Weather comes from `api.openweathermap.org` over TLS; the certificate in
  `include/owm_ca_cert.h` is the trust anchor (no `setInsecure()` anywhere).
- Time is read non-blockingly in `loop()` (`time(nullptr)` + `localtime_r`), because
  `getLocalTime()` would stall the UI and the HTTP server before the first NTP sync.

## Screen previews

The images in `docs/img` are rendered from the drawing code, not photographed:

```bash
python tools/render_screens.py     # requires Pillow; writes docs/img/view*.png
```

The renderer mirrors the coordinates and logic of `src/main.cpp`, uses the real 2-bit
bitmaps from `src/weathericons.h` and the real cog glyph from open-iconic (matching
`u8g2_font_open_iconic_embedded_6x_t` code 67), and approximates the U8g2 fonts with
Arial. Device photos are welcome as drop-in replacements for these files.

## Credits

- [U8g2](https://github.com/olikraus/u8g2) by Oliver Kraus — display driver and fonts
- Weather icon bitmaps derived from Squix78 / ThingPulse weather icons (2-bit paletted PROGMEM)
- Cog icon from [open-iconic](https://github.com/iconic/open-iconic) (SIL Open Font License)
- [Adafruit SHTC3](https://github.com/adafruit/Adafruit_SHTC3) and ArduinoJson libraries
- Weather data by [OpenWeatherMap](https://openweathermap.org/)

## Repository notes

This repository uses the **SHA-256 object format** on GitHub. A fresh clone must be
created with `git init --object-format=sha256`, otherwise fetch/push fails with
`fatal: mismatched algorithms: client sha1; server sha256`. Commits are signed with SSH
(`gpg.format=ssh`).
