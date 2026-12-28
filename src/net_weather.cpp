#include "net_weather.h"
#include "app_types.h"
#include "domain_math.h"
#include "board_config.h"
#include "ui_primitives.h"
#include "owm_ca_cert.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>

Weather weather;
Forecast forecasts[FORECAST_COUNT];
unsigned long lastWeatherMillis = 0;

// Kopiuje C-string do bufora o stałym rozmiarze, zawsze kończy '\0'.
static void copyCStr(char* dst, size_t cap, const char* src) {
  strncpy(dst, src ? src : "", cap - 1);
  dst[cap - 1] = '\0';
}

// Jedno żądanie HTTPS do OWM. HTTPClient obsługuje chunked, przekierowania
// i timeouty; zwraca true tylko dla 200 + parsowalnego JSON.
static bool owmRequest(const char* endpoint, const JsonDocument& filter,
                       JsonDocument& out) {
  String url = String("https://api.openweathermap.org/data/2.5/") + endpoint
             + "?id=" + g_cfg.owm_city_id
             + "&appid=" + g_cfg.owm_api_key
             + "&units=metric&lang=" + g_cfg.weather_lang;

  WiFiClientSecure client;
  client.setCACert(OWM_CA_CERT);

  HTTPClient http;
  http.setConnectTimeout(5000);
  http.setTimeout(5000);
  if (!http.begin(client, url)) return false;

  const int code = http.GET();
  if (code != HTTP_CODE_OK) {
    Serial.printf("[OWM] HTTP %d (%s)\n", code, endpoint);
    http.end();
    return false;
  }

  DeserializationError err = deserializeJson(
      out, http.getStream(), DeserializationOption::Filter(filter));
  http.end();

  if (err) {
    Serial.printf("[OWM] JSON %s (%s)\n", err.c_str(), endpoint);
    return false;
  }
  return true;
}

// -----------------------------------------------------------------------------
// 10. OPENWEATHERMAP: FETCH
// -----------------------------------------------------------------------------
void fetchWeather() {
  // Filtr deserializacji: tylko pola, których faktycznie używamy.
  JsonDocument f;
  f["main"]["temp"] = f["main"]["feels_like"] = true;
  f["main"]["humidity"] = f["main"]["pressure"] = true;
  f["weather"][0]["description"] = f["weather"][0]["icon"] = true;
  f["wind"]["speed"] = f["wind"]["deg"] = true;
  f["sys"]["sunrise"] = f["sys"]["sunset"] = true;

  JsonDocument d;
  if (!owmRequest("weather", f, d)) return;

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

// Jedno miejsce kopiowania slotu prognozy z JSON do struktury.
static void fillForecastEntry(Forecast& fc, JsonObject a) {
  fc.timestamp = a["dt"]                       | 0;
  fc.temp      = a["main"]["temp"]             | 0.0f;
  fc.humidity  = a["main"]["humidity"]         | 0;
  fc.rain      = a["rain"]["3h"]               | 0.0f;
  copyCStr(fc.icon, sizeof(fc.icon), (const char*)(a["weather"][0]["icon"] | ""));
}

void fetchForecast() {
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
  if (!owmRequest("forecast", f, d)) return;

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
        if (isBetterForecastHour(local.tm_hour, prev.tm_hour, FORECAST_HOUR))
          fillForecastEntry(forecasts[selected - 1], a);
        continue;
      }
    }

    fillForecastEntry(forecasts[selected], a);
    if (++selected == FORECAST_COUNT) break;
  }
}

// Wspólny „ekran łączności”: ikona Wi-Fi + jedna linia tekstu.
static void drawWifiScreen(const char* msg) {
  display.clearBuffer();
  display.setFont(u8g2_font_open_iconic_www_6x_t);
  int iconW = display.getStrWidth("Q");
  display.setCursor((DISPLAY_W - iconW) / 2, 140);
  display.print("Q");

  display.setFont(u8g2_font_helvB14_tf);
  drawCenteredText(180, msg);
  display.sendBuffer();
}

static void drawConnectingScreen(int attempts) {
  char connStr[20];
  snprintf(connStr, sizeof(connStr), "Connecting%.*s", attempts % 4, "...");
  drawWifiScreen(connStr);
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
    drawWifiScreen("Connected!");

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
