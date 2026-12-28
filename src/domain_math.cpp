#include "domain_math.h"

#include <math.h>
#include <stdlib.h>

int daysInMonth(int month, int year) {
  if (month == 2)
    return ((year % 4 == 0 && year % 100 != 0) || (year % 400 == 0)) ? 29 : 28;
  if (month == 4 || month == 6 || month == 9 || month == 11) return 30;
  return 31;
}

float dayProgress(time_t sunrise, time_t sunset, time_t now) {
  if (sunrise < MIN_VALID_TIME || sunset <= sunrise) return -1.0f;
  float p = (float)(now - sunrise) / (float)(sunset - sunrise);
  if (p < 0.0f) p = 0.0f;
  if (p > 1.0f) p = 1.0f;
  return p;
}

const char* moonPhaseName(time_t now) {
  double age = fmod(difftime(now, MOON_EPOCH_S) / 86400.0, SYNODIC_MONTH_DAYS);
  if (age < 0) age += SYNODIC_MONTH_DAYS;
  if (age < 1.85)  return "Now";
  if (age < 7.38)  return "Przebywa";
  if (age < 14.77) return "Pierwsza kw.";
  if (age < 16.61) return "Pelnia";
  if (age < 23.15) return "Ostatnia kw.";
  return "Zanika";
}

const char* windDirLabel(uint16_t deg) {
  static const char* dirs[] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
  return dirs[((deg + 22) % 360) / 45];
}

bool isBetterForecastHour(int candidateHour, int currentHour, int targetHour) {
  return abs(candidateHour - targetHour) < abs(currentHour - targetHour);
}
