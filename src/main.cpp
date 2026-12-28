#include <Arduino.h>
#include <TFT_eSPI.h>
#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#include <ESP8266WebServer.h>
#include <WiFiClient.h>
#include <LittleFS.h>
#include <Updater.h>
#include <ArduinoJson.h>
#include <time.h>
#include <math.h>
#include <string.h>
#include "secrets.h"
#include "web_page.h"

#define FW_VERSION "1.3.5"

TFT_eSPI tft = TFT_eSPI();
ESP8266WebServer server(80);

// ---------------------------------------------------------------- config
struct Config {
  char plugin[10];
  uint8_t brightness;       // 0..100, 100 = brightest
  uint8_t nightBrightness;  // 0..100
  uint8_t nightStart;       // hour 0..23
  uint8_t nightEnd;         // hour 0..23
  uint16_t refreshSec;      // quota poll interval
  char wifiSsid[33];
  char wifiPass[65];
  char magpieUrl[160];
  char magpieKey[96];
  char adminPass[33];
  char clipUrl[96];
  uint16_t clipRefreshSec;
};

static Config cfg;
static bool g_fsReady = false;

static void copyStr(char* dst, size_t cap, const char* src) {
  if (!src) src = "";
  size_t n = strlen(src);
  if (n >= cap) n = cap - 1;
  memcpy(dst, src, n);
  dst[n] = 0;
}

static void configDefaults(Config& c) {
  memset(&c, 0, sizeof(c));
  copyStr(c.plugin, sizeof(c.plugin), "both");
  c.brightness = 100;
  c.nightBrightness = 10;
  c.nightStart = 23;
  c.nightEnd = 7;
  c.refreshSec = 60;
  copyStr(c.wifiSsid, sizeof(c.wifiSsid), WIFI_SSID);
  copyStr(c.wifiPass, sizeof(c.wifiPass), WIFI_PASS);
  copyStr(c.magpieUrl, sizeof(c.magpieUrl), MAGPIE_URL);
  copyStr(c.magpieKey, sizeof(c.magpieKey), MAGPIE_KEY);
  c.adminPass[0] = 0;
  copyStr(c.clipUrl, sizeof(c.clipUrl), "http://192.168.0.3:8790");
  c.clipRefreshSec = 300;
}

static bool saveConfig() {
  if (!g_fsReady) return false;
  JsonDocument doc;
  doc["plugin"] = cfg.plugin;
  doc["brightness"] = cfg.brightness;
  doc["nightBrightness"] = cfg.nightBrightness;
  doc["nightStart"] = cfg.nightStart;
  doc["nightEnd"] = cfg.nightEnd;
  doc["refreshSec"] = cfg.refreshSec;
  doc["wifiSsid"] = cfg.wifiSsid;
  doc["wifiPass"] = cfg.wifiPass;
  doc["magpieUrl"] = cfg.magpieUrl;
  doc["magpieKey"] = cfg.magpieKey;
  doc["adminPass"] = cfg.adminPass;
  doc["clipUrl"] = cfg.clipUrl;
  doc["clipRefreshSec"] = cfg.clipRefreshSec;

  File f = LittleFS.open("/config.tmp", "w");
  if (!f) return false;
  serializeJson(doc, f);
  f.close();
  LittleFS.remove("/config.json");
  return LittleFS.rename("/config.tmp", "/config.json");
}

static void loadConfig() {
  if (!g_fsReady) return;
  File f = LittleFS.open("/config.json", "r");
  if (!f) return;
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, f);
  f.close();
  if (err) return;

  const char* s = doc["plugin"].as<const char*>();
  if (s && s[0]) copyStr(cfg.plugin, sizeof(cfg.plugin), s);
  if (doc["brightness"].is<int>()) cfg.brightness = constrain(doc["brightness"].as<int>(), 0, 100);
  if (doc["nightBrightness"].is<int>()) cfg.nightBrightness = constrain(doc["nightBrightness"].as<int>(), 0, 100);
  if (doc["nightStart"].is<int>()) cfg.nightStart = constrain(doc["nightStart"].as<int>(), 0, 23);
  if (doc["nightEnd"].is<int>()) cfg.nightEnd = constrain(doc["nightEnd"].as<int>(), 0, 23);
  if (doc["refreshSec"].is<int>()) cfg.refreshSec = constrain(doc["refreshSec"].as<int>(), 15, 3600);
  s = doc["wifiSsid"].as<const char*>();   if (s && s[0]) copyStr(cfg.wifiSsid, sizeof(cfg.wifiSsid), s);
  s = doc["wifiPass"].as<const char*>();   if (s && s[0]) copyStr(cfg.wifiPass, sizeof(cfg.wifiPass), s);
  s = doc["magpieUrl"].as<const char*>();  if (s && s[0]) copyStr(cfg.magpieUrl, sizeof(cfg.magpieUrl), s);
  s = doc["magpieKey"].as<const char*>();  if (s && s[0]) copyStr(cfg.magpieKey, sizeof(cfg.magpieKey), s);
  s = doc["adminPass"].as<const char*>();  if (s) copyStr(cfg.adminPass, sizeof(cfg.adminPass), s);
  s = doc["clipUrl"].as<const char*>();    if (s && s[0]) copyStr(cfg.clipUrl, sizeof(cfg.clipUrl), s);
  if (doc["clipRefreshSec"].is<int>()) cfg.clipRefreshSec = constrain(doc["clipRefreshSec"].as<int>(), 60, 3600);
  // Older firmware stored the management key on the device; remove it.
  if (doc["clipKey"].as<const char*>() != nullptr) saveConfig();
}

// ---------------------------------------------------------------- display
static const int SCREEN_W = 240;
static const int SCREEN_H = 240;
static const int CLOCK_H = 74;
static const int DIV_Y = 76;
static const int FOOTER_Y = 214;

enum ScreenMode { SCREEN_PLUGIN, SCREEN_SETUP, SCREEN_OTA };
static ScreenMode g_screen = SCREEN_PLUGIN;
static bool g_apMode = false;

static uint16_t C_BG, C_PANEL, C_TEXT, C_MUTED, C_LINE, C_GREEN, C_AMBER, C_RED;

static void initColors() {
  C_BG    = tft.color565(10, 14, 22);
  C_PANEL = tft.color565(26, 34, 48);
  C_TEXT  = tft.color565(235, 240, 248);
  C_MUTED = tft.color565(140, 152, 170);
  C_LINE  = tft.color565(44, 56, 74);
  C_GREEN = tft.color565(64, 220, 130);
  C_AMBER = tft.color565(255, 190, 60);
  C_RED   = tft.color565(255, 92, 92);
}

static uint16_t pctColor(uint8_t p) {
  if (p <= 20) return C_RED;
  if (p <= 50) return C_AMBER;
  return C_GREEN;
}

// ---------------------------------------------------------------- quota model
struct QuotaWindow {
  char label[20];
  char amount[16];
  uint8_t pct;
};

struct QuotaAccount {
  char provider[14];
  uint8_t pct;
  uint8_t windowCount;
  QuotaWindow windows[2];
};

static QuotaAccount g_accounts[4];
static uint8_t g_accountCount = 0;
static bool g_quotaValid = false;
static int g_lastHttpCode = 0;
static time_t g_lastFetchEpoch = 0;
static uint32_t g_nextFetchMs = 0;
static uint32_t g_clipNextMs = 0;
static uint32_t g_lastFooterMs = 0;
static char g_footerLeft[32] = "";
static char g_footerRight[32] = "";

static void copyAscii(char* dst, size_t cap, const char* src, const char* fallback) {
  size_t n = 0;
  if (src) {
    for (const unsigned char* p = (const unsigned char*)src; *p && n + 1 < cap; ++p) {
      if (*p >= 0x80) break;
      dst[n++] = (char)*p;
    }
  }
  while (n > 0 && (dst[n - 1] == ' ' || dst[n - 1] == '\t')) --n;
  dst[n] = 0;
  if (n == 0 && fallback) {
    size_t i = 0;
    for (const char* p = fallback; *p && i + 1 < cap; ++p) dst[i++] = *p;
    dst[i] = 0;
  }
}

static bool parseQuota(const String& body) {
  JsonDocument filter;
  filter["data"][0]["provider"] = true;
  filter["data"][0]["windows"][0]["name"] = true;
  filter["data"][0]["windows"][0]["remaining"] = true;
  filter["data"][0]["windows"][0]["display"] = true;

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, body, DeserializationOption::Filter(filter));
  if (err) {
    Serial.printf("quota json error: %s\n", err.c_str());
    return false;
  }

  QuotaAccount tmp[4];
  uint8_t count = 0;
  for (JsonObject a : doc["data"].as<JsonArray>()) {
    if (count >= 4) break;
    QuotaAccount& qa = tmp[count];
    memset(&qa, 0, sizeof(qa));
    copyAscii(qa.provider, sizeof(qa.provider), a["provider"] | "", "acct");

    uint8_t wc = 0;
    int minPct = 101;
    for (JsonObject w : a["windows"].as<JsonArray>()) {
      if (wc >= 2) break;
      QuotaWindow& qw = qa.windows[wc];
      copyAscii(qw.label, sizeof(qw.label), w["name"] | "", "");
      if (qw.label[0] == 0) snprintf(qw.label, sizeof(qw.label), "Quota %u", (unsigned)(wc + 1));
      copyAscii(qw.amount, sizeof(qw.amount), w["display"] | "", "");
      int pct = (int)lroundf(w["remaining"] | 100.0f);
      if (pct < 0) pct = 0;
      if (pct > 100) pct = 100;
      qw.pct = (uint8_t)pct;
      if (pct < minPct) minPct = pct;
      wc++;
    }
    qa.windowCount = wc;
    qa.pct = (minPct == 101) ? 100 : (uint8_t)minPct;
    Serial.printf("  %-10s %3u%%  (%u windows)\n", qa.provider, qa.pct, wc);
    count++;
  }

  // Most constrained account first.
  for (int i = 1; i < count; i++) {
    QuotaAccount key = tmp[i];
    int j = i - 1;
    while (j >= 0 && tmp[j].pct > key.pct) {
      tmp[j + 1] = tmp[j];
      j--;
    }
    tmp[j + 1] = key;
  }

  memcpy(g_accounts, tmp, sizeof(QuotaAccount) * count);
  g_accountCount = count;
  return true;
}

// ---------------------------------------------------------------- clock
static int g_timeW = 0;
static int g_timeX = 0;
static char g_clockHhmm[8] = "";
static char g_clockSec[4] = "";
static char g_clockDate[24] = "";

static void drawClockString(const char* oldS, const char* newS, int x, int y,
                            uint8_t font, uint16_t color) {
  if (strcmp(oldS, newS) == 0) return;
  int oldLen = strlen(oldS);
  int newLen = strlen(newS);
  bool sameShape = oldLen > 0 && oldLen == newLen;
  if (sameShape) {
    for (int i = 0; i < newLen; i++) {
      char a[2] = {oldS[i], 0};
      char b[2] = {newS[i], 0};
      if (tft.textWidth(a, font) != tft.textWidth(b, font)) {
        sameShape = false;
        break;
      }
    }
  }
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(color, C_BG);
  if (!sameShape) {
    int oldW = oldLen ? tft.textWidth(oldS, font) : 0;
    int newW = tft.textWidth(newS, font);
    int w = oldW > newW ? oldW : newW;
    if (w > 0) tft.fillRect(x, y, w, tft.fontHeight(font), C_BG);
    tft.drawString(newS, x, y, font);
    return;
  }
  int cx = x;
  for (int i = 0; i < newLen; i++) {
    char b[2] = {newS[i], 0};
    if (newS[i] != oldS[i]) tft.drawString(b, cx, y, font);
    cx += tft.textWidth(b, font);
  }
}

static void drawClock(bool force) {
  time_t now = time(nullptr);
  if (now < 1600000000) return;

  struct tm t;
  localtime_r(&now, &t);

  char hhmm[8];
  snprintf(hhmm, sizeof(hhmm), "%02d:%02d", t.tm_hour, t.tm_min);
  char sec[4];
  snprintf(sec, sizeof(sec), "%02d", t.tm_sec);
  static const char* wd[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
  char date[20];
  snprintf(date, sizeof(date), "%s %02d/%02d", wd[t.tm_wday], t.tm_mon + 1, t.tm_mday);

  if (force) {
    g_timeW = tft.textWidth("00:00", 7);
    g_timeX = (SCREEN_W - g_timeW) / 2;
    tft.fillRect(0, 0, SCREEN_W, CLOCK_H, C_BG);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(C_TEXT, C_BG);
    tft.drawString(hhmm, g_timeX, 4, 7);
    tft.setTextColor(C_MUTED, C_BG);
    tft.drawString(sec, g_timeX + g_timeW + 6, 28, 4);
    tft.setTextDatum(TC_DATUM);
    tft.drawString(date, SCREEN_W / 2, 56, 2);
    tft.setTextDatum(TL_DATUM);
    copyStr(g_clockHhmm, sizeof(g_clockHhmm), hhmm);
    copyStr(g_clockSec, sizeof(g_clockSec), sec);
    copyStr(g_clockDate, sizeof(g_clockDate), date);
    return;
  }

  drawClockString(g_clockHhmm, hhmm, g_timeX, 4, 7, C_TEXT);
  copyStr(g_clockHhmm, sizeof(g_clockHhmm), hhmm);
  drawClockString(g_clockSec, sec, g_timeX + g_timeW + 6, 28, 4, C_MUTED);
  copyStr(g_clockSec, sizeof(g_clockSec), sec);

  if (strcmp(g_clockDate, date) != 0) {
    tft.fillRect(SCREEN_W / 2 - 70, 54, 140, 18, C_BG);
    tft.setTextDatum(TC_DATUM);
    tft.setTextColor(C_MUTED, C_BG);
    tft.drawString(date, SCREEN_W / 2, 56, 2);
    tft.setTextDatum(TL_DATUM);
    copyStr(g_clockDate, sizeof(g_clockDate), date);
  }
}

static void drawClockPlaceholder() {
  g_timeW = tft.textWidth("00:00", 7);
  g_timeX = (SCREEN_W - g_timeW) / 2;
  tft.fillRect(0, 0, SCREEN_W, CLOCK_H, C_BG);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(tft.color565(58, 70, 88), C_BG);
  tft.drawString("--:--", g_timeX, 4, 7);
  tft.setTextDatum(TC_DATUM);
  tft.setTextColor(C_MUTED, C_BG);
  tft.drawString("waiting NTP", SCREEN_W / 2, 56, 2);
  tft.setTextDatum(TL_DATUM);
  g_clockHhmm[0] = 0;
  g_clockSec[0] = 0;
  g_clockDate[0] = 0;
}

static void drawClockOrPlaceholder(bool force) {
  if (time(nullptr) < 1600000000) {
    if (force) drawClockPlaceholder();
    return;
  }
  drawClock(force);
}

static void clockTick() {
  drawClock(false);
}

// ---------------------------------------------------------------- footer / accounts
static void drawFooter() {
  if (g_screen != SCREEN_PLUGIN) return;
  if (strcmp(cfg.plugin, "clip") == 0) return;

  char left[28];
  if (g_apMode) {
    snprintf(left, sizeof(left), "AP 192.168.4.1");
  } else if (WiFi.status() == WL_CONNECTED) {
    snprintf(left, sizeof(left), "WiFi %d dBm", WiFi.RSSI());
  } else {
    snprintf(left, sizeof(left), "WiFi lost");
  }

  char right[28];
  if (g_quotaValid && g_lastFetchEpoch > 0) {
    struct tm t;
    localtime_r(&g_lastFetchEpoch, &t);
    snprintf(right, sizeof(right), "upd %02d:%02d", t.tm_hour, t.tm_min);
  } else if (g_quotaValid) {
    snprintf(right, sizeof(right), "updated");
  } else if (g_lastHttpCode > 0) {
    snprintf(right, sizeof(right), "HTTP %d", g_lastHttpCode);
  } else if (WiFi.status() == WL_CONNECTED) {
    snprintf(right, sizeof(right), "fetching...");
  } else {
    snprintf(right, sizeof(right), "no net");
  }

  if (strcmp(left, g_footerLeft) != 0) {
    tft.fillRect(8, FOOTER_Y - 2, 120, 12, C_BG);
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(C_MUTED, C_BG);
    tft.drawString(left, 8, FOOTER_Y, 1);
    copyStr(g_footerLeft, sizeof(g_footerLeft), left);
  }
  if (strcmp(right, g_footerRight) != 0) {
    tft.fillRect(128, FOOTER_Y - 2, SCREEN_W - 8 - 128, 12, C_BG);
    tft.setTextDatum(TR_DATUM);
    tft.setTextColor(C_MUTED, C_BG);
    tft.drawString(right, SCREEN_W - 8, FOOTER_Y, 1);
    tft.setTextDatum(TL_DATUM);
    copyStr(g_footerRight, sizeof(g_footerRight), right);
  }
}

static void drawQuotaPct(uint8_t pct, int y) {
  char pctTxt[8];
  snprintf(pctTxt, sizeof(pctTxt), "%u%%", (unsigned)pct);
  tft.fillRect(SCREEN_W - 8 - 66, y, 66, tft.fontHeight(4), C_BG);
  tft.setTextDatum(TR_DATUM);
  tft.setTextColor(pctColor(pct), C_BG);
  tft.drawString(pctTxt, SCREEN_W - 8, y, 4);
  tft.setTextDatum(TL_DATUM);
}

static void drawQuotaAmount(const char* amount, int wy) {
  tft.fillRect(SCREEN_W - 8 - 120, wy, 120, 10, C_BG);
  tft.setTextDatum(TR_DATUM);
  tft.setTextColor(C_TEXT, C_BG);
  tft.drawString(amount, SCREEN_W - 8, wy, 1);
  tft.setTextDatum(TL_DATUM);
}

static void drawQuotaBar(uint8_t pct, int wy) {
  int by = wy + 10;
  tft.fillRect(8, by, SCREEN_W - 16, 5, C_PANEL);
  int fillW = (SCREEN_W - 16) * (int)pct / 100;
  if (fillW > 0) tft.fillRect(8, by, fillW, 5, pctColor(pct));
}

static void drawAccount(const QuotaAccount& a, int y) {
  tft.fillRect(0, y, SCREEN_W, 60, C_BG);

  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(C_TEXT, C_BG);
  tft.drawString(a.provider, 8, y, 4);
  drawQuotaPct(a.pct, y);

  for (uint8_t i = 0; i < a.windowCount; i++) {
    const QuotaWindow& w = a.windows[i];
    int wy = y + 28 + (int)i * 17;

    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(C_MUTED, C_BG);
    tft.drawString(w.label, 8, wy, 1);
    drawQuotaAmount(w.amount, wy);
    drawQuotaBar(w.pct, wy);
  }
}

static QuotaAccount g_drawnAccounts[2];
static uint8_t g_drawnShown = 0;
static bool g_drawnReady = false;

static bool quotaStructureSame(uint8_t n) {
  if (!g_drawnReady || g_drawnShown != n) return false;
  for (uint8_t i = 0; i < n; i++) {
    const QuotaAccount& a = g_accounts[i];
    const QuotaAccount& b = g_drawnAccounts[i];
    if (strcmp(a.provider, b.provider) != 0 || a.windowCount != b.windowCount) return false;
    for (uint8_t j = 0; j < a.windowCount; j++) {
      if (strcmp(a.windows[j].label, b.windows[j].label) != 0) return false;
    }
  }
  return true;
}

static void renderQuotaArea(bool force) {
  if (force) {
    g_footerLeft[0] = 0;
    g_footerRight[0] = 0;
  }
  bool hasData = g_quotaValid && g_accountCount > 0;

  if (!hasData) {
    if (force || g_drawnReady) {
      tft.fillRect(0, 73, SCREEN_W, 208 - 73, C_BG);
      tft.drawFastHLine(0, DIV_Y, SCREEN_W, C_LINE);
      tft.setTextDatum(MC_DATUM);
      tft.setTextColor(C_MUTED, C_BG);
      tft.drawString("Loading quota...", SCREEN_W / 2, 142, 2);
      tft.setTextDatum(TL_DATUM);
      g_drawnReady = false;
      g_drawnShown = 0;
    }
    drawFooter();
    return;
  }

  uint8_t n = g_accountCount > 2 ? 2 : g_accountCount;
  if (force || !quotaStructureSame(n)) {
    tft.fillRect(0, 73, SCREEN_W, 208 - 73, C_BG);
    tft.drawFastHLine(0, DIV_Y, SCREEN_W, C_LINE);
    int y = (n == 1) ? 112 : 82;
    for (uint8_t i = 0; i < n; i++) {
      drawAccount(g_accounts[i], y);
      y += 64;
    }
    for (uint8_t i = 0; i < n; i++) g_drawnAccounts[i] = g_accounts[i];
    g_drawnShown = n;
    g_drawnReady = true;
  } else {
    int y = (n == 1) ? 112 : 82;
    for (uint8_t i = 0; i < n; i++) {
      const QuotaAccount& a = g_accounts[i];
      const QuotaAccount& b = g_drawnAccounts[i];
      if (a.pct != b.pct) drawQuotaPct(a.pct, y);
      for (uint8_t j = 0; j < a.windowCount && j < 2; j++) {
        int wy = y + 28 + (int)j * 17;
        if (strcmp(a.windows[j].amount, b.windows[j].amount) != 0)
          drawQuotaAmount(a.windows[j].amount, wy);
        if (a.windows[j].pct != b.windows[j].pct)
          drawQuotaBar(a.windows[j].pct, wy);
      }
      g_drawnAccounts[i] = a;
      y += 64;
    }
  }
  drawFooter();
}

// ---------------------------------------------------------------- plugins
struct PluginDef {
  const char* id;
  const char* name;
  void (*enter)();
  void (*tick)(uint32_t);
  void (*quotaUpdated)();
};

static const PluginDef* g_active = nullptr;

static void pluginBothEnter() {
  tft.fillScreen(C_BG);
  drawClockOrPlaceholder(true);
  renderQuotaArea(true);
}
static void pluginBothTick(uint32_t) { clockTick(); }
static void pluginBothQuota() { renderQuotaArea(false); }

static void pluginClipEnter();
static void pluginClipTick(uint32_t);
static void pluginClipQuota();

static const PluginDef PLUGINS[] = {
  {"both", "时钟 + 额度", pluginBothEnter, pluginBothTick, pluginBothQuota},
  {"clip", "CLI Proxy",  pluginClipEnter, pluginClipTick, pluginClipQuota},
};
static const uint8_t PLUGIN_COUNT = sizeof(PLUGINS) / sizeof(PLUGINS[0]);

static const PluginDef* findPlugin(const char* id) {
  if (!id) return nullptr;
  for (uint8_t i = 0; i < PLUGIN_COUNT; i++) {
    if (strcmp(PLUGINS[i].id, id) == 0) return &PLUGINS[i];
  }
  return nullptr;
}

static void activatePlugin(const char* id) {
  const PluginDef* p = findPlugin(id);
  if (!p) p = &PLUGINS[0];
  g_active = p;
  g_screen = SCREEN_PLUGIN;
  tft.fillScreen(C_BG);
  p->enter();
}

// ---------------------------------------------------------------- brightness / time
static uint8_t g_appliedLevel = 255;
static uint32_t g_lastBrightnessMs = 0;

static bool isNightNow() {
  time_t now = time(nullptr);
  if (now < 1600000000) return false;
  struct tm t;
  localtime_r(&now, &t);
  uint8_t h = t.tm_hour;
  if (cfg.nightStart == cfg.nightEnd) return false;
  if (cfg.nightStart < cfg.nightEnd) return h >= cfg.nightStart && h < cfg.nightEnd;
  return h >= cfg.nightStart || h < cfg.nightEnd;
}

static uint8_t currentLevel() {
  return isNightNow() ? cfg.nightBrightness : cfg.brightness;
}

static void applyBrightness(bool force) {
  if (g_screen == SCREEN_OTA) return;
  uint8_t level = currentLevel();
  if (!force && level == g_appliedLevel) return;
  g_appliedLevel = level;
  int duty = 255 - (int)level * 255 / 100;
  analogWrite(5, duty);
}

// ---------------------------------------------------------------- wifi
static uint32_t g_bootMs = 0;
static uint32_t g_lastWifiTry = 0;
static uint32_t g_lastConnectedMs = 0;
static uint32_t g_wifiReconnectAt = 0;
static uint32_t g_rebootAt = 0;
static bool g_staConnected = false;

static void showSetupScreen() {
  g_screen = SCREEN_SETUP;
  tft.fillScreen(C_BG);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(C_TEXT, C_BG);
  tft.drawString("WiFi SETUP", SCREEN_W / 2, 54, 4);
  tft.setTextColor(C_GREEN, C_BG);
  tft.drawString("ZWIOO-Setup", SCREEN_W / 2, 100, 2);
  tft.setTextColor(C_TEXT, C_BG);
  tft.drawString("http://192.168.4.1", SCREEN_W / 2, 128, 2);
  tft.setTextColor(C_MUTED, C_BG);
  tft.drawString("open in browser", SCREEN_W / 2, 164, 1);
  tft.drawString("STA retrying...", SCREEN_W / 2, 184, 1);
  tft.setTextDatum(TL_DATUM);
}

static void showOtaScreen() {
  g_screen = SCREEN_OTA;
  tft.fillScreen(C_BG);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(C_TEXT, C_BG);
  tft.drawString("OTA UPDATE", SCREEN_W / 2, 78, 4);
  tft.setTextColor(C_MUTED, C_BG);
  tft.drawString("uploading firmware...", SCREEN_W / 2, 130, 2);
  tft.drawString("do not unplug", SCREEN_W / 2, 156, 1);
  tft.setTextDatum(TL_DATUM);
}

static void connectWifiNow() {
  WiFi.disconnect();
  delay(80);
  WiFi.begin(cfg.wifiSsid, cfg.wifiPass);
  g_lastWifiTry = millis();
  g_bootMs = millis();
  g_lastConnectedMs = 0;  // give the new settings 20 s before the fallback AP
}

static void startAP() {
  if (g_apMode) return;
  g_apMode = true;
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP("ZWIOO-Setup");
  Serial.printf("AP: ZWIOO-Setup at %s\n", WiFi.softAPIP().toString().c_str());
  if (g_screen == SCREEN_PLUGIN) showSetupScreen();
}

static void stopAP() {
  if (!g_apMode) return;
  g_apMode = false;
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
}

static void wifiTick() {
  bool conn = (WiFi.status() == WL_CONNECTED);

  if (conn) {
    g_lastConnectedMs = millis();
    if (!g_staConnected) {
      g_staConnected = true;
      Serial.printf("wifi: connected %s heap=%u\n", WiFi.localIP().toString().c_str(), ESP.getFreeHeap());
      if (g_apMode) stopAP();
      g_nextFetchMs = 0;
      g_clipNextMs = 0;
      if (g_screen == SCREEN_SETUP) activatePlugin(cfg.plugin);
      else if (g_screen == SCREEN_PLUGIN) drawFooter();
    }
    return;
  }

  g_staConnected = false;
  uint32_t offline = g_lastConnectedMs ? (millis() - g_lastConnectedMs) : (millis() - g_bootMs);
  uint32_t threshold = g_lastConnectedMs ? 60000UL : 20000UL;

  if (!g_apMode && offline > threshold) startAP();

  uint32_t retryMs = g_apMode ? 30000UL : 12000UL;
  if (millis() - g_lastWifiTry > retryMs) {
    g_lastWifiTry = millis();
    WiFi.begin(cfg.wifiSsid, cfg.wifiPass);
  }
}

// ---------------------------------------------------------------- quota fetch
static void notifyQuotaUpdated() {
  if (g_screen == SCREEN_PLUGIN && g_active && g_active->quotaUpdated) g_active->quotaUpdated();
}

static bool sameClockMinute(time_t a, time_t b) {
  if (a == 0 || b == 0) return a == b;
  struct tm ta, tb;
  localtime_r(&a, &ta);
  localtime_r(&b, &tb);
  return ta.tm_hour == tb.tm_hour && ta.tm_min == tb.tm_min;
}

static void fetchQuota() {
  if (WiFi.status() != WL_CONNECTED) return;

  WiFiClient client;
  HTTPClient http;
  http.setTimeout(6000);
  http.setUserAgent("ZWIOO-Quota/1.2");

  if (!http.begin(client, cfg.magpieUrl)) {
    g_lastHttpCode = -100;
    Serial.println("quota: http.begin failed");
    drawFooter();
    return;
  }
  http.addHeader("Authorization", String("Bearer ") + cfg.magpieKey);

  int code = http.GET();
  g_lastHttpCode = code;
  if (code == 200) {
    String body = http.getString();
    http.end();
    QuotaAccount oldAcc[4];
    uint8_t oldCount = g_accountCount;
    bool oldValid = g_quotaValid;
    time_t oldEpoch = g_lastFetchEpoch;
    memcpy(oldAcc, g_accounts, sizeof(oldAcc));
    if (parseQuota(body)) {
      g_quotaValid = true;
      time_t now = time(nullptr);
      g_lastFetchEpoch = (now > 1600000000) ? now : 0;
      bool changed = !oldValid || oldCount != g_accountCount ||
                     (g_accountCount && memcmp(oldAcc, g_accounts, sizeof(QuotaAccount) * g_accountCount) != 0);
      if (changed) notifyQuotaUpdated();
      if (changed || !sameClockMinute(oldEpoch, g_lastFetchEpoch)) drawFooter();
      Serial.printf("quota ok: %u accounts%s, %u bytes, heap=%u\n",
                    (unsigned)g_accountCount, changed ? "" : " (unchanged)",
                    (unsigned)body.length(), ESP.getFreeHeap());
    } else {
      drawFooter();
    }
  } else {
    http.end();
    Serial.printf("quota: HTTP %d\n", code);
    drawFooter();
  }
}

// ---------------------------------------------------------------- cli proxy quota (NAS bridge)
enum ClipError { CLIP_OK = 0, CLIP_NO_KEY, CLIP_NET, CLIP_AUTH, CLIP_DATA };

struct ClipWindow {
  char label[6];
  uint8_t used;
  uint8_t remaining;
};

struct ClipAccount {
  char name[20];
  char plan[10];
  uint8_t windowCount;
  ClipWindow windows[2];
  bool failed;
};

static ClipAccount g_clipAccounts[3];
static uint8_t g_clipCount = 0;
static bool g_clipValid = false;
static uint8_t g_clipError = CLIP_NO_KEY;
static char g_clipErrMsg[40] = "";
static time_t g_clipLastEpoch = 0;

static const char* clipErrorText() {
  if (g_clipErrMsg[0]) return g_clipErrMsg;
  switch (g_clipError) {
    case CLIP_OK: return "";
    case CLIP_NO_KEY: return "not configured";
    case CLIP_NET: return "bridge offline";
    case CLIP_AUTH: return "auth failed";
    case CLIP_DATA: return "no codex quota";
    default: return "error";
  }
}

static uint8_t clipLowest(const ClipAccount& a) {
  if (a.failed || a.windowCount == 0) return 0;
  uint8_t minPct = 100;
  for (uint8_t i = 0; i < a.windowCount; i++) {
    if (a.windows[i].remaining < minPct) minPct = a.windows[i].remaining;
  }
  return minPct;
}

static void fetchClip() {
  String base = cfg.clipUrl;
  while (base.endsWith("/")) base.remove(base.length() - 1);
  if (!base.startsWith("http://") && !base.startsWith("https://")) {
    g_clipError = CLIP_NET;
    copyStr(g_clipErrMsg, sizeof(g_clipErrMsg), "bad bridge URL");
    return;
  }

  String url = base + "/quota.json";
  WiFiClient client;
  HTTPClient http;
  http.setTimeout(6000);
  http.setUserAgent("ZWIOO-Clip/1.0");
  if (!http.begin(client, url)) {
    g_clipError = CLIP_NET;
    copyStr(g_clipErrMsg, sizeof(g_clipErrMsg), "bridge offline");
    return;
  }
  int code = http.GET();
  if (code != 200) {
    http.end();
    g_clipError = CLIP_NET;
    snprintf(g_clipErrMsg, sizeof(g_clipErrMsg), "bridge HTTP %d", code);
    Serial.printf("clip: bridge HTTP %d\n", code);
    return;
  }
  String body = http.getString();
  http.end();

  JsonDocument filter;
  filter["ok"] = true;
  filter["error"] = true;
  filter["updated"] = true;
  filter["accounts"][0]["name"] = true;
  filter["accounts"][0]["plan"] = true;
  filter["accounts"][0]["failed"] = true;
  filter["accounts"][0]["windows"][0]["label"] = true;
  filter["accounts"][0]["windows"][0]["used"] = true;
  filter["accounts"][0]["windows"][0]["remaining"] = true;

  JsonDocument doc;
  if (deserializeJson(doc, body, DeserializationOption::Filter(filter))) {
    g_clipError = CLIP_DATA;
    copyStr(g_clipErrMsg, sizeof(g_clipErrMsg), "bad bridge json");
    return;
  }

  const char* err = doc["error"].as<const char*>();
  copyStr(g_clipErrMsg, sizeof(g_clipErrMsg), err ? err : "");

  bool ok = doc["ok"] | false;
  if (!ok) {
    g_clipValid = false;
    g_clipCount = 0;
    if (err && strstr(err, "not configured")) g_clipError = CLIP_NO_KEY;
    else if (err && strstr(err, "auth")) g_clipError = CLIP_AUTH;
    else if (err && strstr(err, "no codex")) g_clipError = CLIP_DATA;
    else g_clipError = CLIP_NET;
    return;
  }

  ClipAccount tmp[3];
  memset(tmp, 0, sizeof(tmp));
  uint8_t count = 0;
  for (JsonObject a : doc["accounts"].as<JsonArray>()) {
    if (count >= 3) break;
    ClipAccount& ca = tmp[count];
    copyAscii(ca.name, sizeof(ca.name), a["name"] | "", "codex");
    copyAscii(ca.plan, sizeof(ca.plan), a["plan"] | "", "");
    ca.failed = a["failed"] | false;
    ca.windowCount = 0;
    for (JsonObject w : a["windows"].as<JsonArray>()) {
      if (ca.windowCount >= 2) break;
      ClipWindow& cw = ca.windows[ca.windowCount];
      copyAscii(cw.label, sizeof(cw.label), w["label"] | "", "quota");
      int used = w["used"] | 0;
      int rem = w["remaining"] | 100;
      cw.used = (uint8_t)constrain(used, 0, 100);
      cw.remaining = (uint8_t)constrain(rem, 0, 100);
      ca.windowCount++;
    }
    if (ca.windowCount == 0) ca.failed = true;
    count++;
  }

  for (int i = 1; i < count; i++) {
    ClipAccount key = tmp[i];
    int j = i - 1;
    while (j >= 0) {
      int a1 = tmp[j].failed ? 1000 : clipLowest(tmp[j]);
      int a2 = key.failed ? 1000 : clipLowest(key);
      if (a1 <= a2) break;
      tmp[j + 1] = tmp[j];
      j--;
    }
    tmp[j + 1] = key;
  }

  memcpy(g_clipAccounts, tmp, sizeof(ClipAccount) * count);
  g_clipCount = count;
  g_clipValid = count > 0;
  g_clipError = g_clipValid ? CLIP_OK : CLIP_DATA;
  if (!g_clipValid && !g_clipErrMsg[0]) copyStr(g_clipErrMsg, sizeof(g_clipErrMsg), "no codex quota");

  time_t upd = (time_t)(doc["updated"] | 0);
  if (upd > 1600000000) g_clipLastEpoch = upd;
  else {
    time_t now = time(nullptr);
    g_clipLastEpoch = now > 1600000000 ? now : 0;
  }
  Serial.printf("clip: %u accounts, ok=%d\n", (unsigned)count, g_clipValid ? 1 : 0);
}

static uint16_t clipStatusColor() {
  if (g_clipError == CLIP_OK) return g_clipValid ? C_GREEN : C_AMBER;
  if (g_clipValid) return C_AMBER;
  return g_clipError == CLIP_NO_KEY ? C_AMBER : C_RED;
}

static const char* clipShortError() {
  switch (g_clipError) {
    case CLIP_NO_KEY: return "SET MANAGEMENT KEY";
    case CLIP_NET:    return "BRIDGE OFFLINE";
    case CLIP_AUTH:   return "AUTH FAILED";
    case CLIP_DATA:   return "NO QUOTA DATA";
    default:          return "WAITING";
  }
}

static void clipClockText(char* out, size_t cap) {
  if (g_clipLastEpoch > 0) {
    struct tm t;
    localtime_r(&g_clipLastEpoch, &t);
    snprintf(out, cap, "%02d:%02d", t.tm_hour, t.tm_min);
  } else {
    snprintf(out, cap, "--:--");
  }
}

static void drawClipClock() {
  tft.fillRect(170, 2, SCREEN_W - 170, 28, C_BG);
  char upd[8];
  clipClockText(upd, sizeof(upd));
  tft.drawCircle(182, 17, 6, C_MUTED);
  tft.drawLine(182, 17, 182, 13, C_MUTED);
  tft.drawLine(182, 17, 185, 18, C_MUTED);
  tft.setTextDatum(TR_DATUM);
  tft.setTextColor(C_MUTED, C_BG);
  tft.drawString(upd, SCREEN_W - 8, 8, 2);
  tft.setTextDatum(TL_DATUM);
}

static void drawClipHeader() {
  tft.fillRect(0, 0, SCREEN_W, 40, C_BG);
  tft.fillCircle(11, 16, 4, clipStatusColor());

  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(C_GREEN, C_BG);
  tft.drawString("CLI ", 22, 1, 4);
  tft.setTextColor(C_TEXT, C_BG);
  tft.drawString("PROXY", 22 + tft.textWidth("CLI ", 4), 1, 4);

  drawClipClock();

  char sub[36];
  uint16_t subColor = C_MUTED;
  if (g_clipError != CLIP_OK) {
    copyStr(sub, sizeof(sub), clipShortError());
    subColor = clipStatusColor();
  } else if (!g_clipValid || g_clipCount == 0) {
    copyStr(sub, sizeof(sub), "WAITING FOR QUOTA");
    subColor = C_AMBER;
  } else {
    uint8_t low = 100;
    for (uint8_t i = 0; i < g_clipCount; i++) {
      if (g_clipAccounts[i].failed) continue;
      uint8_t l = clipLowest(g_clipAccounts[i]);
      if (l < low) low = l;
    }
    snprintf(sub, sizeof(sub), "%u ACCOUNT%s | LOW %u%%",
             (unsigned)g_clipCount, g_clipCount == 1 ? "" : "S", (unsigned)low);
  }
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(subColor, C_BG);
  tft.drawString(sub, 22, 29, 1);
  tft.drawFastHLine(0, 40, SCREEN_W, C_LINE);
}

static void drawClipFooter() {
  tft.drawFastHLine(0, 221, SCREEN_W, C_LINE);

  bool conn = WiFi.status() == WL_CONNECTED;
  int rssi = conn ? WiFi.RSSI() : -127;
  uint8_t bars = 0;
  if (rssi > -85) bars = 1;
  if (rssi > -75) bars = 2;
  if (rssi > -65) bars = 3;
  if (rssi > -55) bars = 4;
  uint16_t sig = bars >= 3 ? C_GREEN : (bars == 2 ? C_AMBER : C_RED);
  for (uint8_t i = 0; i < 4; i++) {
    int h = 3 + i * 2;
    tft.fillRect(8 + i * 5, 233 - h, 3, h, i < bars ? sig : C_LINE);
  }

  char left[20];
  if (g_apMode) snprintf(left, sizeof(left), "AP MODE");
  else if (conn) snprintf(left, sizeof(left), "%d dBm", rssi);
  else snprintf(left, sizeof(left), "NO WIFI");
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(C_MUTED, C_BG);
  tft.drawString(left, 32, 226, 1);

  char right[20];
  snprintf(right, sizeof(right), "EVERY %uM", (unsigned)((cfg.clipRefreshSec + 30) / 60));
  tft.setTextDatum(TR_DATUM);
  tft.drawString(right, SCREEN_W - 8, 226, 1);
  tft.setTextDatum(TL_DATUM);
}

static void drawClipRing(int cx, int cy, int r, int ir, uint8_t pct, uint8_t font) {
  tft.drawArc(cx, cy, r, ir, 0, 360, C_LINE, C_PANEL, true);
  uint16_t col = pctColor(pct);
  if (pct >= 100) {
    tft.drawArc(cx, cy, r, ir, 0, 360, col, C_PANEL, true);
  } else if (pct > 0) {
    uint32_t sweep = (uint32_t)pct * 36 / 10;
    uint32_t start = 180;
    uint32_t end = start + sweep;
    if (end <= 360) {
      tft.drawArc(cx, cy, r, ir, start, end, col, C_PANEL, true);
    } else {
      tft.drawArc(cx, cy, r, ir, start, 360, col, C_PANEL, true);
      tft.drawArc(cx, cy, r, ir, 0, end - 360, col, C_PANEL, true);
    }
  }

  char pctTxt[6];
  snprintf(pctTxt, sizeof(pctTxt), "%u%%", (unsigned)pct);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(col, C_PANEL);
  tft.drawString(pctTxt, cx, cy - 1, font);
  tft.setTextDatum(TL_DATUM);
}

static void drawClipName(const ClipAccount& a, int x, int nameY, int maxW,
                         uint8_t font, int pillY, int pillH) {
  char name[20];
  copyStr(name, sizeof(name), a.name);
  while (name[0] && tft.textWidth(name, font) > maxW) name[strlen(name) - 1] = 0;

  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(C_TEXT, C_PANEL);
  tft.drawString(name, x, nameY, font);

  char plan[12];
  copyStr(plan, sizeof(plan), a.plan);
  for (size_t i = 0; plan[i]; i++) {
    if (plan[i] >= 'a' && plan[i] <= 'z') plan[i] -= 32;
  }
  if (!plan[0]) copyStr(plan, sizeof(plan), "CODEX");

  int pw = tft.textWidth(plan, 1) + 10;
  tft.fillRoundRect(x, pillY, pw, pillH, pillH / 2, C_LINE);
  tft.setTextColor(C_MUTED, C_LINE);
  tft.drawString(plan, x + 5, pillY + (pillH - 8) / 2, 1);
}

static void drawClipAccount(const ClipAccount& a, int y, uint8_t layout) {
  int h = layout == 0 ? 86 : (layout == 1 ? 56 : 168);
  uint16_t accent = a.failed ? C_RED : pctColor(clipLowest(a));
  tft.fillRoundRect(4, y, SCREEN_W - 8, h, 10, C_PANEL);
  int accentInset = layout == 1 ? 10 : 14;
  tft.fillRoundRect(4, y + accentInset, 4, h - accentInset * 2, 2, accent);

  if (layout == 2) {
    drawClipName(a, 14, y + 14, SCREEN_W - 28, 4, y + 48, 18);
  } else if (layout == 1) {
    drawClipName(a, 14, y + 8, 118, 2, y + 26, 12);
  } else {
    drawClipName(a, 14, y + 11, 104, 2, y + 30, 13);
  }

  if (a.failed) {
    tft.setTextDatum(TR_DATUM);
    tft.setTextColor(C_RED, C_PANEL);
    tft.drawString("READ", SCREEN_W - 12, y + 20, 2);
    tft.drawString("FAILED", SCREEN_W - 12, y + 38, 2);
    tft.setTextDatum(TL_DATUM);
    return;
  }

  int cx1, cx2, cy, r, ir;
  uint8_t font;
  if (layout == 2) {
    r = 38; ir = 30; cy = y + 110; font = 4;
    cx1 = 80; cx2 = 160;
  } else if (layout == 1) {
    r = 18; ir = 13; cy = y + 28; font = 1;
    cx1 = 158; cx2 = 207;
  } else {
    r = 26; ir = 19; cy = y + 47; font = 2;
    cx1 = 151; cx2 = 207;
  }

  for (uint8_t i = 0; i < a.windowCount && i < 2; i++) {
    int cx = i == 0 ? cx1 : cx2;
    tft.setTextDatum(TC_DATUM);
    tft.setTextColor(C_MUTED, C_PANEL);
    tft.drawString(a.windows[i].label, cx, cy - r - 10, 1);
    drawClipRing(cx, cy, r, ir, a.windows[i].remaining, font);
  }
}

static void drawClipEmpty() {
  tft.drawArc(120, 112, 32, 28, 0, 360, C_LINE, C_BG, true);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(C_AMBER, C_BG);
  tft.drawString("!", 120, 110, 4);

  const char* title = "WAITING FOR QUOTA";
  if (g_clipError == CLIP_NO_KEY) title = "WAITING FOR KEY";
  tft.setTextColor(C_TEXT, C_BG);
  tft.drawString(title, 120, 170, 2);

  const char* msg = "SYNCING FROM NAS BRIDGE";
  if (g_clipError == CLIP_NO_KEY) msg = "SET MANAGEMENT KEY ON NAS";
  else if (g_clipError == CLIP_NET) msg = "BRIDGE OFFLINE - CHECK NAS";
  else if (g_clipError == CLIP_AUTH) msg = "AUTH FAILED / IP BANNED";
  else if (g_clipError == CLIP_DATA) msg = "NO CODEX QUOTA DATA";
  tft.setTextColor(C_MUTED, C_BG);
  tft.drawString(msg, 120, 188, 1);

  char host[32];
  const char* p = strstr(cfg.clipUrl, "://");
  p = p ? p + 3 : cfg.clipUrl;
  size_t n = 0;
  while (*p && *p != '/' && n + 1 < sizeof(host)) host[n++] = *p++;
  host[n] = 0;
  if (host[0]) {
    tft.setTextColor(C_GREEN, C_BG);
    tft.drawString(host, 120, 201, 1);
  }
  tft.setTextDatum(TL_DATUM);
}

static void renderClipScreen() {
  tft.fillScreen(C_BG);
  drawClipHeader();

  if (!g_clipValid || g_clipCount == 0) {
    drawClipEmpty();
  } else if (g_clipCount == 1) {
    drawClipAccount(g_clipAccounts[0], 46, 2);
  } else if (g_clipCount == 2) {
    drawClipAccount(g_clipAccounts[0], 42, 0);
    drawClipAccount(g_clipAccounts[1], 132, 0);
  } else {
    drawClipAccount(g_clipAccounts[0], 42, 1);
    drawClipAccount(g_clipAccounts[1], 102, 1);
    drawClipAccount(g_clipAccounts[2], 162, 1);
  }
  drawClipFooter();
}

static void pluginClipEnter() { renderClipScreen(); }
static void pluginClipTick(uint32_t) {}
static void pluginClipQuota() {}

// ---------------------------------------------------------------- web
static bool checkAuthSilent() {
  if (cfg.adminPass[0] == 0) return true;
  return server.authenticate("admin", cfg.adminPass);
}

static bool requireAuth() {
  if (checkAuthSilent()) return true;
  server.requestAuthentication(BASIC_AUTH, "ZWIOO", "Login required");
  return false;
}

static void handleRoot() {
  if (!requireAuth()) return;
  server.sendHeader("Cache-Control", "no-store, max-age=0");
  server.sendHeader("Pragma", "no-cache");
  server.send_P(200, "text/html; charset=utf-8", INDEX_HTML);
}

static void handleStatus() {
  if (!requireAuth()) return;

  JsonDocument doc;
  doc["fw"] = FW_VERSION;
  bool conn = (WiFi.status() == WL_CONNECTED);
  doc["ip"] = conn ? WiFi.localIP().toString() : (g_apMode ? WiFi.softAPIP().toString() : String(""));
  doc["ap"] = g_apMode;
  doc["ssid"] = cfg.wifiSsid;
  doc["rssi"] = conn ? WiFi.RSSI() : 0;
  doc["heap"] = ESP.getFreeHeap();
  doc["uptime"] = millis() / 1000;
  doc["plugin"] = cfg.plugin;
  doc["brightness"] = cfg.brightness;
  doc["night"] = isNightNow();
  doc["level"] = currentLevel();
  doc["screen"] = g_screen == SCREEN_SETUP ? "setup" : (g_screen == SCREEN_OTA ? "ota" : "plugin");

  JsonObject q = doc["quota"].to<JsonObject>();
  q["ok"] = g_quotaValid;
  q["age"] = (g_lastFetchEpoch > 0 && time(nullptr) > 1600000000)
                 ? (long)(time(nullptr) - g_lastFetchEpoch)
                 : -1;
  char last[8] = "";
  if (g_lastFetchEpoch > 0) {
    struct tm t;
    localtime_r(&g_lastFetchEpoch, &t);
    snprintf(last, sizeof(last), "%02d:%02d", t.tm_hour, t.tm_min);
  }
  q["last"] = last;

  JsonArray arr = q["accounts"].to<JsonArray>();
  uint8_t n = g_accountCount > 4 ? 4 : g_accountCount;
  for (uint8_t i = 0; i < n; i++) {
    const QuotaAccount& a = g_accounts[i];
    JsonObject o = arr.add<JsonObject>();
    o["p"] = a.provider;
    o["pct"] = a.pct;
    JsonArray ws = o["w"].to<JsonArray>();
    for (uint8_t j = 0; j < a.windowCount; j++) {
      JsonObject w = ws.add<JsonObject>();
      w["l"] = a.windows[j].label;
      w["a"] = a.windows[j].amount;
      w["p"] = a.windows[j].pct;
    }
  }

  JsonObject c = doc["clip"].to<JsonObject>();
  c["configured"] = cfg.clipUrl[0] != 0;
  c["ok"] = g_clipValid;
  c["error"] = clipErrorText();
  c["age"] = (g_clipLastEpoch > 0 && time(nullptr) > 1600000000)
                 ? (long)(time(nullptr) - g_clipLastEpoch)
                 : -1;
  char clast[8] = "";
  if (g_clipLastEpoch > 0) {
    struct tm t;
    localtime_r(&g_clipLastEpoch, &t);
    snprintf(clast, sizeof(clast), "%02d:%02d", t.tm_hour, t.tm_min);
  }
  c["last"] = clast;
  JsonArray carr = c["accounts"].to<JsonArray>();
  for (uint8_t i = 0; i < g_clipCount && i < 3; i++) {
    const ClipAccount& a = g_clipAccounts[i];
    JsonObject o = carr.add<JsonObject>();
    o["n"] = a.name;
    o["plan"] = a.plan;
    o["failed"] = a.failed;
    JsonArray ws = o["w"].to<JsonArray>();
    for (uint8_t j = 0; j < a.windowCount; j++) {
      JsonObject w = ws.add<JsonObject>();
      w["l"] = a.windows[j].label;
      w["u"] = a.windows[j].used;
      w["r"] = a.windows[j].remaining;
    }
  }

  String out;
  serializeJson(doc, out);
  server.send(200, "application/json", out);
}

static void handlePlugins() {
  if (!requireAuth()) return;
  JsonDocument doc;
  JsonArray arr = doc["plugins"].to<JsonArray>();
  for (uint8_t i = 0; i < PLUGIN_COUNT; i++) {
    JsonObject o = arr.add<JsonObject>();
    o["id"] = PLUGINS[i].id;
    o["name"] = PLUGINS[i].name;
  }
  String out;
  serializeJson(doc, out);
  server.send(200, "application/json", out);
}

static void handleGetConfig() {
  if (!requireAuth()) return;
  JsonDocument doc;
  doc["plugin"] = cfg.plugin;
  doc["brightness"] = cfg.brightness;
  doc["nightBrightness"] = cfg.nightBrightness;
  doc["nightStart"] = cfg.nightStart;
  doc["nightEnd"] = cfg.nightEnd;
  doc["refreshSec"] = cfg.refreshSec;
  doc["wifiSsid"] = cfg.wifiSsid;
  doc["wifiPassSet"] = cfg.wifiPass[0] != 0;
  doc["magpieUrl"] = cfg.magpieUrl;
  doc["keySet"] = cfg.magpieKey[0] != 0;
  doc["adminSet"] = cfg.adminPass[0] != 0;
  doc["clipUrl"] = cfg.clipUrl;
  doc["clipRefreshSec"] = cfg.clipRefreshSec;
  String out;
  serializeJson(doc, out);
  server.send(200, "application/json", out);
}

static void handlePostConfig() {
  if (!requireAuth()) return;
  if (!server.hasArg("plain")) {
    server.send(400, "application/json", "{\"error\":\"missing body\"}");
    return;
  }

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, server.arg("plain"));
  if (err) {
    server.send(400, "application/json", "{\"error\":\"bad json\"}");
    return;
  }

  bool wifiChanged = false;
  bool pluginChanged = false;

  const char* plugin = doc["plugin"].as<const char*>();
  if (plugin && plugin[0] && findPlugin(plugin)) {
    copyStr(cfg.plugin, sizeof(cfg.plugin), plugin);
    pluginChanged = true;
  }

  if (doc["brightness"].is<int>())
    cfg.brightness = constrain(doc["brightness"].as<int>(), 0, 100);
  if (doc["nightBrightness"].is<int>())
    cfg.nightBrightness = constrain(doc["nightBrightness"].as<int>(), 0, 100);
  if (doc["nightStart"].is<int>())
    cfg.nightStart = constrain(doc["nightStart"].as<int>(), 0, 23);
  if (doc["nightEnd"].is<int>())
    cfg.nightEnd = constrain(doc["nightEnd"].as<int>(), 0, 23);
  if (doc["refreshSec"].is<int>())
    cfg.refreshSec = constrain(doc["refreshSec"].as<int>(), 15, 3600);

  const char* ssid = doc["wifiSsid"].as<const char*>();
  if (ssid && ssid[0] && strcmp(ssid, cfg.wifiSsid) != 0) {
    copyStr(cfg.wifiSsid, sizeof(cfg.wifiSsid), ssid);
    wifiChanged = true;
  }
  const char* pass = doc["wifiPass"].as<const char*>();
  if (pass && pass[0]) {
    copyStr(cfg.wifiPass, sizeof(cfg.wifiPass), pass);
    wifiChanged = true;
  }

  const char* url = doc["magpieUrl"].as<const char*>();
  if (url && url[0]) copyStr(cfg.magpieUrl, sizeof(cfg.magpieUrl), url);
  const char* key = doc["magpieKey"].as<const char*>();
  if (key && key[0]) copyStr(cfg.magpieKey, sizeof(cfg.magpieKey), key);

  const char* ap = doc["adminPass"].as<const char*>();
  if (ap && ap[0]) copyStr(cfg.adminPass, sizeof(cfg.adminPass), ap);
  if (doc["clearAdmin"] | false) cfg.adminPass[0] = 0;

  bool clipChanged = false;
  const char* curl = doc["clipUrl"].as<const char*>();
  if (curl && curl[0] && strcmp(curl, cfg.clipUrl) != 0) {
    copyStr(cfg.clipUrl, sizeof(cfg.clipUrl), curl);
    clipChanged = true;
  }
  if (doc["clipRefreshSec"].is<int>())
    cfg.clipRefreshSec = constrain(doc["clipRefreshSec"].as<int>(), 60, 3600);

  saveConfig();
  applyBrightness(true);
  g_nextFetchMs = 0;

  if (pluginChanged && g_screen == SCREEN_PLUGIN) activatePlugin(cfg.plugin);
  if (clipChanged) {
    g_clipNextMs = 0;
    g_clipValid = false;
    g_clipCount = 0;
    g_clipError = CLIP_OK;
    if (g_active && strcmp(g_active->id, "clip") == 0) renderClipScreen();
  }
  if (wifiChanged) g_wifiReconnectAt = millis() + 400;

  server.send(200, "application/json", wifiChanged ? "{\"ok\":true,\"reconnect\":true}" : "{\"ok\":true}");
}

static void handleRefresh() {
  if (!requireAuth()) return;
  g_nextFetchMs = 0;
  server.send(200, "application/json", "{\"ok\":true}");
}

static void handleReboot() {
  if (!requireAuth()) return;
  server.send(200, "application/json", "{\"ok\":true}");
  g_rebootAt = millis() + 400;
}

static void handleReset() {
  if (!requireAuth()) return;
  configDefaults(cfg);
  saveConfig();
  server.send(200, "application/json", "{\"ok\":true}");
  g_rebootAt = millis() + 400;
}

static bool g_otaAuthOk = false;

static void handleOtaUpload() {
  HTTPUpload& up = server.upload();

  if (up.status == UPLOAD_FILE_START) {
    g_otaAuthOk = checkAuthSilent();
    if (!g_otaAuthOk) return;
    Serial.printf("OTA start: %s (%u bytes)\n", up.filename.c_str(), (unsigned)up.totalSize);
    showOtaScreen();
    uint32_t maxSketchSpace = (ESP.getFreeSketchSpace() - 0x1000) & 0xFFFFF000;
    if (!Update.begin(maxSketchSpace)) {
      Update.printError(Serial);
      g_otaAuthOk = false;
    }
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (g_otaAuthOk && Update.isRunning()) {
      if (Update.write(up.buf, up.currentSize) != up.currentSize) Update.printError(Serial);
    }
  } else if (up.status == UPLOAD_FILE_END) {
    if (g_otaAuthOk && Update.isRunning()) {
      if (Update.end(true)) Serial.printf("OTA ok: %u bytes\n", (unsigned)up.totalSize);
      else Update.printError(Serial);
    }
  }
}

static void handleOtaDone() {
  if (!g_otaAuthOk) {
    server.requestAuthentication(BASIC_AUTH, "ZWIOO", "Login required");
    return;
  }
  bool ok = !Update.hasError();
  server.sendHeader("Connection", "close");
  server.send(200, "text/plain", ok ? "OK" : "FAIL");
  if (ok) {
    g_rebootAt = millis() + 900;
  } else {
    g_otaAuthOk = false;
    g_screen = SCREEN_PLUGIN;
    activatePlugin(cfg.plugin);
  }
}



static void setupWebServer() {
  server.on("/", HTTP_GET, handleRoot);
  server.on("/api/status", HTTP_GET, handleStatus);
  server.on("/api/plugins", HTTP_GET, handlePlugins);
  server.on("/api/config", HTTP_GET, handleGetConfig);
  server.on("/api/config", HTTP_POST, handlePostConfig);
  server.on("/api/refresh", HTTP_POST, handleRefresh);
  server.on("/api/clip/refresh", HTTP_POST, []() {
    if (!requireAuth()) return;
    g_clipNextMs = 0;
    server.send(200, "application/json", "{\"ok\":true}");
  });
  server.on("/api/reboot", HTTP_POST, handleReboot);
  server.on("/api/reset", HTTP_POST, handleReset);
  server.on("/update", HTTP_POST, handleOtaDone, handleOtaUpload);
  server.onNotFound([]() {
    if (server.uri() == "/favicon.ico") {
      server.send(204);
      return;
    }
    server.send(404, "text/plain", "not found");
  });
  server.begin();
}

// ---------------------------------------------------------------- services / boot
static void servicesTick() {
  uint32_t ms = millis();

  if (ms - g_lastBrightnessMs > 5000) {
    g_lastBrightnessMs = ms;
    applyBrightness(false);
  }

  if (ms - g_lastFooterMs > 5000) {
    g_lastFooterMs = ms;
    if (g_screen == SCREEN_PLUGIN && (!g_active || strcmp(g_active->id, "clip") != 0)) drawFooter();
  }

  if (g_quotaValid && g_lastFetchEpoch == 0 && time(nullptr) > 1600000000) {
    g_lastFetchEpoch = time(nullptr);
  }

  if (WiFi.status() == WL_CONNECTED && (int32_t)(ms - g_nextFetchMs) >= 0) {
    fetchQuota();
    uint32_t waitMs = (g_lastHttpCode == 200) ? (uint32_t)cfg.refreshSec * 1000UL : 15000UL;
    g_nextFetchMs = ms + waitMs;
  }

  if (WiFi.status() == WL_CONNECTED && (int32_t)(ms - g_clipNextMs) >= 0) {
    bool onClip = (g_screen == SCREEN_PLUGIN && g_active && strcmp(g_active->id, "clip") == 0);
    ClipAccount oldAcc[3];
    uint8_t oldCount = g_clipCount;
    bool oldValid = g_clipValid;
    uint8_t oldError = g_clipError;
    char oldMsg[40];
    time_t oldEpoch = g_clipLastEpoch;
    if (onClip) {
      memcpy(oldAcc, g_clipAccounts, sizeof(oldAcc));
      memcpy(oldMsg, g_clipErrMsg, sizeof(oldMsg));
    }
    fetchClip();
    uint32_t waitMs = g_clipValid ? (uint32_t)cfg.clipRefreshSec * 1000UL : 30000UL;
    g_clipNextMs = ms + waitMs;
    if (onClip) {
      bool changed = oldValid != g_clipValid || oldCount != g_clipCount ||
                     oldError != g_clipError || strcmp(oldMsg, g_clipErrMsg) != 0 ||
                     (g_clipValid && memcmp(oldAcc, g_clipAccounts, sizeof(ClipAccount) * g_clipCount) != 0);
      if (changed) renderClipScreen();
      else if (!sameClockMinute(oldEpoch, g_clipLastEpoch)) drawClipClock();
    }
  }
}

static void drawBootLine(const char* text) {
  tft.fillScreen(C_BG);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(C_TEXT, C_BG);
  tft.drawString("ZWIOO", SCREEN_W / 2, 88, 4);
  tft.setTextColor(C_MUTED, C_BG);
  tft.drawString(text, SCREEN_W / 2, 136, 2);
  tft.setTextDatum(TL_DATUM);
}

void setup() {
  Serial.begin(115200);
  delay(200);
  Serial.println();
  Serial.printf("ZWIOO %s boot, heap=%u\n", FW_VERSION, ESP.getFreeHeap());

  tft.init();
  tft.setRotation(0);
  analogWriteRange(255);
  analogWriteFreq(1000);
  analogWrite(5, 0);  // active-low backlight, full brightness
  initColors();

  drawBootLine("mounting storage...");
  g_fsReady = LittleFS.begin();
  if (!g_fsReady) {
    drawBootLine("formatting storage...");
    LittleFS.format();
    g_fsReady = LittleFS.begin();
  }
  Serial.printf("littlefs: %s\n", g_fsReady ? "ok" : "failed");

  configDefaults(cfg);
  loadConfig();
  if (!String(cfg.clipUrl).startsWith("http://")) {
    copyStr(cfg.clipUrl, sizeof(cfg.clipUrl), "http://192.168.0.3:8790");
    saveConfig();
  }
  if (!findPlugin(cfg.plugin)) {
    copyStr(cfg.plugin, sizeof(cfg.plugin), "both");
    saveConfig();
  }
  applyBrightness(true);

  WiFi.persistent(false);
  WiFi.hostname("zwioo");
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(cfg.wifiSsid, cfg.wifiPass);
  g_lastWifiTry = millis();
  g_lastConnectedMs = 0;
  g_bootMs = millis();
  configTime(TZ_OFFSET_SEC, 0, NTP_SERVER1, NTP_SERVER2, "pool.ntp.org");

  setupWebServer();

  g_active = findPlugin(cfg.plugin);
  if (!g_active) g_active = &PLUGINS[0];
  activatePlugin(cfg.plugin);

  Serial.printf("web: http://<ip>/  plugin=%s refresh=%us\n", cfg.plugin, cfg.refreshSec);
}

void loop() {
  server.handleClient();

  if (g_wifiReconnectAt && (int32_t)(millis() - g_wifiReconnectAt) >= 0) {
    g_wifiReconnectAt = 0;
    Serial.println("wifi: applying new config");
    connectWifiNow();
  }

  if (g_rebootAt && (int32_t)(millis() - g_rebootAt) >= 0) {
    Serial.println("rebooting...");
    delay(100);
    ESP.restart();
  }

  wifiTick();
  servicesTick();

  if (g_screen == SCREEN_PLUGIN && g_active) g_active->tick(millis());

  delay(2);
}
