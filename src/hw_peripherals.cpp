#include "hw_peripherals.h"
#include "board_config.h"
#include "app_types.h"
#include <driver/gpio.h>

Adafruit_SHTC3 shtc3;
bool hasSensor = false;

bool buttonPressed() {
  return digitalRead(KEY_PIN) == LOW;
}

// Odbicie styków: pierwsze zbocze + kontrola po 50 ms (blokujące, jak w oryginale).
bool buttonPressedDebounced() {
  if (!buttonPressed()) return false;
  delay(50);
  return buttonPressed();
}

// Czeka na zwolnienie przycisku — zapobiega wielokrotnemu przełączeniu widoku.
void waitForButtonRelease() {
  while (buttonPressed()) { delay(10); }
}

// Uśpienie lekkie: wybudzenie timerem albo zboczem LOW na przycisku.
// WOLNO wołać tylko w widokach 0 i 2 — widoki 1 i 3 muszą trzymać USB przy życiu.
void lightSleep(uint64_t wakeUs) {
  esp_sleep_enable_timer_wakeup(wakeUs);
  gpio_wakeup_enable((gpio_num_t)KEY_PIN, GPIO_INTR_LOW_LEVEL);
  esp_sleep_enable_gpio_wakeup();
  esp_light_sleep_start();
}

// Czy wybudził nas przycisk (z krótkim odbiciem styków)?
bool wokeByButton() {
  if (esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_GPIO) return false;
  delay(50);
  return buttonPressed();
}

// --- Kalibracja wskazania baterii -----------------------------------------
// BAT_PIN mierzy napięcie za dzielnikiem; BATT_DIVIDER przelicza na napięcie ogniwa.
// BATT_EMPTY_V: napięcie, przy którym urządzenie realnie się wyłącza (spadek pod
// obciążeniem) — poniżej tej wartości wskaźnik pokazuje 0%.
// BATT_FULL_V : napięcie pełnego naładowania (100%).
// Wcześniejsze mapowanie 3.0–4.2 V dawało ~48-50% w chwili wyłączenia urządzenia.

static int readBatteryMillivolts() {
  long sum = 0;
  for (int i = 0; i < BATT_SAMPLES; i++) {
    sum += analogReadMilliVolts(BAT_PIN);
    delay(2);
  }
  return (int)(sum / BATT_SAMPLES);
}

int getBatteryPercent() {
  float v = (readBatteryMillivolts() * BATT_DIVIDER) / 1000.0f;
  if (v <= BATT_EMPTY_V) return 0;
  if (v >= BATT_FULL_V)  return 100;
  return (int)(((v - BATT_EMPTY_V) / (BATT_FULL_V - BATT_EMPTY_V)) * 100.0f + 0.5f);
}

// Nieblokujący odczyt czasu lokalnego.
// getLocalTime() blokuje do 5 s, gdy czas nie jest zsynchronizowany (rok <= 2016)
// -> przycisk "nie reaguje"; dlatego czytamy time()/localtime_r() bez czekania.
struct tm readLocalTime() {
  struct tm tmNow{};
  time_t nowTs = time(nullptr);
  if (nowTs < MIN_VALID_TIME) {
    struct tm zero = { 0, 0, 0, 1, 0, 69, 4, 0, 0 };
    tmNow = zero;
  } else {
    localtime_r(&nowTs, &tmNow);
  }
  return tmNow;
}
