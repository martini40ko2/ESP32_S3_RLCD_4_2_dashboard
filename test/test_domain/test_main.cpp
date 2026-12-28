#include <unity.h>
#include "domain_math.h"

void test_days_in_month() {
  TEST_ASSERT_EQUAL_INT(31, daysInMonth(1, 2026));
  TEST_ASSERT_EQUAL_INT(28, daysInMonth(2, 2023));
  TEST_ASSERT_EQUAL_INT(29, daysInMonth(2, 2024));
  TEST_ASSERT_EQUAL_INT(28, daysInMonth(2, 1900));   // wiek nieprzestępny
  TEST_ASSERT_EQUAL_INT(29, daysInMonth(2, 2000));   // 400 lat przestępne
  TEST_ASSERT_EQUAL_INT(30, daysInMonth(4, 2026));
  TEST_ASSERT_EQUAL_INT(31, daysInMonth(12, 2026));
}

void test_day_progress() {
  const time_t sunrise = 1700000000;
  const time_t sunset  = sunrise + 43200;   // 12 h
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.5f,
      dayProgress(sunrise, sunset, sunrise + 21600));
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.0f,
      dayProgress(sunrise, sunset, sunrise - 3600));
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 1.0f,
      dayProgress(sunrise, sunset, sunset + 3600));
  TEST_ASSERT_TRUE(dayProgress(0, 0, sunrise) < 0.0f);
}

void test_moon_phase_names() {
  const time_t epoch = 947182440;                 // znany nów
  TEST_ASSERT_EQUAL_STRING("Now",    moonPhaseName(epoch));
  TEST_ASSERT_EQUAL_STRING("Pelnia", moonPhaseName(epoch + 15 * 86400));
  TEST_ASSERT_EQUAL_STRING("Now",    moonPhaseName(epoch + 30 * 86400));
}

void test_wind_dir_label() {
  TEST_ASSERT_EQUAL_STRING("N",  windDirLabel(0));
  TEST_ASSERT_EQUAL_STRING("NE", windDirLabel(45));
  TEST_ASSERT_EQUAL_STRING("E",  windDirLabel(90));
  TEST_ASSERT_EQUAL_STRING("S",  windDirLabel(180));
  TEST_ASSERT_EQUAL_STRING("W",  windDirLabel(270));
  TEST_ASSERT_EQUAL_STRING("NW", windDirLabel(315));
  TEST_ASSERT_EQUAL_STRING("N",  windDirLabel(359));
}

void test_forecast_hour_choice() {
  TEST_ASSERT_TRUE (isBetterForecastHour(13, 10, 13));  // |0| < |3|
  TEST_ASSERT_FALSE(isBetterForecastHour(10, 13, 13));  // |3| > |0|
  TEST_ASSERT_TRUE (isBetterForecastHour(14, 10, 13));  // |1| < |3|
  TEST_ASSERT_FALSE(isBetterForecastHour(16, 10, 13));  // |3| == |3|
}

void setUp(void) {}
void tearDown(void) {}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_days_in_month);
  RUN_TEST(test_day_progress);
  RUN_TEST(test_moon_phase_names);
  RUN_TEST(test_wind_dir_label);
  RUN_TEST(test_forecast_hour_choice);
  return UNITY_END();
}
