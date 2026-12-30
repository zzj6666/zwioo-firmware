#include <Arduino.h>
#include <TFT_eSPI.h>
#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#include <ESP8266WebServer.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include <LittleFS.h>
#include <Updater.h>
#include <ArduinoJson.h>
#include <time.h>
#include <math.h>
#include <string.h>
#include "secrets.h"
#include "web_page.h"

#define FW_VERSION "1.6.0"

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
  char clipKey[128];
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
  copyStr(c.clipUrl, sizeof(c.clipUrl), "https://your-cliproxy.example.com");
  c.clipKey[0] = 0;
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
  doc["clipKey"] = cfg.clipKey;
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
  s = doc["clipKey"].as<const char*>();    if (s) copyStr(cfg.clipKey, sizeof(cfg.clipKey), s);
  if (doc["clipRefreshSec"].is<int>()) cfg.clipRefreshSec = constrain(doc["clipRefreshSec"].as<int>(), 60, 3600);
}

// ---------------------------------------------------------------- display
static const int SCREEN_W = 240;

enum ScreenMode { SCREEN_PLUGIN, SCREEN_SETUP, SCREEN_OTA };
static ScreenMode g_screen = SCREEN_PLUGIN;
static bool g_apMode = false;

static uint16_t C_BG, C_PANEL, C_TEXT, C_MUTED, C_LINE, C_GREEN, C_AMBER, C_RED, C_BLUE;

static void initColors() {
  C_BG    = tft.color565(10, 14, 22);
  C_PANEL = tft.color565(26, 34, 48);
  C_TEXT  = tft.color565(235, 240, 248);
  C_MUTED = tft.color565(140, 152, 170);
  C_LINE  = tft.color565(44, 56, 74);
  C_GREEN = tft.color565(64, 220, 130);
  C_AMBER = tft.color565(255, 190, 60);
  C_RED   = tft.color565(255, 92, 92);
  C_BLUE  = tft.color565(90, 170, 255);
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
  char name[20];
  char plan[24];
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
  filter["data"][0]["name"] = true;
  filter["data"][0]["plan"] = true;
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
    copyAscii(qa.name, sizeof(qa.name), a["name"] | "", "");
    copyAscii(qa.plan, sizeof(qa.plan), a["plan"] | "", "");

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

// ---------------------------------------------------------------- magpie quota UI
static void drawClipRing(int cx, int cy, int r, int ir, uint8_t pct, uint8_t font);
static void drawAllFooter(bool force);

static uint8_t magpieLowestPct() {
  uint8_t low = 100;
  for (uint8_t i = 0; i < g_accountCount; i++) {
    if (g_accounts[i].pct < low) low = g_accounts[i].pct;
  }
  return low;
}

static uint16_t magpieStatusColor() {
  if (!g_quotaValid) return g_lastHttpCode > 0 ? C_RED : C_AMBER;
  return g_lastHttpCode == 200 ? C_GREEN : C_AMBER;
}

static void copyFit(char* dst, size_t cap, const char* src, int maxW, uint8_t font) {
  copyStr(dst, cap, src ? src : "");
  while (dst[0] && tft.textWidth(dst, font) > maxW) {
    size_t n = strlen(dst);
    if (n == 0) break;
    dst[n - 1] = 0;
  }
}

static void copyFitEllipsis(char* dst, size_t cap, const char* src, int maxW, uint8_t font) {
  copyStr(dst, cap, src ? src : "");
  if (tft.textWidth(dst, font) <= maxW) return;
  int dotsW = tft.textWidth("..", font);
  while (dst[0] && tft.textWidth(dst, font) + dotsW > maxW) {
    size_t n = strlen(dst);
    if (!n) break;
    dst[n - 1] = 0;
  }
  while (strlen(dst) > 0 && dst[strlen(dst) - 1] == ' ') dst[strlen(dst) - 1] = 0;
  if (cap > strlen(dst) + 3) strcat(dst, "..");
}

static void drawCompactQuotaRow(const char* name, const char* plan, uint16_t accent,
                                bool failed, const char* l1, uint8_t p1,
                                const char* l2, uint8_t p2, uint8_t wc,
                                int y, int h) {
  tft.fillRoundRect(4, y, SCREEN_W - 8, h, 8, C_PANEL);
  int inset = h >= 32 ? 8 : 5;
  tft.fillRoundRect(4, y + inset, 3, h - inset * 2, 1, accent);

  char nm[24];
  copyFitEllipsis(nm, sizeof(nm), name, 104, 2);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(C_TEXT, C_PANEL);
  bool twoLine = h >= 38;
  if (twoLine) {
    tft.drawString(nm, 12, y + 5, 2);
    char rawPlan[24];
    copyStr(rawPlan, sizeof(rawPlan), plan && plan[0] ? plan : "");
    for (size_t i = 0; rawPlan[i]; i++) {
      if (rawPlan[i] >= 'a' && rawPlan[i] <= 'z') rawPlan[i] -= 32;
    }
    if (rawPlan[0]) {
      char pl[24];
      copyFit(pl, sizeof(pl), rawPlan, 88, 1);
      int pw = tft.textWidth(pl, 1) + 10;
      tft.fillRoundRect(12, y + 22, pw, 12, 6, C_LINE);
      tft.setTextColor(C_MUTED, C_LINE);
      tft.drawString(pl, 17, y + 24, 1);
    }
  } else {
    tft.drawString(nm, 12, y + (h - 16) / 2, 2);
  }

  if (failed) {
    tft.setTextDatum(TR_DATUM);
    tft.setTextColor(C_RED, C_PANEL);
    tft.drawString("READ FAILED", SCREEN_W - 10, y + (h - 8) / 2, 1);
    tft.setTextDatum(TL_DATUM);
    return;
  }

  const char* labels[2] = {l1 ? l1 : "", l2 ? l2 : ""};
  uint8_t pcts[2] = {p1, p2};
  int cx[2] = {150, 203};
  uint8_t pfont = h >= 30 ? 2 : 1;
  int ph = pfont == 2 ? 16 : 8;
  int total = 8 + 2 + ph;
  int top = y + (h - total) / 2;
  for (uint8_t i = 0; i < wc && i < 2; i++) {
    char lab[20];
    copyFitEllipsis(lab, sizeof(lab), labels[i], 48, 1);
    tft.setTextDatum(TC_DATUM);
    tft.setTextColor(C_MUTED, C_PANEL);
    tft.drawString(lab, cx[i], top, 1);
    char pctTxt[8];
    snprintf(pctTxt, sizeof(pctTxt), "%u%%", (unsigned)pcts[i]);
    tft.setTextColor(pctColor(pcts[i]), C_PANEL);
    tft.drawString(pctTxt, cx[i], top + 10, pfont);
  }
  tft.setTextDatum(TL_DATUM);
}

static void drawSignalBars() {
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
}

static void magpieClockText(char* out, size_t cap) {
  if (g_lastFetchEpoch > 0) {
    struct tm t;
    localtime_r(&g_lastFetchEpoch, &t);
    snprintf(out, cap, "%02d:%02d", t.tm_hour, t.tm_min);
  } else {
    snprintf(out, cap, "--:--");
  }
}

static char g_magClockTxt[8] = "";

static void drawMagpieClock(bool force) {
  char upd[8];
  magpieClockText(upd, sizeof(upd));
  if (!force && strcmp(upd, g_magClockTxt) == 0) return;
  tft.setTextDatum(TR_DATUM);
  tft.setTextColor(C_TEXT, C_BG);
  tft.drawString(upd, SCREEN_W - 8, 4, 4);
  tft.setTextDatum(TL_DATUM);
  copyStr(g_magClockTxt, sizeof(g_magClockTxt), upd);
}

static void magpieStatusText(char* sub, size_t cap, uint16_t& color) {
  if (!g_quotaValid || g_accountCount == 0) {
    if (g_apMode || WiFi.status() != WL_CONNECTED) copyStr(sub, cap, "NO WIFI");
    else if (g_lastHttpCode > 0 && g_lastHttpCode != 200) snprintf(sub, cap, "MAGPIE HTTP %d", g_lastHttpCode);
    else if (g_lastHttpCode == 200) copyStr(sub, cap, "NO QUOTA DATA");
    else copyStr(sub, cap, "WAITING FOR QUOTA");
    color = magpieStatusColor();
    return;
  }
  snprintf(sub, cap, "%u ACCOUNT%s | LOW %u%%",
           (unsigned)g_accountCount, g_accountCount == 1 ? "" : "S",
           (unsigned)magpieLowestPct());
  color = g_lastHttpCode == 200 ? C_MUTED : magpieStatusColor();
}

static char g_magSubCache[40] = "";
static uint16_t g_magSubColor = 0;
static uint16_t g_magDotColor = 0;
static bool g_magHeadReady = false;

static void drawMagpieHeader(bool force) {
  char sub[36];
  uint16_t subColor = C_MUTED;
  magpieStatusText(sub, sizeof(sub), subColor);
  uint16_t dotColor = magpieStatusColor();

  if (!force && g_magHeadReady && dotColor == g_magDotColor &&
      subColor == g_magSubColor && strcmp(sub, g_magSubCache) == 0) {
    drawMagpieClock(false);
    return;
  }

  tft.fillRect(0, 0, SCREEN_W, 40, C_BG);
  tft.fillCircle(11, 16, 4, dotColor);

  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(C_GREEN, C_BG);
  tft.drawString("MAGPIE", 22, 1, 4);

  drawMagpieClock(true);

  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(subColor, C_BG);
  tft.drawString(sub, 22, 29, 1);
  tft.drawFastHLine(0, 40, SCREEN_W, C_LINE);

  copyStr(g_magSubCache, sizeof(g_magSubCache), sub);
  g_magSubColor = subColor;
  g_magDotColor = dotColor;
  g_magHeadReady = true;
}

static char g_magFootL[24] = "";
static char g_magFootR[24] = "";
static uint8_t g_magFootBars = 255;
static bool g_magFootReady = false;
static bool g_magFootConn = false;
static int g_magFootRssi = 0;
static uint32_t g_magFootCheckMs = 0;

static void drawMagpieFooter(bool force) {
  uint32_t now = millis();
  if (!force && g_magFootReady && (uint32_t)(now - g_magFootCheckMs) < 5000UL) return;
  g_magFootCheckMs = now;

  bool conn = WiFi.status() == WL_CONNECTED;
  int rssi = conn ? WiFi.RSSI() : -127;
  int dispRssi = rssi;
  if (!force && g_magFootReady && g_magFootConn == conn && conn &&
      abs(rssi - g_magFootRssi) < 3) {
    dispRssi = g_magFootRssi;
  }

  uint8_t bars = 0;
  if (dispRssi > -85) bars = 1;
  if (dispRssi > -75) bars = 2;
  if (dispRssi > -65) bars = 3;
  if (dispRssi > -55) bars = 4;

  char left[20];
  if (g_apMode) snprintf(left, sizeof(left), "AP MODE");
  else if (conn) snprintf(left, sizeof(left), "%d dBm", dispRssi);
  else snprintf(left, sizeof(left), "NO WIFI");

  char right[24];
  snprintf(right, sizeof(right), "EVERY %uM", (unsigned)((cfg.refreshSec + 30) / 60));

  if (force) {
    tft.fillRect(0, 221, SCREEN_W, 1, C_LINE);
    drawSignalBars();
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(C_MUTED, C_BG);
    tft.drawString(left, 32, 226, 1);
    tft.setTextDatum(TR_DATUM);
    tft.drawString(right, SCREEN_W - 8, 226, 1);
    tft.setTextDatum(TL_DATUM);
  } else {
    bool barsChanged = !g_magFootReady || bars != g_magFootBars;
    bool leftChanged = !g_magFootReady || strcmp(left, g_magFootL) != 0;
    bool rightChanged = !g_magFootReady || strcmp(right, g_magFootR) != 0;
    if (barsChanged) {
      tft.fillRect(0, 222, 30, 18, C_BG);
      drawSignalBars();
    }
    if (leftChanged) {
      tft.fillRect(30, 222, 112, 18, C_BG);
      tft.setTextDatum(TL_DATUM);
      tft.setTextColor(C_MUTED, C_BG);
      tft.drawString(left, 32, 226, 1);
      tft.setTextDatum(TL_DATUM);
    }
    if (rightChanged) {
      tft.fillRect(140, 222, SCREEN_W - 140, 18, C_BG);
      tft.setTextDatum(TR_DATUM);
      tft.setTextColor(C_MUTED, C_BG);
      tft.drawString(right, SCREEN_W - 8, 226, 1);
      tft.setTextDatum(TL_DATUM);
    }
  }

  copyStr(g_magFootL, sizeof(g_magFootL), left);
  copyStr(g_magFootR, sizeof(g_magFootR), right);
  g_magFootBars = bars;
  g_magFootConn = conn;
  g_magFootRssi = dispRssi;
  g_magFootReady = true;
}

static void drawFooter() {
  if (g_screen != SCREEN_PLUGIN) return;
  if (strcmp(cfg.plugin, "clip") == 0) return;
  if (strcmp(cfg.plugin, "all") == 0) {
    drawAllFooter(false);
    return;
  }
  drawMagpieFooter(false);
}

static void drawMagpieEmpty() {
  tft.drawArc(120, 112, 32, 28, 0, 360, C_LINE, C_BG, true);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(C_AMBER, C_BG);
  tft.drawString("!", 120, 110, 4);

  const char* title = "WAITING FOR QUOTA";
  const char* msg = "LOADING FROM MAGPIE";
  if (g_apMode || WiFi.status() != WL_CONNECTED) {
    title = "NO WIFI";
    msg = "WAITING FOR NETWORK";
  } else if (g_lastHttpCode == 401 || g_lastHttpCode == 403) {
    title = "MAGPIE AUTH FAILED";
    msg = "CHECK API KEY IN CONSOLE";
  } else if (g_lastHttpCode == 200) {
    msg = "NO QUOTA DATA";
  } else if (g_lastHttpCode > 0) {
    title = "MAGPIE OFFLINE";
    msg = "QUOTA ENDPOINT UNREACHABLE";
  }
  tft.setTextColor(C_TEXT, C_BG);
  tft.drawString(title, 120, 170, 2);
  tft.setTextColor(C_MUTED, C_BG);
  tft.drawString(msg, 120, 188, 1);

  char host[32];
  const char* p = strstr(cfg.magpieUrl, "://");
  p = p ? p + 3 : cfg.magpieUrl;
  size_t n = 0;
  while (*p && *p != '/' && n + 1 < sizeof(host)) host[n++] = *p++;
  host[n] = 0;
  if (host[0]) {
    tft.setTextColor(C_GREEN, C_BG);
    tft.drawString(host, 120, 201, 1);
  }
  tft.setTextDatum(TL_DATUM);
}

static void drawMagpieName(const QuotaAccount& a, int x, int nameY, int maxW,
                           uint8_t font, int pillY, int pillH, int pillMaxW) {
  char name[24];
  copyFit(name, sizeof(name), a.name[0] ? a.name : a.provider, maxW, font);
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(C_TEXT, C_PANEL);
  tft.drawString(name, x, nameY, font);

  char rawPlan[24];
  copyStr(rawPlan, sizeof(rawPlan), a.plan[0] ? a.plan : "MAGPIE");
  for (size_t i = 0; rawPlan[i]; i++) {
    if (rawPlan[i] >= 'a' && rawPlan[i] <= 'z') rawPlan[i] -= 32;
  }
  char plan[24];
  copyFit(plan, sizeof(plan), rawPlan, pillMaxW, 1);
  int pw = tft.textWidth(plan, 1) + 10;
  tft.fillRoundRect(x, pillY, pw, pillH, pillH / 2, C_LINE);
  tft.setTextColor(C_MUTED, C_LINE);
  tft.drawString(plan, x + 5, pillY + (pillH - 8) / 2, 1);
}

static void drawMagpieAccount(const QuotaAccount& a, int y, uint8_t layout) {
  int h = layout == 0 ? 86 : (layout == 1 ? 56 : 170);
  uint16_t accent = pctColor(a.pct);
  tft.fillRoundRect(4, y, SCREEN_W - 8, h, 10, C_PANEL);
  int accentInset = layout == 1 ? 10 : 14;
  tft.fillRoundRect(4, y + accentInset, 4, h - accentInset * 2, 2, accent);

  int cx1, cx2, cy, r, ir, maxW;
  uint8_t font;
  if (layout == 2) {
    drawMagpieName(a, 14, y + 12, SCREEN_W - 28, 4, y + 44, 16, 110);
    cx1 = 72; cx2 = 168; cy = y + 116; r = 42; ir = 37; maxW = 94; font = 4;
  } else if (layout == 1) {
    drawMagpieName(a, 14, y + 8, 118, 2, y + 26, 12, 108);
    cx1 = 158; cx2 = 207; cy = y + 29; r = 18; ir = 13; maxW = 44; font = 1;
  } else {
    drawMagpieName(a, 14, y + 11, 104, 2, y + 30, 13, 90);
    cx1 = 151; cx2 = 207; cy = y + 47; r = 26; ir = 21; maxW = 54; font = 2;
  }

  for (uint8_t i = 0; i < a.windowCount && i < 2; i++) {
    int cx = i == 0 ? cx1 : cx2;
    char label[24];
    copyFit(label, sizeof(label), a.windows[i].label, maxW, 1);
    tft.setTextDatum(TC_DATUM);
    tft.setTextColor(C_MUTED, C_PANEL);
    tft.drawString(label, cx, cy - r - 10, 1);
    drawClipRing(cx, cy, r, ir, a.windows[i].pct, font);
  }
  tft.setTextDatum(TL_DATUM);
}

static void renderMagpieScreen() {
  tft.fillScreen(C_BG);
  g_magHeadReady = false;
  g_magFootReady = false;
  g_magClockTxt[0] = 0;
  drawMagpieHeader(true);

  if (!g_quotaValid || g_accountCount == 0) {
    drawMagpieEmpty();
  } else {
    uint8_t n = g_accountCount;
    if (n == 1) {
      drawMagpieAccount(g_accounts[0], 44, 2);
    } else if (n == 2) {
      drawMagpieAccount(g_accounts[0], 42, 0);
      drawMagpieAccount(g_accounts[1], 132, 0);
    } else if (n == 3) {
      drawMagpieAccount(g_accounts[0], 42, 1);
      drawMagpieAccount(g_accounts[1], 102, 1);
      drawMagpieAccount(g_accounts[2], 162, 1);
    } else {
      int h = (176 - 4 * ((int)n - 1)) / (int)n;
      int y = 42;
      for (uint8_t i = 0; i < n; i++) {
        const QuotaAccount& a = g_accounts[i];
        drawCompactQuotaRow(a.name[0] ? a.name : a.provider, a.plan, pctColor(a.pct), false,
                            a.windowCount > 0 ? a.windows[0].label : "", a.windowCount > 0 ? a.windows[0].pct : 0,
                            a.windowCount > 1 ? a.windows[1].label : "", a.windowCount > 1 ? a.windows[1].pct : 0,
                            a.windowCount, y, h);
        y += h + 4;
      }
    }
  }
  drawMagpieFooter(true);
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
  renderMagpieScreen();
}
static void pluginBothTick(uint32_t) {
  drawMagpieHeader(false);
  drawMagpieFooter(false);
}
static void pluginBothQuota() { renderMagpieScreen(); }

static void pluginClipEnter();
static void pluginAllEnter();
static void pluginAllTick(uint32_t);
static void pluginAllQuota();

static const PluginDef PLUGINS[] = {
  {"both", "Magpie Quota", pluginBothEnter, pluginBothTick, pluginBothQuota},
  {"clip", "CLI Proxy",    pluginClipEnter, nullptr, nullptr},
  {"all",  "合并展示",      pluginAllEnter, pluginAllTick, pluginAllQuota},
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

  String url = String(cfg.magpieUrl);
  WiFiClientSecure* secure = nullptr;
  WiFiClient* client = nullptr;
  if (url.startsWith("https://")) {
    secure = new WiFiClientSecure();
    if (!secure) {
      g_lastHttpCode = -100;
      drawFooter();
      return;
    }
    secure->setInsecure();
    secure->setBufferSizes(4096, 512);
    secure->setTimeout(12000);
    client = secure;
  } else {
    client = new WiFiClient();
    if (!client) {
      g_lastHttpCode = -100;
      drawFooter();
      return;
    }
    client->setTimeout(12000);
  }

  HTTPClient* http = new HTTPClient();
  if (!http) {
    if (secure) delete secure; else delete client;
    g_lastHttpCode = -100;
    drawFooter();
    return;
  }
  http->setTimeout(12000);
  http->setUserAgent("ZWIOO-Quota/1.3");

  if (!http->begin(*client, url)) {
    delete http;
    if (secure) delete secure; else delete client;
    g_lastHttpCode = -100;
    Serial.println("quota: http.begin failed");
    drawFooter();
    return;
  }
  http->addHeader("Authorization", String("Bearer ") + cfg.magpieKey);

  int code = http->GET();
  g_lastHttpCode = code;
  String body;
  if (code == 200) body = http->getString();
  http->end();
  delete http;
  if (secure) delete secure; else delete client;

  if (code == 200) {
    static QuotaAccount oldAcc[4];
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
    Serial.printf("quota: HTTP %d\n", code);
    drawFooter();
  }
}

// ---------------------------------------------------------------- cli proxy quota (direct HTTPS)
enum ClipError { CLIP_OK = 0, CLIP_NO_KEY, CLIP_NET, CLIP_AUTH, CLIP_DATA };

static const uint8_t CLIP_MAX_ACCOUNTS = 6;

struct ClipWindow {
  char label[12];
  uint8_t used;
  uint8_t remaining;
};

struct ClipAccount {
  char name[20];
  char plan[24];
  uint8_t windowCount;
  ClipWindow windows[2];
  bool failed;
};

struct ClipCred {
  char authIndex[48];
  char accountId[48];
  char projectId[48];
  char baseUrl[64];
  char name[20];
  char channel[12];
  char plan[16];
};

struct ClipHeader {
  const char* name;
  const char* value;
};

static const char* CLIP_CODEX_USAGE_URL = "https://chatgpt.com/backend-api/wham/usage";
static const char* CLIP_CODEX_UA = "codex-tui/0.149.1 (Mac OS 26.5.2; arm64) iTerm.app/3.6.11 (codex-tui; 0.149.1)";

static ClipAccount g_clipAccounts[CLIP_MAX_ACCOUNTS];
static ClipCred g_clipCredsTmp[CLIP_MAX_ACCOUNTS];
static ClipAccount g_clipAccountsTmp[CLIP_MAX_ACCOUNTS];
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
    case CLIP_NET: return "network error";
    case CLIP_AUTH: return "auth failed / IP banned";
    case CLIP_DATA: return "no quota data";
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

static void clipSetError(uint8_t err, const char* msg) {
  g_clipError = err;
  copyStr(g_clipErrMsg, sizeof(g_clipErrMsg), msg);
  g_clipValid = false;
  g_clipCount = 0;
  g_clipLastEpoch = 0;
}

static bool asciiEqCI(const char* a, const char* b) {
  if (!a || !b) return false;
  while (*a && *b) {
    char ca = *a++;
    char cb = *b++;
    if (ca >= 'A' && ca <= 'Z') ca += 32;
    if (cb >= 'A' && cb <= 'Z') cb += 32;
    if (ca != cb) return false;
  }
  return *a == 0 && *b == 0;
}

static void clipLowerCopy(char* dst, size_t cap, const char* src) {
  if (!src) src = "";
  size_t n = 0;
  for (const char* p = src; *p && n + 1 < cap; ++p) {
    char c = *p;
    if (c >= 'A' && c <= 'Z') c += 32;
    if ((unsigned char)c < 32 || (unsigned char)c >= 0x80) c = '_';
    dst[n++] = c;
  }
  dst[n] = 0;
}

static void copyClipName(char* dst, size_t cap, const char* email, const char* fallback) {
  size_t n = 0;
  if (email) {
    for (const unsigned char* p = (const unsigned char*)email; *p && *p != '@' && n + 1 < cap && n < 18; ++p) {
      if (*p < 32 || *p >= 0x80) break;
      dst[n++] = (char)*p;
    }
  }
  dst[n] = 0;
  if (!n) copyStr(dst, cap, fallback ? fallback : "codex");
}

static void copyVariantText(char* dst, size_t cap, JsonVariant v, const char* fallback) {
  if (!v.isNull()) {
    if (v.is<const char*>()) copyStr(dst, cap, v.as<const char*>());
    else {
      String tmp = v.as<String>();
      copyStr(dst, cap, tmp.c_str());
    }
  } else {
    copyStr(dst, cap, fallback ? fallback : "");
  }
}

static void clipNormalizeChannel(const char* raw, char* out, size_t cap) {
  char low[24];
  clipLowerCopy(low, sizeof(low), raw ? raw : "");
  if (!strcmp(low, "gemini") || !strcmp(low, "gemini_cli") || !strcmp(low, "geminicli") || !strcmp(low, "gemini-cli")) {
    copyStr(out, cap, "gemini-cli");
  } else if (!strcmp(low, "opencode_go") || !strcmp(low, "opencodego") || !strcmp(low, "opencode-go")) {
    copyStr(out, cap, "opencode-go");
  } else if (!strcmp(low, "kimi_ai") || !strcmp(low, "kimiai") || !strcmp(low, "kimi-ai")) {
    copyStr(out, cap, "kimi-ai");
  } else if (!strcmp(low, "grok") || !strcmp(low, "xai")) {
    copyStr(out, cap, "xai");
  } else if (!strcmp(low, "codex") || !strcmp(low, "claude") || !strcmp(low, "antigravity") || !strcmp(low, "kimi") || !strcmp(low, "copilot")) {
    copyStr(out, cap, low);
  } else {
    copyStr(out, cap, low[0] ? low : "unknown");
  }
}

static const char* clipChannelBadge(const char* channel) {
  if (!strcmp(channel, "codex")) return "CODEX";
  if (!strcmp(channel, "claude")) return "CLAUDE";
  if (!strcmp(channel, "gemini-cli")) return "GEMINI";
  if (!strcmp(channel, "antigravity")) return "ANTIGRAV";
  if (!strcmp(channel, "kimi")) return "KIMI";
  if (!strcmp(channel, "kimi-ai")) return "KIMI AI";
  if (!strcmp(channel, "opencode-go")) return "OPENCODE";
  if (!strcmp(channel, "xai")) return "GROK";
  if (!strcmp(channel, "copilot")) return "COPILOT";
  return "CLI";
}

static void clipSetPlan(ClipAccount& a, const char* channel, const char* rawPlan) {
  const char* badge = clipChannelBadge(channel);
  char unknownBadge[16] = "";
  if (!strcmp(badge, "CLI")) {
    copyAscii(unknownBadge, sizeof(unknownBadge), channel, "CLI");
    for (size_t i = 0; unknownBadge[i]; i++) {
      if (unknownBadge[i] >= 'a' && unknownBadge[i] <= 'z') unknownBadge[i] -= 32;
    }
    badge = unknownBadge;
  }
  char p[16];
  copyAscii(p, sizeof(p), rawPlan ? rawPlan : "", "");
  for (size_t i = 0; p[i]; i++) {
    if (p[i] >= 'a' && p[i] <= 'z') p[i] -= 32;
  }
  if (p[0] && !asciiEqCI(p, badge) && !asciiEqCI(p, "CODEX") && !asciiEqCI(p, "CLAUDE") &&
      !asciiEqCI(p, "GEMINI") && !asciiEqCI(p, "GROK") && !asciiEqCI(p, "KIMI")) {
    snprintf(a.plan, sizeof(a.plan), "%s %s", badge, p);
  } else {
    copyStr(a.plan, sizeof(a.plan), badge);
  }
}

static void clipAddWindow(ClipAccount& a, const char* label, int remaining) {
  if (a.windowCount >= 2) return;
  remaining = constrain(remaining, 0, 100);
  ClipWindow& w = a.windows[a.windowCount++];
  copyStr(w.label, sizeof(w.label), label);
  w.remaining = (uint8_t)remaining;
  w.used = (uint8_t)(100 - remaining);
}

static void clipAddWindowWorst2(ClipAccount& a, const char* label, int remaining) {
  remaining = constrain(remaining, 0, 100);
  if (a.windowCount < 2) {
    clipAddWindow(a, label, remaining);
    return;
  }
  uint8_t idx = (a.windows[0].remaining >= a.windows[1].remaining) ? 0 : 1;
  if (remaining < a.windows[idx].remaining) {
    copyStr(a.windows[idx].label, sizeof(a.windows[idx].label), label);
    a.windows[idx].remaining = (uint8_t)remaining;
    a.windows[idx].used = (uint8_t)(100 - remaining);
  }
}

static bool clipHttpRequest(const String& url, bool isPost, const String& body,
                            String& response, int& status) {
  status = 0;
  response = "";
  if (!url.startsWith("http://") && !url.startsWith("https://")) return false;

  WiFiClientSecure* secure = nullptr;
  WiFiClient* client = nullptr;
  if (url.startsWith("https://")) {
    secure = new WiFiClientSecure();
    if (!secure) return false;
    secure->setInsecure();
    secure->setBufferSizes(4096, 512);
    secure->setTimeout(12000);
    client = secure;
  } else {
    client = new WiFiClient();
    if (!client) return false;
    client->setTimeout(12000);
  }

  HTTPClient* http = new HTTPClient();
  if (!http) {
    if (secure) delete secure; else delete client;
    return false;
  }
  http->setTimeout(12000);
  http->setUserAgent("ZWIOO-Clip/2.0");
  if (!http->begin(*client, url)) {
    status = -1;
    delete http;
    if (secure) delete secure; else delete client;
    return false;
  }
  http->addHeader("Authorization", String("Bearer ") + cfg.clipKey);
  http->addHeader("X-Management-Key", cfg.clipKey);
  if (isPost) http->addHeader("Content-Type", "application/json");
  status = isPost ? http->POST(body) : http->GET();
  bool ok = (status == 200);
  if (ok) response = http->getString();
  http->end();
  client->stop();
  delete http;
  if (secure) delete secure; else delete client;
  return ok;
}

static bool clipApiCall(const String& base, const ClipCred& cred, const char* method,
                        const char* url, const ClipHeader* headers, uint8_t headerCount,
                        const String& data, String& bodyOut, int& upstreamStatus) {
  String payload;
  {
    JsonDocument req;
    req["auth_index"] = cred.authIndex;
    req["method"] = method;
    req["url"] = url;
    JsonObject h = req["header"].to<JsonObject>();
    h["Authorization"] = "Bearer $TOKEN$";
    for (uint8_t i = 0; i < headerCount; i++) {
      if (headers[i].name && headers[i].value) h[headers[i].name] = headers[i].value;
    }
    if (data.length()) req["data"] = data;
    serializeJson(req, payload);
  }

  String resp;
  int st = 0;
  if (!clipHttpRequest(base + "/v8/management/requests/api-call", true, payload, resp, st)) {
    upstreamStatus = st;
    return false;
  }

  {
    JsonDocument filter;
    filter["status_code"] = true;
    filter["body"] = true;
    JsonDocument outer;
    if (deserializeJson(outer, resp, DeserializationOption::Filter(filter))) {
      upstreamStatus = -2;
      return false;
    }
    resp = String();
    upstreamStatus = outer["status_code"] | 0;
    const char* raw = outer["body"] | "";
    bodyOut = raw;
  }
  return true;
}

static bool parseClipCredentials(const String& body, ClipCred* out, uint8_t& count) {
  JsonDocument filter;
  filter["files"][0]["provider"] = true;
  filter["files"][0]["type"] = true;
  filter["files"][0]["disabled"] = true;
  filter["files"][0]["auth_index"] = true;
  filter["files"][0]["email"] = true;
  filter["files"][0]["name"] = true;
  filter["files"][0]["label"] = true;
  filter["files"][0]["plan_type"] = true;
  filter["files"][0]["plan"] = true;
  filter["files"][0]["project_id"] = true;
  filter["files"][0]["account_id"] = true;
  filter["files"][0]["chatgpt_account_id"] = true;
  filter["files"][0]["base_url"] = true;
  filter["files"][0]["id_token"]["chatgpt_account_id"] = true;
  filter["files"][0]["id_token"]["plan_type"] = true;

  JsonDocument doc;
  if (deserializeJson(doc, body, DeserializationOption::Filter(filter))) return false;

  count = 0;
  for (JsonObject f : doc["files"].as<JsonArray>()) {
    if (count >= CLIP_MAX_ACCOUNTS) break;
    const char* provider = f["provider"] | "";
    if (!provider[0]) provider = f["type"] | "";
    if (!provider[0]) continue;
    if (f["disabled"] | false) continue;

    ClipCred& c = out[count];
    memset(&c, 0, sizeof(c));
    clipNormalizeChannel(provider, c.channel, sizeof(c.channel));
    copyVariantText(c.authIndex, sizeof(c.authIndex), f["auth_index"], "");
    if (!c.authIndex[0]) continue;

    const char* accountId = f["account_id"] | "";
    if (!accountId[0]) accountId = f["chatgpt_account_id"] | "";
    const char* plan = f["plan_type"] | "";
    if (!plan[0]) plan = f["plan"] | "";
    if (f["id_token"].is<JsonObject>()) {
      JsonObject idt = f["id_token"].as<JsonObject>();
      const char* v = idt["chatgpt_account_id"] | "";
      if (v[0]) accountId = v;
      v = idt["plan_type"] | "";
      if (v[0]) plan = v;
    }
    copyVariantText(c.projectId, sizeof(c.projectId), f["project_id"], "");
    copyVariantText(c.baseUrl, sizeof(c.baseUrl), f["base_url"], "");
    copyStr(c.accountId, sizeof(c.accountId), accountId);
    copyStr(c.plan, sizeof(c.plan), plan);

    const char* email = f["email"] | "";
    if (!email[0]) email = f["name"] | "";
    if (!email[0]) email = f["label"] | "";
    copyClipName(c.name, sizeof(c.name), email, c.channel);
    count++;
  }
  return true;
}

static bool parseCodexUsage(const String& body, char* planOut, size_t planCap, ClipAccount& a) {
  JsonDocument filter;
  filter["rate_limit"]["primary_window"]["used_percent"] = true;
  filter["rate_limit"]["primary_window"]["usedPercent"] = true;
  filter["rate_limit"]["primary_window"]["limit_window_seconds"] = true;
  filter["rate_limit"]["primary_window"]["limitWindowSeconds"] = true;
  filter["rate_limit"]["secondary_window"]["used_percent"] = true;
  filter["rate_limit"]["secondary_window"]["usedPercent"] = true;
  filter["rate_limit"]["secondary_window"]["limit_window_seconds"] = true;
  filter["rate_limit"]["secondary_window"]["limitWindowSeconds"] = true;
  filter["rateLimit"]["primaryWindow"]["usedPercent"] = true;
  filter["rateLimit"]["primaryWindow"]["limitWindowSeconds"] = true;
  filter["rateLimit"]["secondaryWindow"]["usedPercent"] = true;
  filter["rateLimit"]["secondaryWindow"]["limitWindowSeconds"] = true;
  filter["plan_type"] = true;
  filter["planType"] = true;

  JsonDocument doc;
  if (deserializeJson(doc, body, DeserializationOption::Filter(filter))) return false;

  JsonVariant rate = doc["rate_limit"];
  if (!rate.is<JsonObject>()) rate = doc["rateLimit"];
  if (rate.is<JsonObject>()) {
    const char* snake[2] = {"primary_window", "secondary_window"};
    const char* camel[2] = {"primaryWindow", "secondaryWindow"};
    const char* defLabel[2] = {"5H", "7D"};
    for (uint8_t i = 0; i < 2; i++) {
      JsonVariant w = rate[snake[i]];
      if (!w.is<JsonObject>()) w = rate[camel[i]];
      if (!w.is<JsonObject>()) continue;
      JsonVariant usedV = w["used_percent"];
      if (usedV.isNull()) usedV = w["usedPercent"];
      if (usedV.isNull()) continue;
      int used = constrain((int)lroundf(usedV.as<float>()), 0, 100);
      long secs = w["limit_window_seconds"] | 0;
      if (!secs) secs = w["limitWindowSeconds"] | 0;
      const char* label = defLabel[i];
      if (secs >= 15000 && secs <= 20000) label = "5H";
      else if (secs >= 500000 && secs < 2500000) label = "7D";
      else if (secs >= 2500000) label = "30D";
      clipAddWindow(a, label, 100 - used);
    }
  }
  const char* plan = doc["plan_type"] | "";
  if (!plan[0]) plan = doc["planType"] | "";
  copyAscii(planOut, planCap, plan, "");
  return a.windowCount > 0;
}

static bool parseClaudeUsage(const String& body, char* planOut, size_t planCap, ClipAccount& a) {
  JsonDocument filter;
  const char* keys[4] = {"five_hour", "seven_day", "seven_day_opus", "seven_day_sonnet"};
  for (uint8_t i = 0; i < 4; i++) filter[keys[i]]["utilization"] = true;
  JsonDocument doc;
  if (deserializeJson(doc, body, DeserializationOption::Filter(filter))) return false;
  const char* labels[4] = {"5H", "7D", "OPUS", "SONNET"};
  for (uint8_t i = 0; i < 4 && a.windowCount < 2; i++) {
    JsonVariant w = doc[keys[i]];
    if (!w.is<JsonObject>()) continue;
    JsonVariant u = w["utilization"];
    if (u.isNull()) continue;
    int used = constrain((int)lroundf(u.as<float>()), 0, 100);
    clipAddWindow(a, labels[i], 100 - used);
  }
  (void)planOut;
  (void)planCap;
  return a.windowCount > 0;
}

static bool parseGrokUsage(const String& body, char* planOut, size_t planCap, ClipAccount& a) {
  JsonDocument filter;
  filter["config"]["creditUsagePercent"] = true;
  filter["config"]["onDemandCap"]["val"] = true;
  filter["config"]["onDemandUsed"]["val"] = true;
  filter["creditUsagePercent"] = true;
  JsonDocument doc;
  if (deserializeJson(doc, body, DeserializationOption::Filter(filter))) return false;
  float used = -1.0f;
  JsonVariant cfg = doc["config"];
  if (cfg.is<JsonObject>()) {
    JsonVariant v = cfg["creditUsagePercent"];
    if (!v.isNull()) used = v.as<float>();
    if (used < 0) {
      JsonVariant cap = cfg["onDemandCap"]["val"];
      JsonVariant od = cfg["onDemandUsed"]["val"];
      if (!cap.isNull() && !od.isNull() && cap.as<float>() > 0) {
        used = od.as<float>() / cap.as<float>() * 100.0f;
      }
    }
  }
  if (used < 0) {
    JsonVariant v = doc["creditUsagePercent"];
    if (!v.isNull()) used = v.as<float>();
  }
  if (used < 0) return false;
  int remain = 100 - constrain((int)lroundf(used), 0, 100);
  clipAddWindow(a, "CREDITS", remain);
  (void)planOut;
  (void)planCap;
  return true;
}

static bool clipKimiRemaining(JsonVariant m, int& outRem) {
  if (!m.is<JsonObject>()) return false;
  JsonVariant limV = m["limit"];
  if (limV.isNull()) limV = m["total"];
  if (limV.isNull()) return false;
  float limit = limV.as<float>();
  if (limit <= 0) return false;
  JsonVariant remV = m["remaining"];
  if (!remV.isNull()) {
    outRem = constrain((int)lroundf(remV.as<float>() / limit * 100.0f), 0, 100);
    return true;
  }
  JsonVariant usedV = m["used"];
  if (!usedV.isNull()) {
    outRem = 100 - constrain((int)lroundf(usedV.as<float>() / limit * 100.0f), 0, 100);
    return true;
  }
  return false;
}

static bool parseKimiUsage(const String& body, char* planOut, size_t planCap, ClipAccount& a) {
  JsonDocument filter;
  filter["usage"]["limit"] = true;
  filter["usage"]["total"] = true;
  filter["usage"]["remaining"] = true;
  filter["usage"]["used"] = true;
  filter["limits"][0]["limit"] = true;
  filter["limits"][0]["total"] = true;
  filter["limits"][0]["remaining"] = true;
  filter["limits"][0]["used"] = true;
  filter["limits"][0]["detail"]["limit"] = true;
  filter["limits"][0]["detail"]["total"] = true;
  filter["limits"][0]["detail"]["remaining"] = true;
  filter["limits"][0]["detail"]["used"] = true;
  JsonDocument doc;
  if (deserializeJson(doc, body, DeserializationOption::Filter(filter))) return false;

  int rem = 0;
  if (clipKimiRemaining(doc["usage"], rem)) clipAddWindow(a, "USAGE", rem);
  uint8_t idx = 0;
  for (JsonVariant item : doc["limits"].as<JsonArray>()) {
    if (a.windowCount >= 2) break;
    JsonVariant detail = item["detail"];
    if (!detail.is<JsonObject>()) detail = item;
    if (clipKimiRemaining(detail, rem)) {
      char label[12];
      snprintf(label, sizeof(label), "LIMIT %u", (unsigned)(idx + 1));
      clipAddWindow(a, label, rem);
    }
    idx++;
  }
  (void)planOut;
  (void)planCap;
  return a.windowCount > 0;
}

static bool parseGeminiUsage(const String& body, char* planOut, size_t planCap, ClipAccount& a) {
  JsonDocument filter;
  filter["buckets"][0]["modelId"] = true;
  filter["buckets"][0]["model_id"] = true;
  filter["buckets"][0]["remainingFraction"] = true;
  filter["buckets"][0]["remaining_fraction"] = true;
  JsonDocument doc;
  if (deserializeJson(doc, body, DeserializationOption::Filter(filter))) return false;

  int rem[4] = {101, 101, 101, 101};
  for (JsonVariant raw : doc["buckets"].as<JsonArray>()) {
    if (!raw.is<JsonObject>()) continue;
    const char* id = raw["modelId"] | "";
    if (!id[0]) id = raw["model_id"] | "";
    if (!id[0]) continue;
    char low[48];
    clipLowerCopy(low, sizeof(low), id);
    uint8_t gi = 3;
    if (strstr(low, "flash-lite")) gi = 0;
    else if (strstr(low, "flash")) gi = 1;
    else if (strstr(low, "pro")) gi = 2;
    JsonVariant rf = raw["remainingFraction"];
    if (rf.isNull()) rf = raw["remaining_fraction"];
    if (rf.isNull()) continue;
    int r = constrain((int)lroundf(rf.as<float>() * 100.0f), 0, 100);
    if (r < rem[gi]) rem[gi] = r;
  }
  const char* labels[4] = {"FLASH LITE", "FLASH", "PRO", "OTHER"};
  for (uint8_t i = 0; i < 4; i++) {
    if (rem[i] <= 100) clipAddWindowWorst2(a, labels[i], rem[i]);
  }
  (void)planOut;
  (void)planCap;
  return a.windowCount > 0;
}

static bool parseAntigravityUsage(const String& body, char* planOut, size_t planCap, ClipAccount& a) {
  JsonDocument filter;
  filter["models"]["*"]["quotaInfo"]["remainingFraction"] = true;
  filter["models"]["*"]["quotaInfo"]["remaining_fraction"] = true;
  filter["models"]["*"]["quota_info"]["remainingFraction"] = true;
  filter["models"]["*"]["quota_info"]["remaining_fraction"] = true;
  filter["paid_tier"] = true;
  filter["current_tier"] = true;
  JsonDocument doc;
  if (deserializeJson(doc, body, DeserializationOption::Filter(filter))) return false;

  int rem[6] = {101, 101, 101, 101, 101, 101};
  for (JsonPair kv : doc["models"].as<JsonObject>()) {
    const char* id = kv.key().c_str();
    if (!id) continue;
    JsonObject entry = kv.value().as<JsonObject>();
    if (!entry) continue;
    JsonVariant q = entry["quotaInfo"];
    if (!q.is<JsonObject>()) q = entry["quota_info"];
    if (!q.is<JsonObject>()) continue;
    JsonVariant rf = q["remainingFraction"];
    if (rf.isNull()) rf = q["remaining_fraction"];
    if (rf.isNull()) continue;
    char low[48];
    clipLowerCopy(low, sizeof(low), id);
    uint8_t gi = 5;
    if (strstr(low, "claude")) gi = 0;
    else if (strstr(low, "flash")) gi = 1;
    else if (strstr(low, "gemini") && (strstr(low, "pro") || strstr(low, "ultra") || strstr(low, "high"))) gi = 2;
    else if (strstr(low, "gemini")) gi = 3;
    else if (strstr(low, "gpt")) gi = 4;
    int r = constrain((int)lroundf(rf.as<float>() * 100.0f), 0, 100);
    if (r < rem[gi]) rem[gi] = r;
  }
  const char* labels[6] = {"CLAUDE", "GEMFLASH", "GEMPRO", "GEMINI", "GPT", "OTHER"};
  for (uint8_t i = 0; i < 6; i++) {
    if (rem[i] <= 100) clipAddWindowWorst2(a, labels[i], rem[i]);
  }
  const char* plan = doc["paid_tier"] | "";
  if (!plan[0]) plan = doc["current_tier"] | "";
  copyAscii(planOut, planCap, plan, "");
  return a.windowCount > 0;
}

static bool parseOpenCodeUsage(const String& body, char* planOut, size_t planCap, ClipAccount& a) {
  JsonDocument filter;
  filter["plan"] = true;
  filter["usage"]["rolling"]["percent"] = true;
  filter["usage"]["weekly"]["percent"] = true;
  filter["usage"]["monthly"]["percent"] = true;
  JsonDocument doc;
  if (deserializeJson(doc, body, DeserializationOption::Filter(filter))) return false;
  const char* keys[3] = {"rolling", "weekly", "monthly"};
  const char* labels[3] = {"ROLL", "WEEK", "MONTH"};
  for (uint8_t i = 0; i < 3; i++) {
    JsonVariant w = doc["usage"][keys[i]];
    if (!w.is<JsonObject>()) continue;
    JsonVariant p = w["percent"];
    if (p.isNull()) continue;
    int used = constrain((int)lroundf(p.as<float>()), 0, 100);
    clipAddWindowWorst2(a, labels[i], 100 - used);
  }
  const char* plan = doc["plan"] | "";
  copyAscii(planOut, planCap, plan, "");
  return a.windowCount > 0;
}

static bool parseCopilotUsage(const String& body, char* planOut, size_t planCap, ClipAccount& a) {
  JsonDocument filter;
  filter["copilot_plan"] = true;
  const char* snapKeys[3] = {"premium_interactions", "chat", "completions"};
  for (uint8_t i = 0; i < 3; i++) {
    filter["quota_snapshots"][snapKeys[i]]["percent_remaining"] = true;
    filter["quota_snapshots"][snapKeys[i]]["remaining"] = true;
    filter["quota_snapshots"][snapKeys[i]]["entitlement"] = true;
  }
  JsonDocument doc;
  if (deserializeJson(doc, body, DeserializationOption::Filter(filter))) return false;
  const char* labels[3] = {"PREMIUM", "CHAT", "CODE"};
  for (uint8_t i = 0; i < 3 && a.windowCount < 2; i++) {
    JsonVariant snap = doc["quota_snapshots"][snapKeys[i]];
    if (!snap.is<JsonObject>()) continue;
    int rem = -1;
    JsonVariant pct = snap["percent_remaining"];
    if (!pct.isNull()) {
      rem = constrain((int)lroundf(pct.as<float>()), 0, 100);
    } else {
      JsonVariant remV = snap["remaining"];
      JsonVariant entV = snap["entitlement"];
      if (!remV.isNull() && !entV.isNull() && entV.as<float>() > 0) {
        rem = constrain((int)lroundf(remV.as<float>() / entV.as<float>() * 100.0f), 0, 100);
      }
    }
    if (rem >= 0) clipAddWindow(a, labels[i], rem);
  }
  const char* plan = doc["copilot_plan"] | "";
  copyAscii(planOut, planCap, plan, "");
  return a.windowCount > 0;
}

static void clipUpperLabel(char* dst, size_t cap, const char* src) {
  copyAscii(dst, cap, src ? src : "", "");
  for (size_t i = 0; dst[i]; i++) {
    if (dst[i] >= 'a' && dst[i] <= 'z') dst[i] -= 32;
  }
  if (!dst[0]) copyStr(dst, cap, "QUOTA");
}

static bool fetchClipGeneric(const String& base, const ClipCred& cred, ClipAccount& a,
                             char* planOut, size_t planCap) {
  String body;
  {
    JsonDocument req;
    req["auth_index"] = cred.authIndex;
    serializeJson(req, body);
  }
  String resp;
  int st = 0;
  if (!clipHttpRequest(base + "/v0/management/quota/fetch", true, body, resp, st)) return false;
  if (st != 200) return false;
  JsonDocument filter;
  filter["subscription"]["plan"] = true;
  filter["subscription"]["tierName"] = true;
  filter["subscription"]["tierId"] = true;
  filter["groups"][0]["displayName"] = true;
  filter["groups"][0]["display_name"] = true;
  filter["groups"][0]["buckets"][0]["window"] = true;
  filter["groups"][0]["buckets"][0]["displayName"] = true;
  filter["groups"][0]["buckets"][0]["display_name"] = true;
  filter["groups"][0]["buckets"][0]["remainingFraction"] = true;
  filter["groups"][0]["buckets"][0]["remaining_fraction"] = true;
  JsonDocument doc;
  if (deserializeJson(doc, resp, DeserializationOption::Filter(filter))) return false;
  const char* plan = doc["subscription"]["plan"] | "";
  if (!plan[0]) plan = doc["subscription"]["tierName"] | "";
  if (!plan[0]) plan = doc["subscription"]["tierId"] | "";
  copyAscii(planOut, planCap, plan, "");
  for (JsonVariant g : doc["groups"].as<JsonArray>()) {
    if (!g.is<JsonObject>()) continue;
    const char* gl = g["displayName"] | "";
    if (!gl[0]) gl = g["display_name"] | "";
    for (JsonVariant b : g["buckets"].as<JsonArray>()) {
      if (!b.is<JsonObject>()) continue;
      const char* wl = b["window"] | "";
      if (!wl[0]) wl = b["displayName"] | "";
      if (!wl[0]) wl = b["display_name"] | "";
      if (!wl[0]) wl = gl;
      JsonVariant rf = b["remainingFraction"];
      if (rf.isNull()) rf = b["remaining_fraction"];
      int r = rf.isNull() ? 100 : constrain((int)lroundf(rf.as<float>() * 100.0f), 0, 100);
      char label[12];
      clipUpperLabel(label, sizeof(label), wl);
      clipAddWindowWorst2(a, label, r);
    }
  }
  return a.windowCount > 0;
}

static void clipSortAccounts(ClipAccount* accounts, uint8_t count) {
  for (int i = 1; i < count; i++) {
    ClipAccount key = accounts[i];
    int j = i - 1;
    while (j >= 0) {
      int a1 = accounts[j].failed ? 1000 : clipLowest(accounts[j]);
      int a2 = key.failed ? 1000 : clipLowest(key);
      if (a1 <= a2) break;
      accounts[j + 1] = accounts[j];
      j--;
    }
    accounts[j + 1] = key;
  }
}

static void fetchClip() {
  String base = cfg.clipUrl;
  base.trim();
  while (base.endsWith("/")) base.remove(base.length() - 1);
  if (!base.startsWith("http://") && !base.startsWith("https://")) {
    clipSetError(CLIP_NET, "bad api URL");
    return;
  }
  if (!cfg.clipKey[0]) {
    clipSetError(CLIP_NO_KEY, "not configured");
    return;
  }

  String response;
  int status = 0;
  if (!clipHttpRequest(base + "/v8/management/credentials", false, "", response, status)) {
    if (status == 401 || status == 403) {
      clipSetError(CLIP_AUTH, "auth failed / IP banned");
    } else {
      char msg[40];
      if (status > 0) snprintf(msg, sizeof(msg), "credentials HTTP %d", status);
      else snprintf(msg, sizeof(msg), "network error %d", status);
      clipSetError(CLIP_NET, msg);
    }
    return;
  }

  ClipCred* creds = g_clipCredsTmp;
  uint8_t ccount = 0;
  if (!parseClipCredentials(response, creds, ccount)) {
    clipSetError(CLIP_DATA, "bad credentials json");
    return;
  }
  response = String();
  if (ccount == 0) {
    clipSetError(CLIP_DATA, "no credentials");
    return;
  }

  ClipAccount* accounts = g_clipAccountsTmp;
  memset(accounts, 0, sizeof(ClipAccount) * CLIP_MAX_ACCOUNTS);
  uint8_t acount = 0;
  bool authFailed = false;

  for (uint8_t i = 0; i < ccount; i++) {
    yield();
    ESP.wdtFeed();
    ClipAccount& a = accounts[acount++];
    memset(&a, 0, sizeof(a));
    copyStr(a.name, sizeof(a.name), creds[i].name);
    clipSetPlan(a, creds[i].channel, creds[i].plan);
    bool ok = false;
    bool apiOk = false;
    int upstreamStatus = 0;
    String bodyOut;
    char respPlan[16] = "";

    if (!strcmp(creds[i].channel, "codex")) {
      ClipHeader hdrs[4];
      uint8_t hn = 0;
      hdrs[hn++] = {"Accept", "application/json"};
      hdrs[hn++] = {"User-Agent", CLIP_CODEX_UA};
      if (creds[i].accountId[0]) hdrs[hn++] = {"Chatgpt-Account-Id", creds[i].accountId};
      apiOk = clipApiCall(base, creds[i], "GET", CLIP_CODEX_USAGE_URL, hdrs, hn, "", bodyOut, upstreamStatus);
      if (apiOk && upstreamStatus == 200) ok = parseCodexUsage(bodyOut, respPlan, sizeof(respPlan), a);
    } else if (!strcmp(creds[i].channel, "claude")) {
      ClipHeader hdrs[3] = {
        {"anthropic-beta", "oauth-2025-04-20"},
        {"User-Agent", "claude-code/2.1.0"},
        {"Accept", "application/json"}
      };
      apiOk = clipApiCall(base, creds[i], "GET", "https://api.anthropic.com/api/oauth/usage", hdrs, 3, "", bodyOut, upstreamStatus);
      if (apiOk && upstreamStatus == 200) ok = parseClaudeUsage(bodyOut, respPlan, sizeof(respPlan), a);
    } else if (!strcmp(creds[i].channel, "gemini-cli")) {
      if (creds[i].projectId[0]) {
        String data;
        {
          JsonDocument b;
          b["project"] = creds[i].projectId;
          serializeJson(b, data);
        }
        ClipHeader hdrs[4] = {
          {"Content-Type", "application/json"},
          {"User-Agent", "google-api-nodejs-client/9.15.1"},
          {"X-Goog-Api-Client", "google-cloud-sdk vscode_cloudshelleditor/0.1"},
          {"Client-Metadata", "{\"ideType\":\"IDE_UNSPECIFIED\",\"platform\":\"PLATFORM_UNSPECIFIED\",\"pluginType\":\"GEMINI\"}"}
        };
        apiOk = clipApiCall(base, creds[i], "POST", "https://cloudcode-pa.googleapis.com/v1internal:retrieveUserQuota", hdrs, 4, data, bodyOut, upstreamStatus);
        if (apiOk && upstreamStatus == 200) ok = parseGeminiUsage(bodyOut, respPlan, sizeof(respPlan), a);
      }
    } else if (!strcmp(creds[i].channel, "antigravity")) {
      String data;
      if (creds[i].projectId[0]) {
        JsonDocument b;
        b["project"] = creds[i].projectId;
        serializeJson(b, data);
      } else {
        data = "{}";
      }
      ClipHeader hdrs[3] = {
        {"Content-Type", "application/json"},
        {"User-Agent", "antigravity/1.21.9 linux/arm64"},
        {"Accept", "application/json"}
      };
      const char* urls[2] = {
        "https://daily-cloudcode-pa.googleapis.com/v1internal:fetchAvailableModels",
        "https://cloudcode-pa.googleapis.com/v1internal:fetchAvailableModels"
      };
      for (uint8_t u = 0; u < 2 && !ok; u++) {
        apiOk = clipApiCall(base, creds[i], "POST", urls[u], hdrs, 3, data, bodyOut, upstreamStatus);
        if (!apiOk || upstreamStatus != 200) break;
        ok = parseAntigravityUsage(bodyOut, respPlan, sizeof(respPlan), a);
      }
    } else if (!strcmp(creds[i].channel, "kimi") || !strcmp(creds[i].channel, "kimi-ai")) {
      const char* url = "https://api.kimi.com/coding/v1/usages";
      if (!strcmp(creds[i].channel, "kimi-ai") || strstr(creds[i].baseUrl, "kimi.ai")) {
        url = "https://api.kimi.ai/coding/v1/usages";
      }
      ClipHeader hdrs[1] = {{"Accept", "application/json"}};
      apiOk = clipApiCall(base, creds[i], "GET", url, hdrs, 1, "", bodyOut, upstreamStatus);
      if (apiOk && upstreamStatus == 200) ok = parseKimiUsage(bodyOut, respPlan, sizeof(respPlan), a);
    } else if (!strcmp(creds[i].channel, "opencode-go")) {
      String url = "https://opencode.ai/zen/go/v1/usage";
      if (creds[i].baseUrl[0]) {
        url = creds[i].baseUrl;
        while (url.endsWith("/")) url.remove(url.length() - 1);
        if (!url.endsWith("/usage")) url += "/usage";
      }
      ClipHeader hdrs[1] = {{"Accept", "application/json"}};
      apiOk = clipApiCall(base, creds[i], "GET", url.c_str(), hdrs, 1, "", bodyOut, upstreamStatus);
      if (apiOk && upstreamStatus == 200) ok = parseOpenCodeUsage(bodyOut, respPlan, sizeof(respPlan), a);
    } else if (!strcmp(creds[i].channel, "copilot")) {
      ClipHeader hdrs[3] = {
        {"Accept", "application/vnd.github+json"},
        {"User-Agent", "GitHubCopilotChat/0.26.7"},
        {"X-GitHub-Api-Version", "2022-11-28"}
      };
      apiOk = clipApiCall(base, creds[i], "GET", "https://api.github.com/copilot_internal/user", hdrs, 3, "", bodyOut, upstreamStatus);
      if (apiOk && upstreamStatus == 200) ok = parseCopilotUsage(bodyOut, respPlan, sizeof(respPlan), a);
    } else if (!strcmp(creds[i].channel, "xai")) {
      ClipHeader hdrs[3] = {
        {"Accept", "application/json"},
        {"X-XAI-Token-Auth", "xai-grok-cli"},
        {"User-Agent", "CodexBar"}
      };
      apiOk = clipApiCall(base, creds[i], "GET", "https://cli-chat-proxy.grok.com/v1/billing?format=credits", hdrs, 3, "", bodyOut, upstreamStatus);
      if (apiOk && upstreamStatus == 200) ok = parseGrokUsage(bodyOut, respPlan, sizeof(respPlan), a);
    } else {
      ok = fetchClipGeneric(base, creds[i], a, respPlan, sizeof(respPlan));
    }

    if (apiOk && (upstreamStatus == 401 || upstreamStatus == 403)) authFailed = true;
    if (ok) {
      a.failed = false;
      clipSetPlan(a, creds[i].channel, respPlan[0] ? respPlan : creds[i].plan);
    } else {
      a.failed = true;
      a.windowCount = 0;
    }
  }

  clipSortAccounts(accounts, acount);

  bool anyOk = false;
  for (uint8_t i = 0; i < acount; i++) {
    if (!accounts[i].failed && accounts[i].windowCount > 0) { anyOk = true; break; }
  }
  if (!anyOk) {
    if (authFailed) clipSetError(CLIP_AUTH, "auth failed / IP banned");
    else clipSetError(CLIP_DATA, "no quota data");
    return;
  }

  memcpy(g_clipAccounts, accounts, sizeof(ClipAccount) * acount);
  g_clipCount = acount;
  g_clipValid = true;
  g_clipError = CLIP_OK;
  g_clipErrMsg[0] = 0;
  time_t now = time(nullptr);
  g_clipLastEpoch = now > 1600000000 ? now : 0;
  Serial.printf("clip: %u accounts, ok=1\n", (unsigned)acount);
}

static uint16_t clipStatusColor() {
  if (g_clipError == CLIP_OK) return g_clipValid ? C_GREEN : C_AMBER;
  if (g_clipValid) return C_AMBER;
  return g_clipError == CLIP_NO_KEY ? C_AMBER : C_RED;
}

static const char* clipShortError() {
  switch (g_clipError) {
    case CLIP_NO_KEY: return "SET MANAGEMENT KEY";
    case CLIP_NET:    return "CLI PROXY OFFLINE";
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
  char upd[8];
  clipClockText(upd, sizeof(upd));
  tft.setTextDatum(TR_DATUM);
  tft.setTextColor(C_TEXT, C_BG);
  tft.drawString(upd, SCREEN_W - 8, 4, 4);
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
  drawSignalBars();

  char left[20];
  if (g_apMode) snprintf(left, sizeof(left), "AP MODE");
  else if (conn) snprintf(left, sizeof(left), "%d dBm", rssi);
  else snprintf(left, sizeof(left), "NO WIFI");
  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(C_MUTED, C_BG);
  tft.drawString(left, 32, 226, 1);

  char right[24];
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
                         uint8_t font, int pillY, int pillH, int pillMaxW) {
  char name[24];
  copyFit(name, sizeof(name), a.name, maxW, font);

  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(C_TEXT, C_PANEL);
  tft.drawString(name, x, nameY, font);

  char rawPlan[24];
  copyStr(rawPlan, sizeof(rawPlan), a.plan[0] ? a.plan : "CODEX");
  for (size_t i = 0; rawPlan[i]; i++) {
    if (rawPlan[i] >= 'a' && rawPlan[i] <= 'z') rawPlan[i] -= 32;
  }
  char plan[24];
  copyFit(plan, sizeof(plan), rawPlan, pillMaxW, 1);

  int pw = tft.textWidth(plan, 1) + 10;
  tft.fillRoundRect(x, pillY, pw, pillH, pillH / 2, C_LINE);
  tft.setTextColor(C_MUTED, C_LINE);
  tft.drawString(plan, x + 5, pillY + (pillH - 8) / 2, 1);
}

static void drawClipAccount(const ClipAccount& a, int y, uint8_t layout) {
  int h = layout == 0 ? 86 : (layout == 1 ? 56 : 170);
  uint16_t accent = a.failed ? C_RED : pctColor(clipLowest(a));
  tft.fillRoundRect(4, y, SCREEN_W - 8, h, 10, C_PANEL);
  int accentInset = layout == 1 ? 10 : 14;
  tft.fillRoundRect(4, y + accentInset, 4, h - accentInset * 2, 2, accent);

  if (layout == 2) {
    drawClipName(a, 14, y + 12, SCREEN_W - 28, 4, y + 44, 16, 110);
  } else if (layout == 1) {
    drawClipName(a, 14, y + 8, 118, 2, y + 26, 12, 108);
  } else {
    drawClipName(a, 14, y + 11, 104, 2, y + 30, 13, 90);
  }

  if (a.failed) {
    tft.setTextDatum(TR_DATUM);
    tft.setTextColor(C_RED, C_PANEL);
    tft.drawString("READ", SCREEN_W - 12, y + 20, 2);
    tft.drawString("FAILED", SCREEN_W - 12, y + 38, 2);
    tft.setTextDatum(TL_DATUM);
    return;
  }

  int cx1, cx2, cy, r, ir, maxW;
  uint8_t font;
  if (layout == 2) {
    r = 42; ir = 37; cy = y + 116; font = 4;
    cx1 = 72; cx2 = 168; maxW = 94;
  } else if (layout == 1) {
    r = 18; ir = 13; cy = y + 29; font = 1;
    cx1 = 158; cx2 = 207; maxW = 44;
  } else {
    r = 26; ir = 21; cy = y + 47; font = 2;
    cx1 = 151; cx2 = 207; maxW = 54;
  }

  for (uint8_t i = 0; i < a.windowCount && i < 2; i++) {
    int cx = i == 0 ? cx1 : cx2;
    char label[20];
    copyFit(label, sizeof(label), a.windows[i].label, maxW, 1);
    tft.setTextDatum(TC_DATUM);
    tft.setTextColor(C_MUTED, C_PANEL);
    tft.drawString(label, cx, cy - r - 10, 1);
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

  const char* msg = "LOADING FROM CLI PROXY";
  if (g_clipError == CLIP_NO_KEY) msg = "SET MANAGEMENT KEY IN CONSOLE";
  else if (g_clipError == CLIP_NET) msg = "CLIPROXYAPI UNREACHABLE";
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
  } else {
    uint8_t n = g_clipCount;
    if (n == 1) {
      drawClipAccount(g_clipAccounts[0], 44, 2);
    } else if (n == 2) {
      drawClipAccount(g_clipAccounts[0], 42, 0);
      drawClipAccount(g_clipAccounts[1], 132, 0);
    } else if (n == 3) {
      drawClipAccount(g_clipAccounts[0], 42, 1);
      drawClipAccount(g_clipAccounts[1], 102, 1);
      drawClipAccount(g_clipAccounts[2], 162, 1);
    } else {
      int h = (176 - 4 * ((int)n - 1)) / (int)n;
      int y = 42;
      for (uint8_t i = 0; i < n; i++) {
        const ClipAccount& a = g_clipAccounts[i];
        drawCompactQuotaRow(a.name, a.plan, a.failed ? C_RED : pctColor(clipLowest(a)), a.failed,
                            a.windowCount > 0 ? a.windows[0].label : "", a.windowCount > 0 ? a.windows[0].remaining : 0,
                            a.windowCount > 1 ? a.windows[1].label : "", a.windowCount > 1 ? a.windows[1].remaining : 0,
                            a.windowCount, y, h);
        y += h + 4;
      }
    }
  }
  drawClipFooter();
}

static void pluginClipEnter() {
  renderClipScreen();
}

// ---------------------------------------------------------------- merged quota UI
static uint8_t allLowestPct() {
  uint8_t low = 100;
  bool any = false;
  if (g_quotaValid) {
    for (uint8_t i = 0; i < g_accountCount; i++) {
      if (g_accounts[i].pct < low) low = g_accounts[i].pct;
      any = true;
    }
  }
  if (g_clipValid) {
    for (uint8_t i = 0; i < g_clipCount; i++) {
      if (g_clipAccounts[i].failed || g_clipAccounts[i].windowCount == 0) continue;
      uint8_t l = clipLowest(g_clipAccounts[i]);
      if (l < low) low = l;
      any = true;
    }
  }
  return any ? low : 0;
}

static uint16_t allStatusColor() {
  uint16_t m = magpieStatusColor();
  uint16_t c = clipStatusColor();
  if (m == C_RED || c == C_RED) return C_RED;
  if (m == C_AMBER || c == C_AMBER) return C_AMBER;
  return C_GREEN;
}

static void allMagpieStatusText(char* out, size_t cap) {
  if (g_quotaValid && g_accountCount > 0) {
    snprintf(out, cap, "%u", (unsigned)g_accountCount);
    return;
  }
  if (g_apMode || WiFi.status() != WL_CONNECTED) copyStr(out, cap, "OFFLINE");
  else if (g_lastHttpCode == 401 || g_lastHttpCode == 403) copyStr(out, cap, "AUTH");
  else if (g_lastHttpCode > 0) snprintf(out, cap, "HTTP %d", g_lastHttpCode);
  else copyStr(out, cap, "WAIT");
}

static void allClipStatusText(char* out, size_t cap) {
  if (g_clipValid && g_clipCount > 0) {
    snprintf(out, cap, "%u", (unsigned)g_clipCount);
    return;
  }
  switch (g_clipError) {
    case CLIP_NO_KEY: copyStr(out, cap, "NO KEY"); break;
    case CLIP_NET:    copyStr(out, cap, "OFFLINE"); break;
    case CLIP_AUTH:   copyStr(out, cap, "AUTH"); break;
    case CLIP_DATA:   copyStr(out, cap, "NO DATA"); break;
    default:          copyStr(out, cap, "WAIT"); break;
  }
}

static void allSubtitle(char* out, size_t cap, uint16_t& color) {
  char m[16], c[16];
  allMagpieStatusText(m, sizeof(m));
  allClipStatusText(c, sizeof(c));
  bool mOk = g_quotaValid && g_accountCount > 0;
  bool cOk = g_clipValid && g_clipCount > 0;
  if (mOk && cOk) {
    snprintf(out, cap, "MAGPIE %s | CLI %s | LOW %u%%", m, c, (unsigned)allLowestPct());
    uint16_t mc = magpieStatusColor();
    uint16_t cc = clipStatusColor();
    if (mc == C_RED || cc == C_RED) color = C_RED;
    else if (mc == C_AMBER || cc == C_AMBER) color = C_AMBER;
    else color = C_MUTED;
  } else {
    snprintf(out, cap, "MAGPIE %s | CLI %s", m, c);
    uint16_t mc = magpieStatusColor();
    uint16_t cc = clipStatusColor();
    if (mc == C_RED || cc == C_RED) color = C_RED;
    else if (mc == C_AMBER || cc == C_AMBER) color = C_AMBER;
    else color = C_MUTED;
  }
}

static void allClockText(char* out, size_t cap) {
  time_t latest = g_lastFetchEpoch > g_clipLastEpoch ? g_lastFetchEpoch : g_clipLastEpoch;
  if (latest > 0) {
    struct tm t;
    localtime_r(&latest, &t);
    snprintf(out, cap, "%02d:%02d", t.tm_hour, t.tm_min);
  } else {
    snprintf(out, cap, "--:--");
  }
}

static char g_allClockTxt[8] = "";

static void drawAllClock(bool force) {
  char upd[8];
  allClockText(upd, sizeof(upd));
  if (!force && strcmp(upd, g_allClockTxt) == 0) return;
  tft.setTextDatum(TR_DATUM);
  tft.setTextColor(C_TEXT, C_BG);
  tft.drawString(upd, SCREEN_W - 8, 4, 4);
  tft.setTextDatum(TL_DATUM);
  copyStr(g_allClockTxt, sizeof(g_allClockTxt), upd);
}

static char g_allSubCache[64] = "";
static uint16_t g_allSubColor = 0;
static uint16_t g_allDotColor = 0;
static bool g_allHeadReady = false;

static void drawAllHeader(bool force) {
  char sub[64];
  uint16_t subColor = C_MUTED;
  allSubtitle(sub, sizeof(sub), subColor);
  uint16_t dotColor = allStatusColor();

  if (!force && g_allHeadReady && dotColor == g_allDotColor &&
      subColor == g_allSubColor && strcmp(sub, g_allSubCache) == 0) {
    drawAllClock(false);
    return;
  }

  tft.fillRect(0, 0, SCREEN_W, 40, C_BG);
  tft.fillCircle(11, 16, 4, dotColor);

  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(C_GREEN, C_BG);
  tft.drawString("ALL ", 22, 1, 4);
  tft.setTextColor(C_TEXT, C_BG);
  tft.drawString("QUOTA", 22 + tft.textWidth("ALL ", 4), 1, 4);

  drawAllClock(true);

  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(subColor, C_BG);
  tft.drawString(sub, 22, 29, 1);
  tft.drawFastHLine(0, 40, SCREEN_W, C_LINE);

  copyStr(g_allSubCache, sizeof(g_allSubCache), sub);
  g_allSubColor = subColor;
  g_allDotColor = dotColor;
  g_allHeadReady = true;
}

static char g_allFootL[24] = "";
static char g_allFootR[24] = "";
static uint8_t g_allFootBars = 255;
static bool g_allFootReady = false;
static bool g_allFootConn = false;
static int g_allFootRssi = 0;
static uint32_t g_allFootCheckMs = 0;

static void drawAllFooter(bool force) {
  uint32_t now = millis();
  if (!force && g_allFootReady && (uint32_t)(now - g_allFootCheckMs) < 5000UL) return;
  g_allFootCheckMs = now;

  bool conn = WiFi.status() == WL_CONNECTED;
  int rssi = conn ? WiFi.RSSI() : -127;
  int dispRssi = rssi;
  if (!force && g_allFootReady && g_allFootConn == conn && conn &&
      abs(rssi - g_allFootRssi) < 3) {
    dispRssi = g_allFootRssi;
  }

  uint8_t bars = 0;
  if (dispRssi > -85) bars = 1;
  if (dispRssi > -75) bars = 2;
  if (dispRssi > -65) bars = 3;
  if (dispRssi > -55) bars = 4;

  char left[20];
  if (g_apMode) snprintf(left, sizeof(left), "AP MODE");
  else if (conn) snprintf(left, sizeof(left), "%d dBm", dispRssi);
  else snprintf(left, sizeof(left), "NO WIFI");

  char right[24];
  uint8_t m = (cfg.refreshSec + 30) / 60;
  uint8_t c = (cfg.clipRefreshSec + 30) / 60;
  if (m == c) snprintf(right, sizeof(right), "EVERY %uM", (unsigned)m);
  else snprintf(right, sizeof(right), "M%uM C%uM", (unsigned)m, (unsigned)c);

  if (force) {
    tft.fillRect(0, 221, SCREEN_W, 1, C_LINE);
    drawSignalBars();
    tft.setTextDatum(TL_DATUM);
    tft.setTextColor(C_MUTED, C_BG);
    tft.drawString(left, 32, 226, 1);
    tft.setTextDatum(TR_DATUM);
    tft.drawString(right, SCREEN_W - 8, 226, 1);
    tft.setTextDatum(TL_DATUM);
  } else {
    bool barsChanged = !g_allFootReady || bars != g_allFootBars;
    bool leftChanged = !g_allFootReady || strcmp(left, g_allFootL) != 0;
    bool rightChanged = !g_allFootReady || strcmp(right, g_allFootR) != 0;
    if (barsChanged) {
      tft.fillRect(0, 222, 30, 18, C_BG);
      drawSignalBars();
    }
    if (leftChanged) {
      tft.fillRect(30, 222, 112, 18, C_BG);
      tft.setTextDatum(TL_DATUM);
      tft.setTextColor(C_MUTED, C_BG);
      tft.drawString(left, 32, 226, 1);
      tft.setTextDatum(TL_DATUM);
    }
    if (rightChanged) {
      tft.fillRect(140, 222, SCREEN_W - 140, 18, C_BG);
      tft.setTextDatum(TR_DATUM);
      tft.setTextColor(C_MUTED, C_BG);
      tft.drawString(right, SCREEN_W - 8, 226, 1);
      tft.setTextDatum(TL_DATUM);
    }
  }

  copyStr(g_allFootL, sizeof(g_allFootL), left);
  copyStr(g_allFootR, sizeof(g_allFootR), right);
  g_allFootBars = bars;
  g_allFootConn = conn;
  g_allFootRssi = dispRssi;
  g_allFootReady = true;
}

static void drawMergedRow(char service, const char* name, const char* plan, uint16_t serviceColor,
                          uint16_t accent, bool failed, const char* l1, uint8_t p1,
                          const char* l2, uint8_t p2, uint8_t wc, int y, int h) {
  int rad = h >= 28 ? 8 : (h >= 20 ? 5 : 3);
  tft.fillRoundRect(4, y, SCREEN_W - 8, h, rad, C_PANEL);
  int inset = h >= 32 ? 8 : (h >= 20 ? 4 : 2);
  tft.fillRoundRect(4, y + inset, 3, h - inset * 2, 1, failed ? C_RED : accent);

  bool twoLine = h >= 32;
  bool mid = h >= 20;
  uint8_t nameFont = h >= 24 ? 2 : 1;
  char svc[2] = {service, 0};
  int badgeX = nameFont == 2 ? 9 : 10;
  int nameX = nameFont == 2 ? 22 : 18;
  int nameMaxW = mid ? 100 : 86;

  int nameY;
  int pillY = 0;
  if (twoLine) {
    int leftTop = y + (h - 30) / 2;
    nameY = leftTop;
    pillY = leftTop + 18;
  } else if (nameFont == 2) {
    nameY = y + (h - 16) / 2;
  } else {
    nameY = y + (h - 8) / 2;
  }

  tft.setTextDatum(TL_DATUM);
  tft.setTextColor(serviceColor, C_PANEL);
  tft.drawString(svc, badgeX, nameY, nameFont);

  char nm[24];
  copyFitEllipsis(nm, sizeof(nm), name && name[0] ? name : "acct", nameMaxW, nameFont);
  tft.setTextColor(C_TEXT, C_PANEL);
  tft.drawString(nm, nameX, nameY, nameFont);

  if (twoLine) {
    char rawPlan[24];
    copyStr(rawPlan, sizeof(rawPlan), plan && plan[0] ? plan : (service == 'M' ? "MAGPIE" : "CODEX"));
    for (size_t i = 0; rawPlan[i]; i++) {
      if (rawPlan[i] >= 'a' && rawPlan[i] <= 'z') rawPlan[i] -= 32;
    }
    char pl[24];
    copyFit(pl, sizeof(pl), rawPlan, 82, 1);
    int pw = tft.textWidth(pl, 1) + 10;
    tft.fillRoundRect(nameX, pillY, pw, 12, 6, C_LINE);
    tft.setTextColor(C_MUTED, C_LINE);
    tft.drawString(pl, nameX + 5, pillY + 2, 1);
  }

  if (failed) {
    tft.setTextDatum(TR_DATUM);
    tft.setTextColor(C_RED, C_PANEL);
    tft.drawString("READ FAILED", SCREEN_W - 10, y + (h - 8) / 2, 1);
    tft.setTextDatum(TL_DATUM);
    return;
  }

  const char* labels[2] = {l1 ? l1 : "", l2 ? l2 : ""};
  uint8_t pcts[2] = {p1, p2};

  if (mid) {
    int cx[2] = {151, 204};
    uint8_t pfont = h >= 30 ? 2 : 1;
    int ph = pfont == 2 ? 16 : 8;
    int total = 8 + 2 + ph;
    int top = y + (h - total) / 2;
    for (uint8_t i = 0; i < wc && i < 2; i++) {
      char lab[20];
      copyFitEllipsis(lab, sizeof(lab), labels[i], 48, 1);
      tft.setTextDatum(TC_DATUM);
      tft.setTextColor(C_MUTED, C_PANEL);
      tft.drawString(lab, cx[i], top, 1);
      char pctTxt[8];
      snprintf(pctTxt, sizeof(pctTxt), "%u%%", (unsigned)pcts[i]);
      tft.setTextColor(pctColor(pcts[i]), C_PANEL);
      tft.drawString(pctTxt, cx[i], top + 10, pfont);
    }
  } else {
    int ty = y + (h - 8) / 2;
    int colX[2] = {108, 172};
    for (uint8_t i = 0; i < wc && i < 2; i++) {
      char pctTxt[8];
      snprintf(pctTxt, sizeof(pctTxt), "%u%%", (unsigned)pcts[i]);
      int pctW = tft.textWidth(pctTxt, 1);
      char lab[16];
      copyFitEllipsis(lab, sizeof(lab), labels[i], 60 - pctW - 3, 1);
      tft.setTextDatum(TL_DATUM);
      tft.setTextColor(C_MUTED, C_PANEL);
      tft.drawString(lab, colX[i], ty, 1);
      tft.setTextDatum(TR_DATUM);
      tft.setTextColor(pctColor(pcts[i]), C_PANEL);
      tft.drawString(pctTxt, colX[i] + 60, ty, 1);
    }
  }
  tft.setTextDatum(TL_DATUM);
}

static void drawAllEmpty() {
  tft.drawArc(120, 112, 32, 28, 0, 360, C_LINE, C_BG, true);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(C_AMBER, C_BG);
  tft.drawString("!", 120, 110, 4);

  tft.setTextColor(C_TEXT, C_BG);
  tft.drawString("WAITING FOR QUOTA", 120, 170, 2);

  char line[44];
  char m[16], c[16];
  allMagpieStatusText(m, sizeof(m));
  allClipStatusText(c, sizeof(c));
  snprintf(line, sizeof(line), "MAGPIE: %s", m);
  tft.setTextColor(magpieStatusColor(), C_BG);
  tft.drawString(line, 120, 190, 1);
  snprintf(line, sizeof(line), "CLI: %s", c);
  tft.setTextColor(clipStatusColor(), C_BG);
  tft.drawString(line, 120, 204, 1);
  tft.setTextDatum(TL_DATUM);
}

static void renderAllScreen() {
  tft.fillScreen(C_BG);
  g_allHeadReady = false;
  g_allFootReady = false;
  g_allClockTxt[0] = 0;
  drawAllHeader(true);

  uint8_t mCount = (g_quotaValid && g_accountCount > 0) ? g_accountCount : 0;
  uint8_t cCount = (g_clipValid && g_clipCount > 0) ? g_clipCount : 0;
  uint8_t total = mCount + cCount;
  if (total == 0) {
    drawAllEmpty();
  } else {
    int gap = total >= 7 ? 2 : 4;
    int rawH = (176 - gap * ((int)total - 1)) / (int)total;
    int h = rawH > 64 ? 64 : rawH;
    if (h < 12) h = 12;
    int blockH = h * (int)total + gap * ((int)total - 1);
    int y = 42 + (176 - blockH) / 2;
    for (uint8_t i = 0; i < mCount; i++) {
      const QuotaAccount& a = g_accounts[i];
      drawMergedRow('M', a.name[0] ? a.name : a.provider, a.plan, C_GREEN, pctColor(a.pct), false,
                    a.windowCount > 0 ? a.windows[0].label : "", a.windowCount > 0 ? a.windows[0].pct : 0,
                    a.windowCount > 1 ? a.windows[1].label : "", a.windowCount > 1 ? a.windows[1].pct : 0,
                    a.windowCount, y, h);
      y += h + gap;
    }
    for (uint8_t i = 0; i < cCount; i++) {
      const ClipAccount& a = g_clipAccounts[i];
      uint8_t low = a.failed ? 0 : clipLowest(a);
      drawMergedRow('C', a.name, a.plan, C_BLUE, pctColor(low), a.failed,
                    a.windowCount > 0 ? a.windows[0].label : "", a.windowCount > 0 ? a.windows[0].remaining : 0,
                    a.windowCount > 1 ? a.windows[1].label : "", a.windowCount > 1 ? a.windows[1].remaining : 0,
                    a.windowCount, y, h);
      y += h + gap;
    }
  }
  drawAllFooter(true);
}

static void pluginAllEnter() {
  renderAllScreen();
}

static void pluginAllTick(uint32_t) {
  drawAllHeader(false);
  drawAllFooter(false);
}

static void pluginAllQuota() {
  renderAllScreen();
}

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
  c["keySet"] = cfg.clipKey[0] != 0;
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
  for (uint8_t i = 0; i < g_clipCount && i < CLIP_MAX_ACCOUNTS; i++) {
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
  doc["clipKeySet"] = cfg.clipKey[0] != 0;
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
  const char* ckey = doc["clipKey"].as<const char*>();
  if (ckey && ckey[0] && strcmp(ckey, cfg.clipKey) != 0) {
    copyStr(cfg.clipKey, sizeof(cfg.clipKey), ckey);
    clipChanged = true;
  }
  if (doc["clearClipKey"] | false) {
    if (cfg.clipKey[0]) clipChanged = true;
    cfg.clipKey[0] = 0;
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
    g_clipErrMsg[0] = 0;
    if (g_active && strcmp(g_active->id, "clip") == 0) renderClipScreen();
    else if (g_active && strcmp(g_active->id, "all") == 0) renderAllScreen();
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
    bool onAll = (g_screen == SCREEN_PLUGIN && g_active && strcmp(g_active->id, "all") == 0);
    bool watchClip = onClip || onAll;
    static ClipAccount oldAcc[CLIP_MAX_ACCOUNTS];
    uint8_t oldCount = g_clipCount;
    bool oldValid = g_clipValid;
    uint8_t oldError = g_clipError;
    static char oldMsg[40];
    time_t oldEpoch = g_clipLastEpoch;
    if (watchClip) {
      memcpy(oldAcc, g_clipAccounts, sizeof(oldAcc));
      memcpy(oldMsg, g_clipErrMsg, sizeof(oldMsg));
    }
    fetchClip();
    uint32_t waitMs = g_clipValid ? (uint32_t)cfg.clipRefreshSec * 1000UL
                                  : (g_clipError == CLIP_AUTH ? 1800000UL : 30000UL);
    g_clipNextMs = ms + waitMs;
    if (watchClip) {
      bool changed = oldValid != g_clipValid || oldCount != g_clipCount ||
                     oldError != g_clipError || strcmp(oldMsg, g_clipErrMsg) != 0 ||
                     (g_clipValid && memcmp(oldAcc, g_clipAccounts, sizeof(ClipAccount) * g_clipCount) != 0);
      if (changed) {
        if (onClip) renderClipScreen();
        else renderAllScreen();
      } else if (!sameClockMinute(oldEpoch, g_clipLastEpoch)) {
        if (onClip) drawClipClock();
        else drawAllHeader(false);
      }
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
  if (!String(cfg.clipUrl).startsWith("http://") && !String(cfg.clipUrl).startsWith("https://")) {
    copyStr(cfg.clipUrl, sizeof(cfg.clipUrl), "https://your-cliproxy.example.com");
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

  if (g_screen == SCREEN_PLUGIN && g_active && g_active->tick) g_active->tick(millis());

  delay(2);
}
