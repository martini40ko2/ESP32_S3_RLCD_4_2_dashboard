#pragma once

#include <Arduino.h>
#include <Preferences.h>

// ---------------------------------------------------------------------------
// Konfiguracja – zapis w NVS (Preferences), natywny mechanizm ESP32.
// Brak surowych wskaźników na flash -> brak crashy typu Prohibited.
// ---------------------------------------------------------------------------

struct AppConfig {
    char wifi_ssid[33];
    char wifi_password[65];
    char ntp_server[65];
    char owm_api_key[65];
    char owm_city_id[17];
    char display_city[33];
    char weather_lang[8];
    uint32_t sync_interval_hours;
    char ap_ssid[33];
    char ap_password[33];
};

// ===== Domyślne wartości =====
static const AppConfig DEFAULT_CONFIG = {
    "",                     // wifi_ssid  (puste -> urządzenie od razu pokaże dashboard)
    "",                     // wifi_password
    "pool.ntp.org",         // ntp_server
    "",                     // owm_api_key
    "7530951",              // owm_city_id  (Ruda Śląska)
    "Ruda Slaska",          // display_city
    "en",                   // weather_lang
    6,                      // sync_interval_hours
    "ESP32-Konf",           // ap_ssid
    "esp32konfig",          // ap_password
};

static const char* CFG_NVS_NAMESPACE = "appcfg";

inline void loadConfig(AppConfig& cfg) {
    memcpy(&cfg, &DEFAULT_CONFIG, sizeof(DEFAULT_CONFIG));

    Preferences prefs;
    if (!prefs.begin(CFG_NVS_NAMESPACE, false)) {  // RW: tworzy namespace przy 1. starcie (cisza w logach)
        return;                                    // brak NVS -> same defaulty
    }

    auto getStr = [&](const char* key, char* dst, size_t dstSize, const char* def) {
        String v = prefs.getString(key, def);
        strncpy(dst, v.c_str(), dstSize - 1);
        dst[dstSize - 1] = '\0';
    };
    getStr("wifi_ssid",  cfg.wifi_ssid,  sizeof(cfg.wifi_ssid),  DEFAULT_CONFIG.wifi_ssid);
    getStr("wifi_pass",  cfg.wifi_password, sizeof(cfg.wifi_password), DEFAULT_CONFIG.wifi_password);
    getStr("ntp",        cfg.ntp_server, sizeof(cfg.ntp_server), DEFAULT_CONFIG.ntp_server);
    getStr("owm_key",    cfg.owm_api_key, sizeof(cfg.owm_api_key), DEFAULT_CONFIG.owm_api_key);
    getStr("owm_city",   cfg.owm_city_id, sizeof(cfg.owm_city_id), DEFAULT_CONFIG.owm_city_id);
    getStr("city",       cfg.display_city, sizeof(cfg.display_city), DEFAULT_CONFIG.display_city);
    getStr("lang",       cfg.weather_lang, sizeof(cfg.weather_lang), DEFAULT_CONFIG.weather_lang);
    getStr("ap_ssid",    cfg.ap_ssid, sizeof(cfg.ap_ssid), DEFAULT_CONFIG.ap_ssid);
    getStr("ap_pass",    cfg.ap_password, sizeof(cfg.ap_password), DEFAULT_CONFIG.ap_password);

    cfg.sync_interval_hours = prefs.getUInt("sync_h", DEFAULT_CONFIG.sync_interval_hours);
    if (cfg.sync_interval_hours < 1 || cfg.sync_interval_hours > 168)
        cfg.sync_interval_hours = DEFAULT_CONFIG.sync_interval_hours;

    prefs.end();
}

inline void saveConfig(const AppConfig& cfg) {
    Preferences prefs;
    if (!prefs.begin(CFG_NVS_NAMESPACE, false)) {   // read-write
        Serial.println("[Config] NVS open failed!");
        return;
    }
    prefs.putString("wifi_ssid", cfg.wifi_ssid);
    prefs.putString("wifi_pass", cfg.wifi_password);
    prefs.putString("ntp",       cfg.ntp_server);
    prefs.putString("owm_key",   cfg.owm_api_key);
    prefs.putString("owm_city",  cfg.owm_city_id);
    prefs.putString("city",      cfg.display_city);
    prefs.putString("lang",      cfg.weather_lang);
    prefs.putString("ap_ssid",   cfg.ap_ssid);
    prefs.putString("ap_pass",   cfg.ap_password);
    prefs.putUInt("sync_h",      cfg.sync_interval_hours);
    prefs.end();
    Serial.println("[Config] Zapisano do NVS.");
}
