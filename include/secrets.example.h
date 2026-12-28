#pragma once

// Copy this file to include/secrets.h and fill in your own values.
// include/secrets.h is ignored by git and must never be committed.

#define WIFI_SSID "your-wifi-ssid"
#define WIFI_PASS "your-wifi-password"

#define MAGPIE_URL "http://192.168.1.10:3425/v1/magpie/quotas?kept=1&holds=0"
#define MAGPIE_KEY "sk-your-magpie-key"

#define NTP_SERVER1 "ntp.aliyun.com"
#define NTP_SERVER2 "pool.ntp.org"
#define TZ_OFFSET_SEC (8 * 3600)
