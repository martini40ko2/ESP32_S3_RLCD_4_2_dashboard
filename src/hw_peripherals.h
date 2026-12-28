#pragma once
#include <Arduino.h>
#include <Adafruit_SHTC3.h>

extern Adafruit_SHTC3 shtc3;
extern bool hasSensor;

bool buttonPressed();
bool buttonPressedDebounced();
void waitForButtonRelease();
void lightSleep(uint64_t wakeUs);
bool wokeByButton();
int  getBatteryPercent();
struct tm readLocalTime();
