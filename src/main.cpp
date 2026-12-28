// ESP32-S3 RLCD 4.2 Dashboard — firmware
// Waveshare ESP32-S3-RLCD-4.2 (ST7305, 400x300, U8g2 R1)
//
// main.cpp = tylko setup(), loop() i maszyna stanów widoków.
// Logika podzielona na moduły: board_config, app_types, hw_peripherals,
// net_weather, config_portal, ui_primitives, ui_views.

#include <Arduino.h>
#include <SPI.h>
#include <Wire.h>
#include "board_config.h"
#include "app_types.h"
#include "hw_peripherals.h"
#include "net_weather.h"
#include "config_portal.h"
#include "ui_views.h"

AppConfig g_cfg;
U8G2_ST7305_300X400_F_4W_HW_SPI display(U8G2_R1, PIN_CS, PIN_DC, PIN_RST);

static View currentView = View::Dashboard;
unsigned long lastSyncMillis          = 0;
unsigned long lastWeatherAttemptMillis = 0;
unsigned long syncInterval            = DEFAULT_SYNC_INTERVAL;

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

// Okresowa synchronizacja czasu i pogody (poza trybem konfiguracyjnym).
static void handlePeriodicSync() {
  if (inConfigMode) return;
  if (strlen(g_cfg.wifi_ssid) == 0) return;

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

// VIEW 0: DASHBOARD — zegar, kalendarze, sensor; light sleep do pełnej sekundy.
static void handleDashboardView(struct tm timeinfo) {
  drawDashboard(timeinfo);

  struct timeval tv;
  gettimeofday(&tv, NULL);
  lightSleep(1000000ULL - tv.tv_usec);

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

// VIEW 3: CONFIG MODE (SoftAP + HTTP) — BEZ UŚPIENIA (USB musi żyć).
static void handleConfigView(struct tm timeinfo) {
  if (!inConfigMode) startConfigAP();

  // Priorytet: obsługa HTTP. Ekran odświeżamy raz na sekundę.
  configPortalLoop();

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
// SETUP
// -----------------------------------------------------------------------------
void setup() {
  Serial.begin(115200);
  Serial.println("\n=== ESP32-S3 RLCD dashboard boot ===");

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
    currentView = View::Config;
  }

  fontDotSelfTest();
}

// -----------------------------------------------------------------------------
// MAIN LOOP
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
