#include "timezone.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WiFi.h>

namespace {

constexpr int64_t LOOKUP_SECONDS = 24 * 3600;

// Each state's zone by where most of its people live; the dozen states that
// straddle a boundary are off by an hour in their smaller part, which the
// setup page's manual choice covers.
struct Zone {
  const char *posix, *states;
};
constexpr Zone US_ZONES[] = {
    {"EST5EDT,M3.2.0,M11.1.0", "CT DE DC FL GA IN KY ME MD MA MI NH NJ NY NC OH PA RI SC VT VA WV"},
    {"CST6CDT,M3.2.0,M11.1.0", "AL AR IL IA KS LA MN MS MO NE ND OK SD TN TX WI"},
    {"MST7MDT,M3.2.0,M11.1.0", "CO ID MT NM UT WY"},
    {"MST7", "AZ"},
    {"PST8PDT,M3.2.0,M11.1.0", "CA NV OR WA"},
    {"AKST9AKDT,M3.2.0,M11.1.0", "AK"},
    {"HST10", "HI"},
};

void apply(const String &posix) {
  setenv("TZ", posix.c_str(), 1);
  tzset();
}

// Outside the US, ask where this internet connection is. Only the current
// offset from UTC comes back, so it is asked again each day to follow
// daylight saving. The service sees the home's address and nothing else.
bool lookUpOffset(String &posix) {
  WiFiClient plain;
  HTTPClient http;
  http.setTimeout(8000);
  JsonDocument reply;
  bool ok = http.begin(plain, "http://ip-api.com/json/?fields=status,offset") && http.GET() == HTTP_CODE_OK &&
            !deserializeJson(reply, http.getStream()) && reply["status"] == "success";
  http.end();
  if (!ok) return false;
  // POSIX writes offsets the other way round: UTC-5 is "LCL5".
  long seconds = -(reply["offset"] | 0L);
  char text[16];
  snprintf(text, sizeof text, "LCL%s%ld:%02ld", seconds < 0 ? "-" : "", labs(seconds) / 3600, labs(seconds) % 3600 / 60);
  posix = text;
  return true;
}

}  // namespace

void restoreTimezone() {
  Preferences cache;
  cache.begin("timezone", true);
  apply(cache.getString("posix", "UTC0"));
}

void resolveTimezone(const Settings &settings, const String &state) {
  Preferences cache;
  cache.begin("timezone");
  String posix = cache.getString("posix", "");
  if (settings.timezone != "auto") {
    posix = settings.timezone;
  } else if (!settings.useStation && settings.country == "us" && state.length() == 2) {
    for (const Zone &zone : US_ZONES) {
      if (strstr(zone.states, state.c_str())) posix = zone.posix;
    }
  } else if (time(nullptr) - cache.getLong64("lookedUp", 0) >= LOOKUP_SECONDS && lookUpOffset(posix)) {
    cache.putLong64("lookedUp", time(nullptr));
  }
  if (!posix.length()) posix = "UTC0";
  if (posix != cache.getString("posix", "")) cache.putString("posix", posix);
  apply(posix);
}
