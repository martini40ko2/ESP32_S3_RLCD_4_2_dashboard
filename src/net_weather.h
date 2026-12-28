#pragma once
#include <Arduino.h>

extern unsigned long lastSyncMillis;
extern unsigned long lastWeatherMillis;
extern unsigned long lastWeatherAttemptMillis;
extern unsigned long syncInterval;

void fetchWeather();
void fetchForecast();
void syncTimeNTP();
void refreshWeatherOverWifi();
