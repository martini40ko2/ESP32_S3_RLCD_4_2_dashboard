#pragma once
#include <stdint.h>
#include <time.h>

// Czysta logika (bez Arduino) — kompiluje się też natywnie.
static constexpr time_t MIN_VALID_TIME     = 1700000000;
static constexpr time_t MOON_EPOCH_S       = 947182440;
static constexpr double SYNODIC_MONTH_DAYS = 29.53058867;

int daysInMonth(int month, int year);
float dayProgress(time_t sunrise, time_t sunset, time_t now);
const char* moonPhaseName(time_t now);
const char* windDirLabel(uint16_t deg);
bool isBetterForecastHour(int candidateHour, int currentHour, int targetHour);
