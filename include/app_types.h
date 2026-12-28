#pragma once
#include <Arduino.h>
#include <time.h>
#include "config.h"

enum class View : uint8_t { Dashboard, Service, Weather, Config };

// Reguła POSIX dla Polski: CET/CEST, DST automatyczny.
static const char* TZ_RULE_PL = "CET-1CEST,M3.5.0,M10.5.0/3";

static constexpr time_t  MIN_VALID_TIME    = 1700000000;
static constexpr uint8_t FORECAST_COUNT    = 3;
static constexpr int8_t  FORECAST_HOUR     = 13;
static constexpr unsigned long WEATHER_UPD = 10UL * 60UL * 1000UL;
static constexpr unsigned long DEFAULT_SYNC_INTERVAL = 6UL * 60UL * 60UL * 1000UL;
static constexpr uint64_t WEATHER_SLEEP_US = 60ULL * 1000000ULL;
static constexpr time_t MOON_EPOCH_S       = 947182440;
static constexpr double SYNODIC_MONTH_DAYS = 29.53058867;

struct Weather {
  char description[48] = "Brak danych";
  char icon[8]         = "";
  float  temp      = 0, feelsLike = 0, wind = 0;
  uint16_t pressure = 0, windDeg  = 0;
  uint8_t  humidity = 0;
  time_t   sunrise  = 0, sunset   = 0;
  bool     valid    = false;
};

struct Forecast {
  time_t  timestamp = 0;
  float   temp      = 0, rain = 0;
  uint8_t humidity  = 0;
  char    icon[8]   = "";
};

extern AppConfig g_cfg;
extern Weather   weather;
extern Forecast  forecasts[FORECAST_COUNT];
