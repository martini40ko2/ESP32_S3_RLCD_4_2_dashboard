#include "config_portal.h"
#include "app_types.h"
#include <WiFi.h>
#include <WebServer.h>

static const IPAddress CFG_AP_IP(192, 168, 4, 1);
static WebServer httpServer(80);
bool inConfigMode = false;
static String saveStatusMsg;

static const char CFG_HTML_HEAD[] PROGMEM = R"rawliteral(
<!DOCTYPE html><html lang="pl"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>ESP32 Konfiguracja</title>
<style>
body{font-family:sans-serif;background:#0d1117;color:#c9d1d9;margin:0;padding:20px}
h1{text-align:center;color:#58a6ff;margin-bottom:18px;font-size:22px}
form{max-width:520px;margin:0 auto}
label{display:block;margin-top:12px;font-weight:600;font-size:13px;color:#8b949e}
input[type=text],input[type=password],select{width:100%;padding:10px;margin-top:4px;
border:1px solid #30363d;background:#161b22;color:#c9d1d9;border-radius:6px;
box-sizing:border-box;font-size:14px}
input:focus,select:focus{border-color:#58a6ff;outline:none}
.btn-save{margin-top:22px;width:100%;padding:14px;background:#238636;color:#fff;
font-size:16px;font-weight:600;border:none;border-radius:6px;cursor:pointer}
.btn-save:hover{background:#2ea043}
.info{margin-top:16px;text-align:center;font-size:13px;color:#8b949e;line-height:1.6}
.note{margin-top:12px;text-align:center;font-size:11px;color:#6e7681}
.err{margin-top:12px;text-align:center;font-size:14px;color:#f85149;font-weight:600}
</style></head><body>
<h1>&#9881; Konfiguracja ESP32</h1>
<form method="post" action="/save">
)rawliteral";

static const char CFG_HTML_FOOT[] PROGMEM = R"rawliteral(
<button class="btn-save" type="submit">Zapisz i restartuj</button>
</form>
<div class="info">Po zapisie urządzenie zrestartuje się z nową konfiguracją.</div>
<div class="note">Tryb konfiguracyjny nie usypia procesora – port USB pozostaje aktywny
(również do wgrywania nowego oprogramowania).</div>
</body></html>
)rawliteral";

// Escapowanie tekstu do kontekstu atrybutu HTML (value="...").
static void htmlEscape(String& out, const char* s) {
  if (!s) return;
  for (const char* p = s; *p; ++p) {
    switch (*p) {
      case '&':  out += "&amp;";  break;
      case '<':  out += "&lt;";   break;
      case '>':  out += "&gt;";   break;
      case '"':  out += "&quot;"; break;
      case '\'': out += "&#39;";  break;
      default:   out += *p;       break;
    }
  }
}

// dopisz pole tekstowe do HTML
static void htmlField(String &h, const char* label, const char* name,
                      const char* value, bool password = false) {
  h += "<label>"; h += label; h += "</label>\n";
  h += "<input type=\""; h += (password ? "password" : "text");
  h += "\" name=\""; h += name;
  h += "\" value=\"";
  if (!password) htmlEscape(h, value);   // sekretów nigdy nie odsyłamy do klienta
  h += "\"";
  if (password) h += " placeholder=\"pozostaw puste, aby nie zmieniac\"";
  h += ">\n";
}

static void handleConfigRoot() {
  Serial.printf("[Config] GET / od %s\n", httpServer.client().remoteIP().toString().c_str());
  String h;
  h.reserve(2500);
  h += FPSTR(CFG_HTML_HEAD);

  htmlField(h, "SSID sieci Wi-Fi",  "wifi_ssid",     g_cfg.wifi_ssid);
  htmlField(h, "Hasło (wpisz nowe, aby zmienić)", "wifi_password", "", true);
  htmlField(h, "Serwer NTP",        "ntp_server",    g_cfg.ntp_server);
  htmlField(h, "OWM API Key (wpisz nowy, aby zmienić)", "owm_api_key", "", true);
  htmlField(h, "ID miasta (OWM)",   "owm_city_id",   g_cfg.owm_city_id);
  htmlField(h, "Nazwa miasta na wyświetlaczu", "display_city", g_cfg.display_city);

  h += "<label>Język pogody</label>\n<select name=\"weather_lang\">\n";
  struct { const char* code; const char* label; } langs[] = {
    {"en","English"},{"pl","Polski"},{"de","Deutsch"},
    {"es","Español"},{"fr","Français"},{"it","Italiano"}
  };
  for (auto &L : langs) {
    h += "  <option value=\""; h += L.code; h += "\"";
    if (strcmp(L.code, g_cfg.weather_lang) == 0) h += " selected";
    h += ">"; h += L.label; h += "</option>\n";
  }
  h += "</select>\n";

  char syncBuf[12];
  snprintf(syncBuf, sizeof(syncBuf), "%lu", (unsigned long)g_cfg.sync_interval_hours);
  htmlField(h, "Interwał synchronizacji (godziny, 1-168)", "sync_hours", syncBuf);

  if (saveStatusMsg.length()) {
    h += "<div class=\"err\">";
    htmlEscape(h, saveStatusMsg.c_str());
    h += "</div>\n";
    saveStatusMsg = "";
  }
  h += FPSTR(CFG_HTML_FOOT);
  httpServer.send(200, "text/html; charset=utf-8", h);
}

// Przekierowanie 302 (WebServer nie ma setRedirect/redirect)
static void sendRedirect(const char* location) {
  httpServer.sendHeader("Location", location, true);
  httpServer.send(302, "text/plain", "");
}

static void handleConfigSave() {
  auto arg = [](const char* n) -> String {
    return httpServer.hasArg(n) ? httpServer.arg(n) : String();
  };
  String sSsid = arg("wifi_ssid");
  String sPass = arg("wifi_password");
  String sNtp  = arg("ntp_server");
  String sKey  = arg("owm_api_key");
  String sCity = arg("owm_city_id");
  String sName = arg("display_city");
  String sLang = arg("weather_lang");
  String sSync = arg("sync_hours");

  long hours = sSync.toInt();
  if (hours < 1 || hours > 168) {
    saveStatusMsg = "Błąd: interwał musi być w zakresie 1-168 godzin.";
    sendRedirect("/");
    return;
  }

  auto copyField = [](char* dst, size_t cap, const String& v) {
    strncpy(dst, v.c_str(), cap - 1);
    dst[cap - 1] = '\0';
  };
  copyField(g_cfg.wifi_ssid, sizeof(g_cfg.wifi_ssid), sSsid);
  // Puste pole hasła/klucza = "nie zmieniaj" (formularz nie odsyła sekretów).
  if (sPass.length())
    copyField(g_cfg.wifi_password, sizeof(g_cfg.wifi_password), sPass);
  copyField(g_cfg.ntp_server, sizeof(g_cfg.ntp_server),
            sNtp.length() ? sNtp : "pool.ntp.org");
  if (sKey.length())
    copyField(g_cfg.owm_api_key, sizeof(g_cfg.owm_api_key), sKey);
  copyField(g_cfg.owm_city_id,   sizeof(g_cfg.owm_city_id),   sCity);
  copyField(g_cfg.display_city,  sizeof(g_cfg.display_city),  sName);
  copyField(g_cfg.weather_lang,  sizeof(g_cfg.weather_lang),  sLang.length() ? sLang : "en");
  g_cfg.sync_interval_hours = (uint32_t)hours;

  saveConfig(g_cfg);
  Serial.printf("[Config] Zapisano: ssid='%s' ntp='%s' city='%s' lang='%s' sync=%lu h\n",
                g_cfg.wifi_ssid, g_cfg.ntp_server, g_cfg.display_city,
                g_cfg.weather_lang, (unsigned long)g_cfg.sync_interval_hours);

  httpServer.send(200, "text/html; charset=utf-8",
    "<html><body style='background:#0d1117;color:#3fb950;font-family:sans-serif;"
    "text-align:center;padding-top:80px'><h2>Zapisano &#10003;</h2>"
    "<p style='color:#8b949e'>Urządzenie restartuje się…</p></body></html>");
  delay(1500);
  ESP.restart();
}

void startConfigAP() {
  if (inConfigMode) return;
  inConfigMode = true;

  // Wyłącz modem-sleep w trybie AP: bez tego klienci łączą się z siecią,
  // ale pakiety (DHCP/TCP) są gubione i przeglądarka zgłasza timeout.
  WiFi.persistent(false);
  WiFi.mode(WIFI_OFF);
  delay(50);
  WiFi.mode(WIFI_AP);
  WiFi.setSleep(false);
  delay(50);

  WiFi.softAPConfig(CFG_AP_IP, CFG_AP_IP, IPAddress(255, 255, 255, 0));
  if (!WiFi.softAP(g_cfg.ap_ssid, g_cfg.ap_password, 1, 0, 4)) {
    Serial.println("[Config] softAP() FAILED");
  }
  delay(100);   // daj czas na start DHCP serwera

  httpServer.on("/", HTTP_GET, handleConfigRoot);
  httpServer.on("/save", HTTP_POST, handleConfigSave);
  httpServer.onNotFound([]() { httpServer.send(404, "text/plain", "Not found"); });
  httpServer.begin();

  Serial.printf("[Config] AP '%s' IP=%s (stations=%d)\n",
                g_cfg.ap_ssid, WiFi.softAPIP().toString().c_str(),
                WiFi.softAPgetStationNum());
}

void stopConfigAP() {
  httpServer.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_OFF);
  inConfigMode = false;
  Serial.println("[Config] AP zatrzymany.");
}

void configPortalLoop() {
  httpServer.handleClient();
}
