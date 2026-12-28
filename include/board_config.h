#pragma once
#include <Arduino.h>
#include <U8g2lib.h>

// Piny sprzętowe
#define PIN_SCK   11
#define PIN_MOSI  12
#define PIN_CS    40
#define PIN_DC     5
#define PIN_RST   41
#define BAT_PIN    4
#define KEY_PIN   18
#define I2C_SDA   13
#define I2C_SCL   14

static const int DISPLAY_W = 400;
static const int DISPLAY_H = 300;

// Kalibracja wskazania baterii
static const float BATT_DIVIDER = 3.0f;
static const float BATT_EMPTY_V = 3.55f;
static const float BATT_FULL_V  = 4.20f;
static const int   BATT_SAMPLES = 8;

// Jedyny egzemplarz wyświetlacza — konstruktor musi pozostać bez zmian.
extern U8G2_ST7305_300X400_F_4W_HW_SPI display;
